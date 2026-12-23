"""Inventory captured E and R26 evidence without authorizing geometry changes."""

import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path
import re
import struct


PASSES = dict(enumerate(("main", "mirror", "shadow", "env", "replay", "other",
                        "shadow", "other"))) | {0x1703: "shadow"}
JOB = ("run_id", "j_ea", "j_gen", "dma_seq")
OWNER = ("submit_seq", "owner_id", "owner_gen", "render_instance_id", "part_id")
R26_PREFIX = "[r26-192] "
PAIR_PREFIX = "[tess194] "
MAX_E_DETAILS = 16


def integer(value, base=10):
    if base == 16:
        if type(value) is not str or re.fullmatch(r"(?:0[xX])?[0-9a-fA-F]{1,8}", value) is None:
            raise ValueError("invalid hex integer")
        return int(value, 16)
    if type(value) is not int or not 0 <= value < (1 << 64):
        raise ValueError("invalid unsigned integer")
    return value


def packed(value, length):
    if type(value) is not str or len(value) != length * 2 or re.fullmatch(r"[0-9a-fA-F]+", value) is None:
        raise ValueError(f"expected {length} exact hex bytes")
    return bytes.fromhex(value)


def job_key(row):
    return tuple(integer(row[key], 16 if key == "j_ea" else 10) for key in JOB)


def owner_fields(row):
    return tuple(integer(row[key]) for key in OWNER)


def observed_source(sample):
    raw = sample.get("j_bytes_hex")
    if raw is None:
        return "unknown", None, None
    j = packed(raw, 96)
    bits, = struct.unpack_from(">I", j, 0x3C)
    value, = struct.unpack_from(">f", j, 0x3C)
    if bits != integer(sample["source_s_hex"], 16):
        raise ValueError("S disagrees with J+0x3C")
    positive = math.isfinite(value) and value > 0
    expected = float(format(value, ".6g")) if positive else None
    observed = sample.get("source_s")
    if observed is not None and (expected is None or type(observed) not in (int, float)
                                 or observed != expected):
        raise ValueError("S numeric field disagrees with recorded J bytes")
    return ("positive" if positive else "zero" if value == 0 else "invalid"), bits, j


def e_observation(sample, j):
    raw = sample.get("e_bytes_hex")
    if raw is None:
        return None
    words = struct.unpack(">4H", packed(raw, 8))
    if j is None or sample.get("m_bytes_hex") is None:
        return words, False
    m = packed(sample["m_bytes_hex"], 48)
    m_ea, = struct.unpack_from(">I", j, 0x24)
    e_base, = struct.unpack_from(">I", m, 8)
    index, = struct.unpack_from(">H", j, 0x3A)
    target = e_base + 8 * index
    addressed = (m_ea != 0 and m_ea == integer(sample["m_ea"], 16) and
                 0 < e_base <= target <= 0xFFFFFFF8 and target == integer(sample["e_ea"], 16))
    return words, addressed


def eval_record(line):
    keys = ("run", "submit", "j", "gen", "dma", "spu", "owner", "owner_gen", "instance",
            "part", "patch", "present", "view", "pass", "lsa", "n", "r100", "r31", "r26_hex")
    pairs = [word.split("=", 1) for word in line.removeprefix(R26_PREFIX).split()]
    if any(len(pair) != 2 for pair in pairs) or tuple(pair[0] for pair in pairs) != keys:
        raise ValueError("malformed R26 record")
    raw = dict(pairs)
    fields = {key: integer(raw[key], 16) if key in ("j", "lsa") else integer(int(raw[key]))
              for key in keys[:-2]}
    if fields["lsa"] % 16 or fields["lsa"] > 0x40000 - 960 or not 1 <= fields["n"] <= 64:
        raise ValueError("invalid R26 destination or count")
    selector = tuple(integer(word, 16) for word in raw["r31"].split(","))
    if len(selector) != 4:
        raise ValueError("invalid R31 selector")
    data = packed(raw["r26_hex"], 960)
    key = tuple(fields[name] for name in ("run", "j", "gen", "dma"))
    fields["unique"] = (key, fields["spu"], fields["lsa"], fields["r100"], fields["n"], selector)
    fields["finite_words"] = sum(math.isfinite(word) for word in struct.unpack(">240f", data))
    return key, fields


def inspect_pairs(lines, evals, run_id):
    """An identity match is evidence for a producer, never a quality certificate."""
    keys = ("run", "submit", "j", "gen", "dma", "spu", "owner", "owner_gen", "instance",
            "part", "patch", "present", "view", "pass", "lsa", "n", "r100")
    suffix = ("race_gen", "view_gen", "s", "m_dma", "e_dma", "base", "idx", "ea", "e_hex")
    result = Counter()
    rows = defaultdict(list)
    for key, record in evals:
        rows[key].append(record)
    records = defaultdict(list)
    for line in lines:
        try:
            pairs = [token.split("=", 1) for token in line.removeprefix(PAIR_PREFIX).split()]
            if any(len(p) != 2 for p in pairs) or tuple(p[0] for p in pairs) != keys + suffix:
                raise ValueError("malformed tessellation record")
            raw = dict(pairs)
            packed(raw.pop("e_hex"), 8)
            f = {k: integer(v, 16) if k in ("j", "lsa", "s", "base", "ea") else integer(int(v))
                 for k, v in raw.items()}
            key = tuple(f[k] for k in ("run", "j", "gen", "dma"))
            if not all(key) or f["run"] != run_id:
                raise ValueError("foreign job")
            records[key].append(f)
        except (ValueError, TypeError, KeyError):
            result["malformed"] += 1
    for key, items in records.items():
        if len(items) != 1 or len(rows[key]) != 1:
            result["ambiguous_or_missing"] += len(items)
            continue
        f = items[0]
        r = rows[key][0]
        if any(f[k] != r[k] for k in keys) or not all(
                f[k] for k in ("race_gen", "view_gen", "owner", "owner_gen", "instance", "submit")):
            result["identity_mismatch"] += 1
        elif not (f["dma"] < f["m_dma"] < f["e_dma"] and f["idx"] <= 65535 and
                  0 < f["base"] <= f["ea"] <= 0xfffffff8 and not (f["ea"] & 7) and
                  f["base"] + 8 * f["idx"] == f["ea"]):
            result["dma_or_edge_mismatch"] += 1
        else:
            result["job_pairs"] += 1
            result["s_zero" if f["s"] & 0x7fffffff == 0 else "s_nonzero"] += 1
            result["main" if not f["pass"] else "protected"] += 1
            if r["finite_words"] != 240:
                result["nonfinite_payload"] += 1
    return dict(result)


def inspect_capture(samples, eval_lines, link_rows, run_id, pair_lines=()):
    sample_counts, eval_counts, source_counts = Counter(), Counter(), Counter()
    parsed_samples, parsed_evals = [], []
    for sample in samples:
        try:
            key = job_key(sample)
            if key[0] != run_id:
                raise ValueError("sample run differs")
            owner_fields(sample)
            source, bits, j = observed_source(sample)
            edge = e_observation(sample, j)
            if re.fullmatch(r"sample_[0-9]+", sample["sample_id"]) is None:
                raise ValueError("invalid sample ID")
        except (TypeError, ValueError, KeyError, OverflowError):
            sample_counts["malformed"] += 1
            continue
        parsed_samples.append((key, sample, source, bits, edge))
    for line in eval_lines:
        try:
            key, record = eval_record(line)
            if key[0] != run_id:
                raise ValueError("R26 run differs")
        except (TypeError, ValueError, KeyError, OverflowError):
            eval_counts["malformed"] += 1
            continue
        parsed_evals.append((key, record))

    requested = {key for key, *_ in parsed_samples + parsed_evals if all(key)}
    matched_links = defaultdict(list)
    malformed_links = 0
    for row in link_rows:
        try:
            key = job_key(row)
            if key in requested and len(matched_links[key]) < 2:
                matched_links[key].append(row)
        except (ValueError, TypeError, KeyError):
            malformed_links += 1

    def link_for(key):
        if not all(key):
            return None, "missing_job_identity"
        rows = matched_links[key]
        if len(rows) != 1:
            return None, "ambiguous_job_link" if rows else "no_link_in_thinned_trace"
        row = rows[0]
        if row.get("matched") is not True or row.get("r16_match") is not True:
            return None, "unmatched_job_link"
        return row, "matched_job"

    def qualified_owner(row, fields):
        return (all(fields) and row.get("owner_verified") is True and row.get("role") == "ai"
                and row.get("pass_kind") == "main")

    by_id = Counter(sample["sample_id"] for _, sample, *_ in parsed_samples)
    by_job = Counter(key for key, *_ in parsed_samples if all(key))
    details = []
    e_jobs = set()
    for key, sample, source, bits, edge in parsed_samples:
        if by_id[sample["sample_id"]] > 1 or by_job[key] > 1:
            sample_counts["duplicate_sample"] += 1
            continue
        source_counts[source] += 1
        if sample.get("source_s") is None:
            sample_counts["source_s_numeric_unavailable"] += 1
        link, status = link_for(key)
        if link is not None:
            try:
                fields = owner_fields(link)
                agrees = (fields == owner_fields(sample) and link["role"] == sample["role"] and
                          all(integer(link[k]) == integer(sample[k]) for k in ("race_gen", "view_gen", "modelset_id")) and
                          integer(link["patch_group_id"]) == integer(sample["boundary_id"]) and
                          link["producer"] == sample["producer"] and
                          integer(link["source_s_hex"], 16) == bits)
            except (ValueError, KeyError, TypeError):
                agrees = False
            status = ("identity_mismatch" if not agrees else "matched_verified_ai" if
                      qualified_owner(link, fields) else "matched_without_verified_ai")
        sample_counts[status] += 1
        if edge is not None:
            words, addressed = edge
            sample_counts["e_captured"] += 1
            sample_counts["e_address_checked" if addressed else "e_address_unverified"] += 1
            if addressed and status == "matched_verified_ai":
                e_jobs.add(key)
            if len(details) < MAX_E_DETAILS:
                details.append({"sample_id": sample["sample_id"], "be_u16": words,
                                "address_checked": addressed, "source_s": source, "link": status})

    by_eval = Counter(record["unique"] for _, record in parsed_evals)
    for key, record in parsed_evals:
        if by_eval[record["unique"]] > 1:
            eval_counts["duplicate_evaluation"] += 1
            continue
        eval_counts["raw_960_bytes"] += 1
        if record["finite_words"] != 240:
            eval_counts["with_nonfinite_words_lane_mask_unknown"] += 1
        link, status = link_for(key)
        if link is not None:
            try:
                fields = owner_fields(link)
                agrees = (fields == tuple(record[name] for name in ("submit", "owner", "owner_gen", "instance", "part")) and
                          all(integer(link[name]) == record[alias] for name, alias in
                              (("spu_id", "spu"), ("patch_group_id", "patch"), ("present", "present"), ("view_id", "view"))) and
                          link["pass_kind"] == PASSES.get(record["pass"]))
            except (ValueError, KeyError, TypeError):
                agrees = False
            status = ("identity_mismatch" if not agrees else "matched_verified_ai" if
                      qualified_owner(link, fields) else "matched_without_verified_ai")
        eval_counts[status] += 1
        if key in e_jobs and status == "matched_verified_ai":
            eval_counts["same_verified_ai_job_as_e"] += 1

    return {"run_id": run_id, "samples": dict(sample_counts), "source_s_j_bits": dict(source_counts),
            "e_observations": details, "r26": dict(eval_counts), "malformed_link_rows": malformed_links,
            "tess194": inspect_pairs(pair_lines, parsed_evals, run_id),
            "geometry_authorized": False,
            "authorization_blockers": ["no_paired_full_reduced_active_lane_evidence",
                                       "no_verified_sample_to_mesh_mapping_or_shared_edges",
                                       "no_geometric_error_certificate"] + (
                [] if eval_counts["same_verified_ai_job_as_e"] else ["no_shared_verified_ai_job_with_e_and_r26"])}


def read_capture(path):
    def load(file):
        return json.loads(file.read_text(encoding="utf-8-sig"))

    directory = path / "owner_samples"
    samples = [load(file) for file in sorted(directory.glob("sample_*.json"))]
    if not samples:
        raise ValueError("no owner sample files")
    run_id = integer(load(path / "owner_stats.json")["run_id"])
    with (path / "play_err.txt").open(encoding="utf-8", errors="replace") as log, \
            (path / "owner_links.jsonl").open(encoding="utf-8-sig") as links:
        def link_rows():
            for line in links:
                try:
                    yield json.loads(line)
                except ValueError:
                    yield None

        records = [line for line in log if line.startswith((R26_PREFIX, PAIR_PREFIX))]
        return inspect_capture(samples, (s for s in records if s.startswith(R26_PREFIX)),
                               link_rows(), run_id, (s for s in records if s.startswith(PAIR_PREFIX)))


def selftest():
    j = bytearray(96)
    struct.pack_into(">I", j, 0x24, 3)
    struct.pack_into(">H", j, 0x3A, 2)
    m = bytearray(48)
    struct.pack_into(">I", m, 8, 8)
    owner = dict(run_id=1, j_ea="0x00000001", j_gen=2, dma_seq=3, submit_seq=4, owner_id=5,
                 owner_gen=6, render_instance_id=7, part_id=8, role="ai", race_gen=1, view_gen=1,
                 modelset_id=1, producer="spu_img236", source_s_hex="0x00000000")
    sample = dict(owner, sample_id="sample_0000", boundary_id=9, j_bytes_hex=j.hex(),
                  source_s=None, m_bytes_hex=m.hex(), m_ea="0x3", e_ea="0x18", e_bytes_hex="00" * 8)
    trace = dict(owner, patch_group_id=9, present=10, view_id=11, spu_id=12, pass_kind="main",
                 matched=True, r16_match=True, owner_verified=True)
    evaluation = (R26_PREFIX + "run=1 submit=4 j=00000001 gen=2 dma=3 spu=12 owner=5 owner_gen=6 "
                  "instance=7 part=8 patch=9 present=10 view=11 pass=0 lsa=00000 n=4 r100=1 "
                  "r31=0000000f,00000000,00000000,00000000 r26_hex=" + "00" * 960)
    valid = inspect_capture([sample], [evaluation], [trace], 1)
    if (valid["geometry_authorized"] or valid["r26"].get("same_verified_ai_job_as_e") != 1 or
            valid["source_s_j_bits"] != {"zero": 1}):
        raise ValueError("valid matched zero-S fixture failed")
    malformed = inspect_capture([dict(sample, e_bytes_hex="bad"), dict(sample, source_s_hex="0x1")],
                                [evaluation[:-2]], [trace], 1)
    mismatch = inspect_capture([sample], [evaluation], [dict(trace, owner_gen=99)], 1)
    duplicates = inspect_capture([sample, sample], [evaluation, evaluation], [trace], 1)
    ambiguous = inspect_capture([sample], [evaluation], [trace, trace], 1)
    unknown = inspect_capture([dict(sample, j_bytes_hex=None)], [], [], 1)
    struct.pack_into(">f", j, 0x3C, 12.0)
    raw_only = inspect_capture([dict(sample, j_bytes_hex=j.hex(), source_s_hex="0x41400000")], [], [], 1)
    cases = ((malformed, "samples", "malformed", 2), (malformed, "r26", "malformed", 1),
             (mismatch, "samples", "identity_mismatch", 1), (mismatch, "r26", "identity_mismatch", 1),
             (duplicates, "samples", "duplicate_sample", 2), (duplicates, "r26", "duplicate_evaluation", 2),
             (ambiguous, "samples", "ambiguous_job_link", 1), (ambiguous, "r26", "ambiguous_job_link", 1),
             (unknown, "source_s_j_bits", "unknown", 1), (raw_only, "source_s_j_bits", "positive", 1),
             (raw_only, "samples", "source_s_numeric_unavailable", 1))
    if any(result["geometry_authorized"] or result[section].get(key) != expected
           for result, section, key, expected in cases):
        raise ValueError("negative fixture failed")
    pair = (PAIR_PREFIX + evaluation[len(R26_PREFIX):].split(" r31=")[0] +
            " race_gen=1 view_gen=1 s=00000000 m_dma=4 e_dma=5 base=00000008 idx=2 ea=00000018 e_hex=" +
            "00" * 8)
    evals = [eval_record(evaluation)]
    if inspect_pairs([pair], evals, 1) != {"job_pairs": 1, "s_zero": 1, "main": 1}:
        raise ValueError("joint capture failed")
    bad = [[pair.replace(a, b)] for a, b in (("e_dma=5", "e_dma=4"), ("idx=2", "idx=8"),
           ("view_gen=1", "view_gen=0"), ("owner=5", "owner=6"), ("run=1", "run=9"))]
    bad += [[pair, pair], [pair[:-2]]]
    if any(inspect_pairs(group, evals, 1).get("job_pairs") for group in bad):
        raise ValueError("false joint capture")
    return {"selftest": "pass", "negative_checks": len(cases) + len(bad)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", nargs="?", type=Path)
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    if args.selftest == (args.capture is not None):
        parser.error("specify a capture directory or --selftest")
    try:
        result = selftest() if args.selftest else read_capture(args.capture)
    except (OSError, ValueError, TypeError, KeyError) as error:
        parser.exit(1, f"rejected: {error}\n")
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
