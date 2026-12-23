"""Read a single run. A host claim is not the start of a guest SPURS job."""
import argparse
import json
from pathlib import Path
import re

from analyze_0203 import analyze as previous, check, percent

FIELDS = {
    "queue204": "posted claimed wait_us max_us suppressed",
    "standby204": "intervals arrivals active_at_stop",
    "pack204": "present issued logical written saved staged ring_room",
    "sm204": "armed site13220 site13790 cancel taken stale late bad",
    "pipe204": "site13220 site13790 cancel taken stale late bad",
}
TAG = re.compile(r"^\[(" + "|".join(FIELDS) + r")\]\s*(.*)$")


def analyze(lines):
    result = dict.fromkeys(FIELDS)

    def stream():
        for n, raw in enumerate(lines, 1):
            yield raw
            match = TAG.match(raw.strip())
            if not match:
                continue
            tag, payload = match.groups()
            row = {}
            for token in payload.split():
                k, sep, v = token.partition("=")
                check(k not in row and sep and v.isascii() and v.isdecimal(), n, "numeric field")
                row[k] = int(v)
            check(row.keys() == set(FIELDS[tag].split()), n, "unknown layout")
            if tag == "pack204":
                check(0 < row["issued"] and max(row["staged"], row["ring_room"]) <= row["issued"]
                      and row["logical"] == row["saved"] + row["written"]
                      and 0 < 4*row["written"] <= 3*row["logical"], n, "packing")
                # This family is a subset of pack201. Room and staging may overlap.
                if not result[tag]:
                    result[tag] = dict(groups=0, **{k: 0 for k in row if k != "present"})
                result[tag]["groups"] += 1
                for k in row:
                    if k != "present":
                        result[tag][k] += row[k]
                continue
            check(result[tag] is None, n, "multiple sessions")
            if tag == "standby204":
                check(row["arrivals"] <= row["intervals"] and row["active_at_stop"] <= 1,
                      n, "standby")
            elif tag == "queue204":
                c = row["claimed"]
                check(c <= row["posted"] and row["max_us"] <= row["wait_us"] <= c*row["max_us"],
                      n, "queue")
                row["mean_ready_to_claim_us"] = round(row["wait_us"]/c, 4) if c else None
                row["unclaimed_at_stop"] = row["posted"]-c
            else:
                at = row["site13220"] + row["site13790"]
                ended = sum(row[k] for k in ("cancel", "taken", "stale", "late", "bad"))
                check(ended <= at <= row.get("armed", at), n, "site accounting")
                row.update(sites=at, pending=at-ended, taken_per_site_pct=percent(row["taken"], at))
            result[tag] = row

    result.update(previous(stream()))
    d, q = result["dispatch203"], result["queue204"]
    if d and q:
        check(q["suppressed"] <= d["notifications"], 0, "wake accounting")
        d["notifications"] -= q["suppressed"]
    elif d and result["standby204"]:
        d["notifications"] = None
    if result["sm204"] and result["pipe204"]:
        check(result["sm204"]["sites"] + result["pipe204"]["sites"] <= result["sm204"]["armed"],
              0, "overlapping producer routes")
    p = result["pack204"]
    if p:
        p["subset_saved_pct"] = percent(p["saved"], p["logical"])
    return result


def read(path):
    with path.open(encoding="utf-8-sig", errors="replace") as f:
        return analyze(f)


def verify(folder):
    for name in ("cost_check", "pipe_check", "pipe_shadow", "pipe_standby_off"):
        data = read(folder/(name + ".log"))
        if not data["queue204"] or not data["standby204"] or not data["dispatch203"]:
            raise ValueError("missing host log")
    p = "[pack204] present=2 issued=2 logical=80 written=56 saved=24 staged=2 ring_room=1"
    d = "[dispatch203] alerts=0 joined=0 solo=30 direct=27"
    q = "[queue204] posted=30 claimed=27 wait_us=54 max_us=4 suppressed=25"
    row = analyze([p, p, d, q])
    if (row["pack204"]["saved"] != 48 or row["dispatch203"]["notifications"] != 5 or
            row["queue204"]["mean_ready_to_claim_us"] != 2 or any(analyze([]).values())):
        raise ValueError("counters")
    for lines in ([q, q], [p.replace("saved=24", "saved=23")], [d.replace("joined=0","joined=3")],
                  [d, q.replace("suppressed=25", "suppressed=31")], [q.replace("claimed=27","claimed=31")]):
        try:
            analyze(lines)
        except ValueError:
            continue
        raise ValueError("invalid data accepted")
    print("TRACE204 HOST_FIXTURES=4 REJECTED=5 NULL_OK=1")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    parser.add_argument("path", type=Path)
    args = parser.parse_args()
    if args.check:
        verify(args.path)
    else:
        print(json.dumps(read(args.path), indent=2))
