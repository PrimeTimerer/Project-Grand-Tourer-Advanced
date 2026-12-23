"""Read one stderr capture. Count CPU copies separately from submitted uploads."""
import argparse
import json
from pathlib import Path
import re

from analyze_0204 import analyze as previous, check, percent


FIELDS = {
    "group205": "pairs combined early_taken yielded skipped refused",
    "gap205": "present ranges rows bytes eligible eligible_bytes fast fast_bytes",
}
TAG = re.compile(r"^\[(" + "|".join(FIELDS) + r")\]\s*(.*)$")


def analyze(lines):
    out = dict.fromkeys(FIELDS)

    def stream():
        for n, raw in enumerate(lines, 1):
            yield raw
            m = TAG.match(raw.strip())
            if not m:
                continue
            key, payload = m.groups()
            row = {}
            for token in payload.split():
                k, eq, v = token.partition("=")
                check(eq and k not in row and v.isascii() and v.isdecimal(), n, "bad count")
                row[k] = int(v)
            check(row.keys() == set(FIELDS[key].split()), n, "unexpected fields")
            if key == "group205":
                check(out[key] is None, n, "duplicate worker session")
                # An absent first owner can leave just the second leaf started.
                # A shutdown snapshot may also include an outstanding pair.
                other = row["pairs"] - row["combined"] - row["yielded"] - row["skipped"]
                check(other >= 0 and row["early_taken"] <= 2 * row["pairs"], n, "pair accounting")
                row["unclassified"] = other
                row["both_started_pct"] = percent(row["combined"], row["pairs"])
                out[key] = row
                continue
            check(0 < row["ranges"] <= row["rows"] <= row["bytes"], n, "copy totals")
            check(row["fast"] <= row["eligible"] <= row["ranges"] and
                  row["fast_bytes"] <= row["eligible_bytes"] <= row["bytes"], n, "subset")
            for k in ("fast", "eligible"):
                b = row[k + "_bytes"]
                check(bool(row[k]) == bool(b) and b >= row[k]*128*8 and b % 4 == 0,
                      n, "row counts")
            check((row["fast"] == row["eligible"]) ==
                  (row["fast_bytes"] == row["eligible_bytes"]), n, "copy subset bytes")
            if out[key] is None:
                out[key] = dict(groups=0, **{k: 0 for k in row if k != "present"})
            out[key]["groups"] += 1
            for k, v in row.items():
                if k != "present":
                    out[key][k] += v

    out.update(previous(stream()))
    g = out["gap205"]
    if g:
        g["eligible_payload_pct"] = percent(g["eligible_bytes"], g["bytes"])
        g["accelerated_payload_pct"] = percent(g["fast_bytes"], g["bytes"])
    return out


def read(path):
    with path.open(encoding="utf-8-sig", errors="replace") as f:
        return analyze(f)


def verify(pipeline, pull):
    for name in ("check", "shadow"):
        row = read(pipeline / (name + ".log"))
        if not row["queue204"] or not row["group205"] or row["gap205"] is not None:
            raise ValueError("missing producer log")
    for name, fast in (("gap205_default", 14), ("gap205_off", 0)):
        row = read(pull / (name + ".log"))["gap205"]
        if not row or row["ranges"] != 28 or row["fast"] != fast or row["groups"] != 1:
            raise ValueError("coverage")
    g = "[group205] pairs=4 combined=1 early_taken=1 yielded=0 skipped=2 refused=3"
    p = "[gap205] present=4 ranges=2 rows=256 bytes=2048 eligible=1 eligible_bytes=1024 fast=1 fast_bytes=1024"
    row = analyze([p, g, p])
    if (row["group205"]["unclassified"] != 1 or row["gap205"]["accelerated_payload_pct"] != 50 or
            row["gap205"]["fast_bytes"] != 2048 or any(analyze([]).values())):
        raise ValueError("aggregation")
    invalid = ([g, g], [g.replace("pairs=4", "pairs=2")], [g.replace("early_taken=1", "early_taken=9")],
               [p.replace("fast=1", "fast=2")], [p.replace("fast_bytes=1024", "fast_bytes=4")],
               [p + " rows=1"], [g.replace("skipped=2", "skipped=-2")], [p.replace("eligible=1 ", "")])
    for lines in invalid:
        try:
            analyze(lines)
        except ValueError:
            continue
        raise ValueError("bad log accepted")
    print(f"TRACE205 FIXTURES=4 REJECTED={len(invalid)} NULL_OK=1")


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", nargs=2, type=Path, metavar=("PIPELINE", "PULL"))
    ap.add_argument("path", nargs="?", type=Path)
    args = ap.parse_args()
    if args.check and not args.path:
        verify(*args.check)
    elif args.path and not args.check:
        print(json.dumps(read(args.path), indent=2))
    else:
        ap.error("provide a single stderr file or --check PIPELINE PULL")
