"""Read a single FIFO owner's unmodified log and optional matching performance CSV.
Print JSON only. Historical overlap and duration bounds require the same ordered
kind-2 stream with a final incomplete phase block. They never identify a writer.
"""
import argparse
import collections
import csv
from pathlib import Path
import json
import re

PHASE = "gcm-halt-phase"
REASON = "gcm-halt-reason196"
EVIDENCE = "gcm-put-evidence196"
CROSS = "gcm-halt-cross196"
STAMP = "gcm-halt-stamp196"
KEYS = {
    STAMP: "ineligible unavailable before inside after",
    REASON: "wait_trylock no_ticket reused recheck notify_behind notified_other_generation no_put_record late other",
    EVIDENCE: "no_context context_mismatch partial predicate1 producer_trylock superseded published late_evidence recheck unknown",
    CROSS: "n_fast_no n_fast_yes n_park_no n_park_yes o_fast_no o_fast_yes o_park_no o_park_yes",
}
BLOCK = 256


def check(ok, msg):
    if not ok:
        raise ValueError(msg)


def parse(lines):
    records = collections.defaultdict(list)
    pattern = re.compile(r"^\[([a-z0-9_-]+)\] ")
    names = {PHASE, *KEYS, "producer192", "w2-halt", "pull196"}
    for line in lines:
        match = pattern.match(line)
        if not match or match[1] not in names:
            continue
        row = {}
        for k, v in re.findall(r" (\w+)=(-?\d+(?:/\d+)?)(?=\s|$)", line):
            check(k not in row, "duplicate field " + k)
            row[k] = tuple(map(int, v.split("/"))) if "/" in v else int(v)
        if match[1] != "w2-halt" or row["kind"] == 2:
            records[match[1]].append(row)
    return records


def validate(records):
    phases = records[PHASE]
    check(phases, "no completed HALT phase blocks")
    for row in phases:
        check(row["qpc_hz"] > 0 and row["paired"] + row["unpaired"] == BLOCK and
              row["resumed"] + row["unchanged"] + row["unobserved"] == BLOCK and
              0 <= row["parks"] <= BLOCK, "phase partition")
    check(len({row["qpc_hz"] for row in phases}) == 1, "mixed QPC clocks")
    if not any(records[k] for k in KEYS):
        return False
    for name, fields in KEYS.items():
        check(len(records[name]) == len(phases), "missing diagnostic blocks: " + name)
        for p, reason, r in zip(phases, records[REASON], records[name], strict=True):
            check(r["batch"] == BLOCK and r["qpc_hz"] == p["qpc_hz"], "batch or frequency")
            check(r["gap_count"] == r["gap_qpc"] == 0, "reported diagnostic gap")
            check(r["unpaired"] == p["unpaired"] == r["classified"] ==
                  sum(r[k][0] for k in fields.split()), "unpaired count mismatch")
            check(r["unpaired_qpc"] == r["classified_qpc"] == reason["unpaired_qpc"] ==
                  sum(r[k][1] for k in fields.split()), "unpaired time mismatch")
            if name == REASON:
                check(r["paired_count"] == p["paired"] and
                      r["paired_qpc"] == r["paired_classified_qpc"] ==
                      p["wait_to_put_qpc_sum"] + p["put_to_return_qpc_sum"] and
                      r["total_qpc"] == r["paired_qpc"] + r["unpaired_qpc"], "paired mismatch")
            if name == STAMP:
                check(r["inside_to_attempt"] + r["inside_to_return"] == r["inside"][1],
                      "attempt time mismatch")
            if name == CROSS:
                check(r["unread"][0] <= p["unobserved"] and
                      sum(r[k][0] for k in fields.split() if k.endswith("_yes")) <= p["resumed"] and
                      sum(r[k][0] for k in fields.split() if "_park_" in k) <= p["parks"],
                      "inconsistent next-read or park distribution")
    return True


def align(records, rows):
    """Recover phase block and kind-2 event indices independently, never by log line proximity."""
    phases = records[PHASE]
    waits = records["w2-halt"]
    check(len(waits) <= len(rows), "truncated CSV")
    blocks, events, tail = [], [], []
    b = n = 0
    for i, row in enumerate(rows):
        check(int(row["window_idx"]) == i and int(row["qpc_hz"]) == phases[0]["qpc_hz"],
              "missing window or clock change")
        size = int(row["hp_paired"]) + int(row["hp_unpaired"])
        check(size % BLOCK == 0, "partial phase flush")
        end = b + size // BLOCK
        for key, col in (("paired", "hp_paired"), ("unpaired", "hp_unpaired"),
                         ("resumed", "hp_ret_to_read_n"), ("unchanged", "hp_unchanged"),
                         ("put_before_wait", "hp_put_before_wait"),
                         ("wait_to_put_qpc_sum", "hp_wait_to_put_qpc"),
                         ("put_to_return_qpc_sum", "hp_put_to_ret_qpc")):
            check(sum(p[key] for p in phases[b:end]) == int(row[col]), f"phase mismatch {i}/{key}")
        blocks.append(range(b, end))
        b = end
        w = waits[i] if i < len(waits) else {}
        for key, col in (("count", "halt_k2_n"), ("total_us", "halt_k2_us"),
                         ("put_overlap", "halt_k2_put_ovl"), ("timeouts", "halt_k2_to")):
            check(w.get(key, 0) == int(row[col]), f"kind-2 mismatch {i}/{key}")
        if w:
            check(0 <= w["put_overlap"] <= w["count"] and
                  0 <= w["timeouts"] <= w["count"] and
                  w["total_us"] <= w["count"] * w["peak_us"], "invalid wait bucket")
            events.append((n, n + w["count"], w))
            n += w["count"]
        tail.append(n - BLOCK * b)
        check(0 <= tail[-1] <= BLOCK, "different event streams or dropped phase block")
    check(b == len(phases), "missing CSV phase totals")
    return blocks, events, dict(windows=len(rows), kind2=n, phase_blocks=b,
                                tail_unflushed=tail[-1], prefix_min=min(tail), prefix_max=max(tail))


def summarize(records, indices, events):
    blocks = [records[PHASE][i] for i in indices]
    check(blocks, "no complete blocks in selected windows")
    hz = blocks[0]["qpc_hz"]
    val = lambda k: sum(x[k] for x in blocks)
    u, p = val("unpaired"), val("paired")
    pticks = val("wait_to_put_qpc_sum") + val("put_to_return_qpc_sum")
    out = dict(blocks=len(indices), waits=u+p, paired=p, unpaired=u, unpaired_pct=round(100*u/(p+u), 6),
               qpc_hz=hz, paired_ticks=pticks, paired_us=pticks * 1e6 / hz, parks=val("parks"),
               resumed=val("resumed"), unchanged=val("unchanged"), unobserved=val("unobserved"))
    for k in ("resumed", "no_park", "resumed_no_park"):
        bound = 0
        for block in blocks:
            subtract = (BLOCK - block["resumed"] if "resumed" in k else 0)
            subtract += block["parks"] if "no_park" in k else 0
            bound += max(0, block["unpaired"] - subtract)
        out["min_unpaired_" + k] = bound
    if len(records["producer192"]) == len(records[PHASE]):
        out["producer192"] = {k: sum(records["producer192"][i][k] for i in indices)
                              for k in ("seen", "unlinked", "overwritten", "same", "scope249", "scope236")}
    if records[REASON]:
        for name, fields in KEYS.items():
            if name == CROSS:
                fields += " timeouts unread"
            out[name] = {k: [sum(records[name][i][k][col] for i in indices) for col in (0, 1)]
                         for k in fields.split()}
        out["attempt_split_ticks"] = {k: sum(records[STAMP][i][k] for i in indices)
                                      for k in ("inside_to_attempt", "inside_to_return")}
        out["unpaired_ticks"] = sum(records[REASON][i]["unpaired_qpc"] for i in indices)
    if events:
        intervals = []
        for i in sorted(indices):
            if intervals and i * BLOCK == intervals[-1][1]:
                intervals[-1][1] += BLOCK
            else:
                intervals.append([i * BLOCK, (i+1) * BLOCK])
        # For a partial W2 interval, every excluded event can remove at
        # most one overlap and at most peak_us from the floored total.
        # No assumption about which specific waits paired inside a block.
        minimum = collections.Counter()
        lower = upper = observed = max_overlap = 0
        for start, stop, bucket in events:
            inside = sum(max(0, min(stop, hi) - max(start, lo)) for lo, hi in intervals)
            if not inside:
                continue
            observed += inside
            outside = stop - start - inside
            for key in ("put_overlap", "timeouts", "early_or_spin"):
                minimum[key] += max(0, bucket[key] - outside)
            max_overlap += min(inside, bucket["put_overlap"])
            lower += max(0, bucket["total_us"] - bucket["peak_us"] * outside)
            upper += min(bucket["total_us"], bucket["peak_us"] * inside)
        check(observed == p+u, "incomplete coverage")
        # kind-2 microseconds are floored per wait. Add <1 us per wait
        # for the upper limit, then subtract exact paired QPC duration.
        lo = max(0, (lower * hz - pticks * 1000000) / hz)
        hi = ((upper + observed) * hz - pticks * 1000000) / hz
        check(hi >= lo, "unpaired time infeasible")
        # A successful phase match has a same-generation PUT, published
        # after advancing the notify watermark. Only the FIFO owner can
        # replace its ticket and the recheck cannot also win the same CAS.
        # Keep this tighter upper bound explicitly conditional on that contract.
        check(max_overlap >= p, "paired waits exceed possible overlaps")
        out["ordinal_bounds"] = dict(min_kind2_overlap=minimum["put_overlap"],
            max_kind2_overlap=max_overlap, max_unpaired_overlap_single_owner=max_overlap-p,
            min_unpaired_no_overlap_single_owner=u+p-max_overlap,
            min_unpaired_overlap_resumed=max(0, minimum["put_overlap"]-p-val("unchanged")-val("unobserved")),
            min_unpaired_overlap=max(0, minimum["put_overlap"]-p),
            min_kind2_timeouts=minimum["timeouts"], min_unpaired_early_spin=max(0, minimum["early_or_spin"]-p),
            unpaired_us_lower=lo, unpaired_us_upper_exclusive=hi, event_ranges=intervals)
        if "unpaired_ticks" in out:
            actual = sum(out[CROSS][k][0] for k in KEYS[CROSS].split() if k.startswith("o_"))
            check(minimum["put_overlap"] <= actual+p <= max_overlap, "overlap count outside bounds")
            check(lo <= out["unpaired_ticks"] * 1e6 / hz < hi, "new timer outside historic bound")
    return out


def analyze(log, perf=None, windows=()):
    with Path(log).open(encoding="utf-8-sig", errors="replace") as source:
        records = parse(source)
    exact = validate(records)
    events = []
    output = {"diagnostic196": exact}
    if perf:
        with Path(perf).open(encoding="utf-8-sig", newline="") as source:
            rows = list(csv.DictReader(source))
        groups, events, output["alignment"] = align(records, rows)
        if windows:
            check(len(set(windows)) == len(windows) and all(0 <= i < len(rows) for i in windows),
                  "bad window list")
            output["windows"] = list(windows)
            output["selected"] = summarize(records, [j for i in sorted(windows) for j in groups[i]], events)
    else:
        check(not windows, "windows require matching CSV")
    output["all"] = summarize(records, range(len(records[PHASE])), events)
    if records["pull196"]:
        output["pull_totals_all_reports"] = {k: sum(r[k] for r in records["pull196"])
                                             for k in records["pull196"][0] if k != "present"}
    return output


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("log", type=Path)
    ap.add_argument("--perf", type=Path)
    ap.add_argument("--windows", type=int, nargs="+")
    args = ap.parse_args()
    print(json.dumps(analyze(args.log, args.perf, args.windows), indent=2))


if __name__ == "__main__":
    main()
