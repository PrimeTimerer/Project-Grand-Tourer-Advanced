"""Read one stderr capture. Omitted families stay unknown, never zero-filled."""
import argparse
import json
from pathlib import Path
import re

FIELDS = {
    "req203": "caller first d1_3 d4_15 d16plus slot_reads cas_retries fast_scans",
    "sm203": "armed site13220 site13790 cancel taken stale late bad",
    "dispatch203": "alerts joined solo direct",
    "pack203": "present issued logical written saved pitch width quad",
}
PATTERN = re.compile(r"^\[(" + "|".join(FIELDS) + r")\]\s*(.*)$")


def check(ok, line, why):
    if not ok:
        raise ValueError(f"line {line}: {why}")


def percent(a, b):
    return round(100*a/b, 4) if b else None


def analyze(lines):
    requests, owner, dispatch, pack = {}, None, None, None
    for n, raw in enumerate(lines, 1):
        match = PATTERN.match(raw.strip())
        if not match:
            continue
        tag, payload = match.groups()
        row = {}
        for item in payload.split():
            k, sep, v = item.partition("=")
            check(k not in row and sep and v, n, "missing or duplicate field")
            if k != "caller":
                check(v.isascii() and v.isdecimal(), n, "expected unsigned integer")
                v = int(v)
            row[k] = v
        check(set(row) == set(FIELDS[tag].split()), n, "unknown layout")
        if tag == "req203":
            caller = row.pop("caller")
            check(caller in ("008EB19C", "00C2B498") and caller not in requests, n, "caller")
            used = row["d1_3"] + row["d4_15"] + row["d16plus"]
            jobs = row["first"] + used
            walked = row["slot_reads"] - row["cas_retries"] - jobs
            check(jobs and row["d1_3"] + 4*row["d4_15"] + 16*row["d16plus"] <= walked
                  and row["fast_scans"] <= min(walked, used + row["cas_retries"]), n, "scan bounds")
            if not row["d16plus"]:
                check(walked <= 3*row["d1_3"] + 15*row["d4_15"], n, "depth upper bound")
            requests[caller] = dict(row, requests=jobs, occupied_steps=walked,
                                    first_pct=percent(row["first"], jobs),
                                    depth_ge4_pct=percent(used-row["d1_3"], jobs))
        elif tag == "sm203":
            admitted = row["site13220"] + row["site13790"]
            ended = sum(row[k] for k in ("cancel", "taken", "stale", "late", "bad"))
            check(owner is None and ended <= admitted <= row["armed"], n, "owner totals")
            owner = dict(row, admitted=admitted, unresolved=admitted-ended,
                         taken_per_armed_pct=percent(row["taken"], row["armed"]),
                         taken_per_admitted_pct=percent(row["taken"], admitted))
        elif tag == "dispatch203":
            check(dispatch is None and row["joined"] <= min(row["alerts"], row["solo"])
                  and row["direct"] <= row["solo"], n, "scheduler totals")
            dispatch = dict(row, notifications=row["alerts"] + row["solo"] - row["joined"])
        else:
            # These are disjoint from pack202 but already included in pack201.
            # The three reasons within pack203 can overlap.
            reasons = [row[k] for k in ("pitch", "width", "quad")]
            check(0 < row["issued"] <= sum(reasons) and max(reasons) <= row["issued"]
                  and 0 < row["written"] <= row["logical"]*3//4
                  and row["logical"] == row["written"] + row["saved"], n, "pack totals")
            if pack is None:
                pack = dict(groups=0, **{k:0 for k in row if k != "present"})
            pack["groups"] += 1
            for k in row:
                if k != "present":
                    pack[k] += row[k]
    if pack:
        pack["subset_saved_pct"] = percent(pack["saved"], pack["logical"])
    return {"req203": requests or None, "sm203": owner, "dispatch203": dispatch, "pack203": pack}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    with args.log.open(encoding="utf-8-sig", errors="replace") as stream:
        print(json.dumps(analyze(stream), indent=2))
