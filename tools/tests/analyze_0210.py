"""Verify an archived capture and count observed vehicle identities by present bin."""
import argparse
from collections import Counter, defaultdict
from contextlib import ExitStack
from hashlib import file_digest
import io
import json
from pathlib import Path
import re


REQUIRED = ("owner_links.jsonl", "frames.csv", "perf_0190.csv")
STATS = "owner_stats.json"
KEYS = ("run_id", "race_gen", "view_gen", "present", "owner_id", "owner_gen",
        "submit_seq", "j_gen", "dma_seq")
PRODUCERS = ("spu_img236", "ppu_direct")
MANIFEST_LINE = re.compile(r"([a-fA-F0-9]{64})[ \t]+\*?(.+)")


def manifest(text):
    entries = {}
    for i, line in enumerate(text.splitlines(), 1):
        if not line.strip():
            continue
        entry = MANIFEST_LINE.fullmatch(line)
        if not entry:
            raise ValueError(f"invalid SHA256SUMS line {i}")
        digest, name = entry.groups()
        if name in entries:
            raise ValueError(f"duplicate manifest entry: {name}")
        entries[name] = digest.lower()
    for name in REQUIRED:
        if name not in entries:
            raise ValueError(f"missing manifest entry: {name}")
    return entries


def verified_file(directory, name, expected, stack):
    stream = stack.enter_context((directory / name).open("rb"))
    if file_digest(stream, "sha256").hexdigest() != expected:
        raise ValueError(f"SHA-256 mismatch: {name}")
    stream.seek(0)
    return stream


def identity(row):
    key = tuple(row.get(field) for field in KEYS)
    if any(type(v) is not int or v <= 0 for v in key):
        return None
    address = row.get("j_ea")
    if not isinstance(address, str) or not re.fullmatch(r"0[xX][a-fA-F0-9]{1,8}", address):
        return None
    ea = int(address, 16)
    return key if ea and not (ea & 3) else None


def add(bins, key):
    run, race, view, present, owner, generation, submit, _, _ = key
    generations = bins[(run, race, view, present)][owner]
    earliest, count = generations.get(generation, (submit, 0))
    generations[generation] = min(earliest, submit), count + 1


def summarize(bins):
    widths, retained_widths = Counter(), Counter()
    vehicles = defaultdict(Counter)
    conflicts = conflicting_generations = held_back = ties = 0
    for (run, _, _, _), owners in bins.items():
        widths[len(owners)] += 1
        retained = len(owners)
        for owner, generations in owners.items():
            if len(generations) < 2:
                continue
            conflicts += 1
            ordered = sorted(generations.values())
            conflicting_generations += len(ordered) - 1
            vehicle = vehicles[(run, owner)]
            vehicle["conflicting_present_bins"] += 1
            if ordered[0][0] == ordered[1][0]:
                # A reused submit sequence cannot identify the first generation.
                ties += 1
                retained -= 1
                held = sum(count for _, count in ordered)
            else:
                held = sum(count for _, count in ordered[1:])
            held_back += held
            vehicle["held_back_links"] += held
        retained_widths[retained] += 1
    # Announce can retain at most one complete 16-owner group per present bin.
    full = sum(count for size, count in retained_widths.items() if size >= 16)
    return {
        "present_bins": len(bins),
        "peak_distinct_owners": max(widths, default=0),
        "present_bins_at_least_16_owners": sum(count for size, count in widths.items() if size >= 16),
        "present_bins_over_legacy_8_owner_partition": sum(count for size, count in widths.items() if size > 8),
        "complete_16_owner_groups_spanning_old_8_owner_partitions": full,
        "owner_bins_with_conflicting_generations": conflicts,
        "additional_conflicting_generations": conflicting_generations,
        "owner_bins_with_ambiguous_first_submit": ties,
        "links_held_back_by_generation_conflict_model": held_back,
        "conflicts_by_vehicle": [
            {"run_id": run, "owner_id": owner, **stats}
            for (run, owner), stats in sorted(vehicles.items())
        ],
    }


def analyze(lines):
    counts, sources, verified_sources, usable_sources = Counter(), Counter(), Counter(), Counter()
    bins = defaultdict(lambda: defaultdict(dict))
    by_source = {name: defaultdict(lambda: defaultdict(dict)) for name in PRODUCERS}
    submit_owners, owners, ambiguous_submits = set(), set(), set()
    first_owner_by_submit = {}
    for number, line in enumerate(lines, 1):
        try:
            row = json.loads(line)
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise ValueError(f"invalid owner_links.jsonl line {number}") from exc
        if (not isinstance(row, dict) or type(row.get("matched")) is not bool or
                type(row.get("owner_verified")) is not bool or not isinstance(row.get("producer"), str)):
            raise ValueError(f"invalid owner link schema at line {number}")
        counts["recorded_links"] += 1
        source = row["producer"]
        sources[source] += 1
        if not row["matched"]:
            counts["unmatched_links"] += 1
            continue
        if not row["owner_verified"]:
            counts["matched_owner_unverified_links"] += 1
            continue
        counts["matched_owner_verified_links"] += 1
        verified_sources[source] += 1
        key = identity(row)
        if key is None:
            counts["verified_links_missing_identity"] += 1
            continue
        counts["verified_identity_links"] += 1
        usable_sources[source] += 1
        run, _, _, _, owner, _, submit, _, _ = key
        first = first_owner_by_submit.setdefault((run, submit), owner)
        if first != owner:
            ambiguous_submits.add((run, submit))
        owners.add((run, owner))
        submit_owners.add((run, submit, owner))
        add(bins, key)
        if source in by_source:
            add(by_source[source], key)
    metrics = ("recorded_links", "unmatched_links", "matched_owner_unverified_links",
               "matched_owner_verified_links", "verified_links_missing_identity", "verified_identity_links")
    return {
        "links": {name: counts[name] for name in metrics},
        "sources": {name: {
            "recorded_links": sources[name],
            "matched_owner_verified_links": verified_sources[name],
            "verified_identity_links": usable_sources[name],
            **(summarize(by_source[name]) if name in by_source else {}),
        } for name in sorted(set(sources) | set(PRODUCERS))},
        "unique_run_submit_keys": len(first_owner_by_submit),
        "unique_run_owner_keys": len(owners),
        "unique_run_submit_owner_keys": len(submit_owners),
        "submit_keys_observed_with_multiple_owners": len(ambiguous_submits),
        "all_sources": summarize(bins),
    }


def read_archive(directory):
    sums = manifest((directory / "SHA256SUMS.txt").read_text(encoding="utf-8-sig"))
    selected = REQUIRED + ((STATS,) if STATS in sums else ())
    with ExitStack() as stack:
        streams = {name: verified_file(directory, name, sums[name], stack) for name in selected}
        links = stack.enter_context(io.TextIOWrapper(streams["owner_links.jsonl"], encoding="utf-8-sig"))
        result = analyze(links)
        if STATS in streams:
            stats = json.load(streams[STATS])
            runtime_keys = ("run_id", "attempted", "recorded", "dropped", "overflow", "thinned",
                            "link_stride", "unmatched", "ambiguous", "matched", "owner_verified")
            result["capture_counters"] = {key: stats.get(key) for key in runtime_keys}
            if stats.get("recorded") != result["links"]["recorded_links"]:
                raise ValueError("owner_stats recorded count does not match owner_links.jsonl")
    return {
        "archive": str(directory),
        "verified_sha256": {name: sums[name] for name in selected},
        "basis": "Observed same present bins only, grouped by run/race/view/present.",
        "limits": ("Present bins are not synchronized platform frames or simultaneous producer readiness. "
                   "Complete groups are a cardinality model, not measured admissions or a speed inference. "
                   "Generation holds use the lowest observed submit sequence in each owner/present bin. "
                   "Capture counters and recorded-link samples have different coverage."),
        **result,
    }


def selftest():
    packet = dict(run_id=1, race_gen=2, view_gen=3, present=4, owner_gen=9, j_gen=6, dma_seq=8,
                  j_ea="0x4000", producer="spu_img236", matched=True, owner_verified=True)
    rows = [dict(packet, owner_id=i, submit_seq=i+10) for i in range(1, 17)]
    rows.extend((dict(rows[0], owner_gen=10, submit_seq=99), dict(rows[0], matched=False),
                 dict(rows[0], owner_verified=False), dict(rows[0], dma_seq=0),
                 dict(rows[0], present=5, producer="ppu_direct")))
    result = analyze(map(json.dumps, rows))
    summary = result["all_sources"]
    if (summary["peak_distinct_owners"] != 16 or summary["present_bins"] != 2 or
        summary["complete_16_owner_groups_spanning_old_8_owner_partitions"] != 1 or
        summary["links_held_back_by_generation_conflict_model"] != 1 or
        result["links"]["unmatched_links"] != 1 or
        result["links"]["verified_links_missing_identity"] != 1 or
        result["sources"]["ppu_direct"]["verified_identity_links"] != 1):
        raise ValueError("present-bin selftest failed")
    entries = "\n".join("a"*64 + "  " + name for name in REQUIRED)
    if len(manifest(entries)) != len(REQUIRED):
        raise ValueError("manifest selftest failed")
    try:
        manifest(entries + "\n" + entries)
    except ValueError:
        pass
    else:
        raise ValueError("duplicate manifest selftest failed")
    print("ANALYZE0210 SELFTEST=PASS")


TELEMETRY = {
    "vehicle210": "roots leases conflicts unmatched stale booked targeted solo_hints solo_claims",
    "prebook210": "prepared transferred abandoned lead_us",
    "producer210": "present candidates seeds hits saved rejects probe full",
}


def counters(text):
    """An early reservation is not a worker result. Only committed uploads save bytes."""
    out = {}
    for tag, fields in TELEMETRY.items():
        rows = re.findall(r"^\[" + tag + r"\] (.*)$", text, re.M)
        if not rows:
            out[tag] = None
            continue
        if tag != "producer210" and len(rows) != 1:
            raise ValueError(tag + " mixed runs")
        total, last = Counter(), -1
        for raw in rows:
            data = {}
            for item in raw.split():
                key, sep, value = item.partition("=")
                if not sep or key in data or not re.fullmatch("[0-9]+", value):
                    raise ValueError(tag + " malformed counter")
                data[key] = int(value)
            if set(data) != set(fields.split()):
                raise ValueError(tag + " schema")
            if tag == "producer210":
                frame = data.pop("present")
                if (frame < last or data["hits"] + data["seeds"] > data["candidates"]
                        or data["rejects"] > data["probe"]
                        or not 8176 * data["hits"] <= data["saved"] <= 65552 * data["hits"]):
                    raise ValueError("invalid committed stream totals")
                last = frame
            elif tag == "vehicle210":
                if (data["targeted"] > data["booked"] or
                        not data["solo_claims"] <= data["solo_hints"] <= data["booked"] <= data["leases"]):
                    raise ValueError("invalid priority counters")
            else:
                outstanding = data["prepared"] - data["transferred"] - data["abandoned"]
                if outstanding < 0 or data["lead_us"] > 1874 * data["transferred"]:
                    raise ValueError("invalid reservation accounting")
                data["outstanding_at_stop"] = outstanding
            total.update(data)
        out[tag] = dict(rows=len(rows), **total)
        if tag == "producer210":
            out[tag]["last_present"] = last
        if tag == "prebook210":
            out[tag]["mean_reservation_lead_us"] = (total["lead_us"] / total["transferred"]
                                                  if total["transferred"] else None)
    return out


def check_counters():
    ok = "[producer210] present=70 candidates=4 seeds=1 hits=2 saved=65536 rejects=1 probe=4 full=65536"
    paid = "[prebook210] prepared=5 transferred=3 abandoned=1 lead_us=600"
    queue = "[vehicle210] roots=16 leases=7 conflicts=0 unmatched=1 stale=0 booked=6 targeted=3 solo_hints=2 solo_claims=1"
    sample = counters("\n".join((ok, paid, queue)))
    if (sample["prebook210"]["outstanding_at_stop"] != 1 or sample["producer210"]["saved"] != 65536
            or any(counters("no samples").values())):
        raise ValueError("invalid 0210 accounting")
    for bad in (ok + " saved=6", ok.replace("hits=2", "hits=0"), paid.replace("lead_us=600", "lead_us=6000"),
                paid.replace("abandoned=1", "abandoned=4"), queue.replace("booked=6", "booked=9"),
                queue + "\n" + queue):
        try:
            counters(bad)
        except ValueError:
            continue
        raise ValueError("accepted invalid counters")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--archive", type=Path, help="read-only capture directory containing SHA256SUMS.txt")
    mode.add_argument("--selftest", action="store_true")
    mode.add_argument("--log", type=Path, help="one process log with 0210 counters")
    args = parser.parse_args()
    try:
        if args.selftest:
            check_counters()
            selftest()
        elif args.log:
            print(json.dumps(counters(args.log.read_text(encoding="utf-8", errors="replace")), indent=2))
        else:
            print(json.dumps(read_archive(args.archive.resolve()), indent=2))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
