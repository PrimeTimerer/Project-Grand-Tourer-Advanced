"""Read-only 0209 evidence. No inferred frame timings or synthetic lane hit rates."""
import argparse
import collections
import csv
import json
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
from analyze_0208 import archive as prior, numbers, check

FIELDS = {
    "stream209": "present trained hits verified logical written advance stale attempts candidates",
    "index209": "present linear prefix matched learned skipped saved issued logical",
}


def read(text):
    result = {}
    for tag, fields in FIELDS.items():
        rows = [numbers(line, i) for i, line in enumerate(
            re.findall(r"^\[" + tag + r"\] (.+)$", text, re.M), 1)]
        if not rows:
            result[tag] = None
            continue
        last = -1
        total = collections.Counter()
        for i, row in enumerate(rows, 1):
            check(set(row) == set(fields.split()), i, tag + " schema")
            check(row["present"] >= last, i, "mixed sessions")
            last = row.pop("present")
            if tag == "stream209":
                check(row["attempts"] >= row["candidates"] >=
                      row["hits"] + row["trained"] + row["stale"], i, "stream admission")
                check(row["hits"] * 8192 <= row["verified"] <= row["hits"] * 65536,
                      i, "verified range")
                check(row["written"] <= row["logical"] and
                      row["advance"] - row["written"] == 512 * (3*row["trained"] - row["hits"]),
                      i, "header reservation")
                check(abs(row["logical"] - row["written"] - row["verified"]) <= 16*row["hits"],
                      i, "alignment")
            else:
                check(row["skipped"] == row["linear"] + row["prefix"] + row["matched"] and
                      row["issued"] >= row["skipped"] + row["learned"], i, "index accounting")
                check(row["saved"] <= row["logical"] and bool(row["saved"]) == bool(row["skipped"]),
                      i, "index byte accounting")
            total.update(row)
        if tag == "stream209":
            total["bytes_saved"] = total["logical"] - total["written"]
            total["ring_bytes_saved"] = total["logical"] - total["advance"]
        result[tag] = dict(rows=len(rows), last_present=last, **total)
    return result


def archive(path):
    # The prior reader verifies SHA256SUMS, QPC alignment and phase accounting.
    summary = prior(path)
    log = (path / "play_err.txt").read_text(encoding="utf-8", errors="replace")
    events = re.findall(r"^\[rsx192\] present=(\d+) (.+)$", log, re.M)
    bins = [[0]*5 for _ in range(9)]
    last = -1
    for present, line in events:
        check(int(present) > last, 0, "repeated or reversed rsx192")
        last = int(present)
        seen = set()
        for token in line.split():
            if not re.match(r"b\d+=", token):
                continue
            key, words = token.split("=")
            index = int(key[1:])
            v = list(map(int, words.split("/")))
            check(index < 9 and index not in seen and len(v)==5 and min(v)>=0 and
                  max(v[1:3])<=v[0], last, "bin fields")
            seen.add(index)
            bins[index] = [a+b for a,b in zip(bins[index],v)]
    with (path / "perf_0190.csv").open(encoding="utf-8-sig", newline="") as file:
        rows = list(csv.DictReader(file))
    cols = ("pull_requests pull_direct_uploads pull_reuses pull_committed_vb_bytes "
            "vb_ring_advance_bytes ib_ring_advance_bytes ring_wait_count ring_wait_us "
            "s25a00_count s25a00_admitted s25a00_prefix_iters s25a00_bytes_copied "
            "spu_put_matched spu_put_unmatched spu_put_249_matched spu_put_236_matched "
            "spu_put_260_unmatched").split()
    worst = summary["worst_12k_plus"]
    totals = {k:sum(int(r[k]) for r in rows) for k in cols if k in rows[0]}
    if worst:
        r, = [r for r in rows if int(r["window_idx"]) == worst["window"]]
        worst = dict(worst, **{k:int(r[k]) for k in totals})
    return dict(source=summary, counters=read(log), windows=len(rows), totals=totals, worst=worst,
                detail=dict(samples=len(events), last_present=last if events else None,
                            columns=["attempts","bypass","whole_reuse","copy","direct"],
                            bins=bins if events else None, two_range_direct=
                            sum(bins[j][4] for j in (3,4,5)) if events else None),
                limits="Bins report staged work, not commit. No per-frame or per-lane inference. "
                       "PUT counts and HALT attempt counts have different denominators.")


def verify(folder):
    text = (folder / "count209.log").read_text(encoding="utf-8",errors="replace")
    data = read(text)
    v, i = data["stream209"], data["index209"]
    # The real log includes both the warm iteration and the counted one.
    check(v and i and v["hits"]==22 and v["trained"]==8 and v["attempts"]==96 and
          i["linear"]==192 and i["prefix"]==190 and i["matched"]==188 and i["issued"]==768,
          0, "fixture totals")
    check(read("missing") == {"stream209": None, "index209": None}, 0, "absent telemetry")
    rejected = 0
    for tag, cols in FIELDS.items():
        for k in cols.split()[1:]:
            edit = re.sub(r"(\[" + tag + r"\][^\n]*? )" + k + r"=\d+", r"\g<1>" + k + "=-1",text)
            check(edit != text,0,"missing fixture field")
            try:
                read(edit)
            except (ValueError, AssertionError):
                rejected += 1
            else:
                raise ValueError("accepted invalid counter " + k)
    for k in ("advance","skipped","verified","logical","saved"):
        edit = re.sub(r"\b" + k + r"=\d+", k+"=0", text)
        try:
            read(edit)
        except (ValueError, AssertionError):
            rejected += 1
        else:
            raise ValueError("accepted bad totals " + k)
    return dict(checks="PASS", rejected=rejected, counters=data)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    group = cli.add_mutually_exclusive_group(required=True)
    for arg in ("archive", "log", "check"):
        group.add_argument("--"+arg, type=Path)
    args = cli.parse_args()
    print(json.dumps(archive(args.archive) if args.archive else verify(args.check) if args.check
                     else read(args.log.read_text(encoding="utf-8",errors="replace")),indent=2))
