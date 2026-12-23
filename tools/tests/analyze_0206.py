"""One-run, read-only audit. QPC intervals overlap across producers.
Only charge clipped time from the same FIFO wait. Missing tags stay null.
"""
import argparse
import json
from pathlib import Path
import re

from analyze_0205 import analyze as previous, check, percent

INPUT = ("offered admitted batches members largest early refused certified car_batches car_members "
         "preplanned plan_batches plan_members started_members started_batches wakes").split()
WIDE = "dispatches claimed started slot_scans yielded largest".split()
PULL = "present exact compact direct_bytes reused_bytes wide wide_logical wide_written wide_direct".split()
AGE = ("ordinal count direct forwarded input assembly sent noissue queue premodel modelwait "
       "produce nomodel").split()
PHASE = ("model_prepare model_counter_call model_submit pending_created pending_age flush_size_gt "
         "flush_explicit flush_unknown flush_empty flush_fallback flush_post model_queue "
         "aggregate_queue model_cas aggregate_cas model_ready aggregate_ready model_ready_skip "
         "aggregate_ready_skip counter_disabled counter_applied counter_original unknown").split()
TAG = re.compile(r"^\[(input206|cohort207|pull207|req206|gcm-flow202|gcm-age206|gcm-stages200|gcm-episode206)\]\s*(.*)$")


def analyze(lines):
    stats = {}
    wide = {}
    pull = {}
    phases = {}
    ages = {}
    flows = {}
    episodes = {}
    snapshots = {}
    clock = set()

    def consume():
        for line, raw in enumerate(lines, 1):
            yield raw
            parsed = TAG.match(raw.strip())
            if not parsed:
                continue
            tag, text = parsed.groups()
            row = {}
            for field in text.split():
                k, eq, v = field.partition("=")
                check(eq and k not in row, line, "duplicate or malformed field")
                if tag == "gcm-stages200" and k not in ("seq","hz","owner","job","queue","input","tries"):
                    continue
                if tag == "gcm-flow202" and k not in ("ordinal","count","input","queue","hz","owner","job"):
                    continue
                if k == "phase" and tag == "req206":
                    check(v in PHASE, line, "unknown phase")
                    row[k] = v
                else:
                    check(v.isascii() and v.isdecimal() and int(v) < 1 << 64, line, "invalid counter")
                    row[k] = int(v)
            if tag == "input206":
                check(not stats and set(row) == set(INPUT), line, "input fields")
                check(row["offered"] == row["admitted"] + row["refused"], line, "admission")
                check(row["preplanned"] <= row["certified"] <= row["admitted"] and
                      row["wakes"] <= row["admitted"] and row["early"] <= row["members"],
                      line, "input coverage")
                check(row["plan_members"] <= row["car_members"] and row["car_members"] <= row["members"] and
                      row["plan_batches"] <= row["car_batches"] <= row["batches"], line, "provenance")
                for prefix in ("", "car_", "plan_"):
                    b = row[prefix+"batches"]
                    check(2*b <= row[prefix+"members"] <= 8*b, line, "cohort size")
                check((not row["batches"] and not row["largest"]) or
                      (row["batches"] and 2 <= row["largest"] <= 8 and
                       row["largest"] <= row["members"] <= row["largest"]*row["batches"]),
                      line, "largest")
                check(row["started_batches"] <= row["batches"] and
                      2*row["started_batches"] <= row["started_members"] <= row["members"], line, "starts")
                stats.update(row)
            elif tag == "pull207":
                check(set(row) == set(PULL), line, "pull fields")
                check(row["wide_direct"] <= row["wide"] and
                      bool(row["wide"]) == bool(row["wide_logical"]) == bool(row["wide_written"]) and
                      4*row["wide_written"] <= 3*row["wide_logical"], line, "wide transfer")
                check(row["exact"] or row["compact"] or row["wide"], line, "empty pull report")
                check(row["exact"] or row["compact"] or not (row["direct_bytes"] or row["reused_bytes"]),
                      line, "pressure route")
                check(not pull or pull["last_present"] < row["present"], line, "duplicate or reordered pull")
                pull["last_present"] = row.pop("present")
                for k, value in row.items():
                    pull[k] = pull.get(k, 0) + value
            elif tag == "cohort207":
                check(not wide and set(row) == set(WIDE), line, "wide fields or duplicate session")
                n, claims = row["dispatches"], row["claimed"]
                check(row["started"] + row["yielded"] <= claims and row["slot_scans"] <= 8*n and
                      row["slot_scans"] % 8 == 0, line, "wide work")
                check((n == claims == row["largest"] == 0) or
                      (n and 1 <= row["largest"] <= 8 and n-1+row["largest"] <= claims <= n*row["largest"]),
                      line, "wide dispatch size")
                wide.update(row)
            elif tag == "req206":
                check(set(row) == {"phase","ticks","count","qpc_hz","retries"}, line, "phase fields")
                name = row.pop("phase")
                check(name not in phases and row["qpc_hz"] > 0, line, "clock or repeated session")
                clock.add(row["qpc_hz"])
                row["sum_us"] = round(row["ticks"] * 1e6 / row["qpc_hz"], 4)
                phases[name] = row
            elif tag == "gcm-stages200":
                check(set(row)=={"seq","hz","owner","job","queue","input","tries"} and row["hz"] and
                      row["seq"] not in snapshots,line,"stage identity")
                snapshots[row["seq"]]=row
                clock.add(row["hz"])
            elif tag == "gcm-episode206":
                check(set(row)==set(AGE[2:]+["seq","hz"]) and row["seq"] in snapshots,line,"missing stage")
                parent=snapshots[row["seq"]]
                check(all(row[k]==parent[k] for k in ("hz","input","queue")) and
                      row["forwarded"]<=parent["owner"] and
                      0<row["direct"]+row["forwarded"]<=parent["owner"]+parent["job"],line,"stage coverage")
                check(row["assembly"]+row["sent"]+row["noissue"]==row["input"] and
                      row["premodel"]+row["modelwait"]+row["produce"]+row["nomodel"]==row["queue"],
                      line,"episode overlap")
                check(not episodes or (episodes["seq"]<row["seq"] and
                      all(row[k]>=episodes[k] for k in AGE[2:])),line,"decreasing snapshot")
                episodes.update(row)
            elif tag == "gcm-flow202":
                check(len(row) == 7 and row["hz"] and row["count"] and
                      row["ordinal"] not in flows, line, "flow identity")
                clock.add(row["hz"])
                flows[row["ordinal"]] = row
            else:
                check(set(row) == set(AGE) and row["ordinal"] not in ages, line, "age identity")
                check(row["input"] == row["assembly"] + row["sent"] + row["noissue"] and
                      row["queue"] == row["premodel"] + row["modelwait"] + row["produce"] + row["nomodel"],
                      line, "double counting")
                check((row["direct"] or not row["assembly"]+row["sent"]) and
                      (row["forwarded"] or not row["premodel"]+row["modelwait"]+row["produce"]),
                      line, "unwitnessed interval")
                ages[row["ordinal"]] = row

    out = previous(consume())
    check(len(clock) <= 1, 0, "inconsistent QPC frequency")
    if wide:
        # A failed claim can be returned and dispatched again. These are
        # attempts, never unique jobs or deadline receipts. The two counter
        # families are separate snapshots, not an atomic join.
        wide["started_per_claim_pct"] = percent(wide["started"], wide["claimed"])
    if stats:
        if not wide:
            check(stats["members"] <= stats["admitted"] and stats["car_members"] <= stats["certified"] and
                  stats["plan_members"] <= stats["preplanned"], 0, "legacy coverage")
            check(stats["largest"] <= 4, 0, "wide size without cohort207 instrumentation")
            for prefix in ("", "car_", "plan_"):
                check(stats[prefix+"members"] <= 4*stats[prefix+"batches"], 0, "legacy size")
        if wide:
            # The same yielded leaf can be claimed more than once.
            check(stats["members"] <= stats["admitted"] + wide["yielded"] and
                  stats["car_members"] <= stats["certified"] + wide["yielded"] and
                  stats["plan_members"] <= stats["preplanned"] + wide["yielded"], 0, "claim bounds")
            stats["claim_attempts_per_100_admitted"] = percent(stats["members"],stats["admitted"])
        else:
            stats["claimed_member_pct"] = percent(stats["members"],stats["admitted"])
        stats["multi_start_pct_of_claimed_groups"] = percent(stats["started_batches"],stats["batches"])
        # Stop counters can include in-flight claims. They are not receipts.
        stats["started_member_pct"] = percent(stats["started_members"],stats["members"])
        stats["note"] = "starts include singleton remnants; car groups count claims, not handoffs"
    totals = None
    if ages:
        totals = dict.fromkeys(AGE[2:],0)
        for n, row in ages.items():
            f = flows.get(n)
            check(f and all(f[k] == row[k] for k in ("count","input","queue")), n, "orphan or mismatched flow")
            check(row["forwarded"] <= f["owner"] and
                  0 < row["direct"]+row["forwarded"] <= f["job"]+f["owner"] <= f["count"], n, "join counts")
        for n, f in flows.items():
            if n in ages:
                for k in AGE[2:]:
                    totals[k] += ages[n][k]
            else:
                totals["input"] += f["input"]
                totals["noissue"] += f["input"]
                totals["queue"] += f["queue"]
                totals["nomodel"] += f["queue"]
        totals["flow_groups"] = len(flows)
        totals["split_groups"] = len(ages)
        totals["hz"] = next(iter(clock))
        totals["input_covered_pct"] = percent(totals["input"]-totals["noissue"], totals["input"])
        totals["queue_covered_pct"] = percent(totals["queue"]-totals["nomodel"], totals["queue"])
    out["input206"] = stats or None
    out["cohort207"] = wide or None
    if pull:
        pull["wide_saved_bytes"] = pull["wide_logical"] - pull["wide_written"]
        pull["wide_saved_pct"] = percent(pull["wide_saved_bytes"],pull["wide_logical"])
        pull["note"] = "wide is part of pack204 and can overlap pressure-route draws"
    out["pull207"] = pull or None
    out["req206"] = phases or None
    out["req206_complete"] = len(phases) == len(PHASE) if phases else None
    out["gcm_age206"] = totals
    out["gcm_episode206_latest"] = episodes or None
    return out


def read(path):
    with path.open(encoding="utf-8-sig",errors="replace") as f:
        return analyze(f)


def verify(owner, inputs, counter):
    for key,route in (("1","direct"),("2","forwarded")):
        last = read(owner/("episode206_"+key+".log"))["gcm_episode206_latest"]
        check(last and last[route]==1 and last["seq"]>=121,0,"cumulative episode")
    first = read(owner/"age206_1.log")
    second = read(owner/"age206_2.log")
    check(first["gcm_age206"]["direct"] == second["gcm_age206"]["forwarded"] == 1,0,"routes")
    check(read(counter/"on.log")["req206_complete"] and not read(counter/"rollback.log")["req206"],0,"toggle")
    check(not read(inputs/"rollback.log")["input206"],0,"rollback")
    check(read(inputs/"keys.log")["input206"]["preplanned"] > 0,0,"identity")
    check(not read(inputs/"check.log")["input206"]["certified"],0,"identity leak")
    check(not read(inputs/"shadow.log")["input206"]["certified"],0,"shadow identity")
    check(not any(analyze([]).values()),0,"missing families")
    f = "[gcm-flow202] ordinal=0 count=2 input=10 queue=20 hz=1000 owner=1 job=1"
    a = ("[gcm-age206] ordinal=0 count=2 direct=1 forwarded=1 input=10 assembly=6 sent=4 "
         "noissue=0 queue=20 premodel=10 modelwait=7 produce=3 nomodel=0")
    i = ("[input206] offered=5 admitted=4 batches=1 members=4 largest=4 early=1 refused=1 "
         "certified=4 car_batches=1 car_members=4 preplanned=4 plan_batches=1 plan_members=4 "
         "started_members=3 started_batches=1 wakes=1")
    ag = analyze([f,a,i,f.replace("ordinal=0","ordinal=2")])["gcm_age206"]
    check(ag["input_covered_pct"] == ag["queue_covered_pct"] == 50,0,"missing groups")
    invalid = ([f,a,a],[a],[i,i],[f,a.replace("sent=4","sent=5")],[f,a.replace("produce=3","produce=2")],
               [f,a.replace("direct=1","direct=0")],[i.replace("largest=4","largest=2")],
               [i.replace("admitted=4","admitted=5")],[i.replace("preplanned=4","preplanned=3")],
               [i.replace("started_members=3","started_members=1")],[f,a,f],[i+" early=0"])
    w = "[cohort207] dispatches=1 claimed=8 started=6 slot_scans=8 yielded=1 largest=8"
    j = i.replace("offered=5","offered=9").replace("=4","=8")
    check(analyze([j,w])["cohort207"]["started_per_claim_pct"] == 75,0,"wide claims")
    if (inputs/"check207.log").is_file():
        check(read(inputs/"check207.log")["cohort207"] is not None,0,"wide telemetry")
    invalid += ([j], [j,w,w], [w.replace("claimed=8","claimed=7")],
                [w.replace("slot_scans=8","slot_scans=9")], [w.replace("yielded=1","yielded=3")],
                [w.replace("largest=8","largest=9")])
    p = ("[pull207] present=21 exact=1 compact=1 direct_bytes=80 reused_bytes=96 wide=2 "
         "wide_logical=200 wide_written=100 wide_direct=1")
    check(analyze([p,p.replace("present=21","present=22")])["pull207"]["wide_saved_bytes"]==200,
          0,"wide transfer accounting")
    invalid += ([p,p],[p.replace("wide_direct=1","wide_direct=3")],
                [p.replace("wide_written=100","wide_written=152")])
    for sample in invalid:
        try:
            analyze(sample)
        except ValueError:
            continue
        raise ValueError("corrupt log accepted")
    episode = "[gcm-episode206] seq=7 hz=1000 "+a.split("count=2 ")[1]
    stage = "[gcm-stages200] seq=7 hz=1000 owner=1 job=1 queue=20 input=10 tries=121"
    for data in ([episode], [stage, episode, episode], [stage,episode.replace("sent=4","sent=7")]):
        try:
            analyze(data)
        except ValueError:
            continue
        raise ValueError("bad snapshot accepted")
    print(f"ANALYZE206 ROUTES=2 FAMILIES=6 WIDE=8 PULL=PASS INVALID_REJECTED={len(invalid)+3} UNKNOWN=PASS")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--check", nargs=3, type=Path, metavar=("OWNER","INPUTS","COUNTER"))
    cli.add_argument("log",type=Path,nargs="?")
    args = cli.parse_args()
    if args.log and not args.check:
        print(json.dumps(read(args.log),indent=2))
    elif args.check and not args.log:
        verify(*args.check)
    else:
        cli.error("use one log file or --check OWNER INPUTS COUNTER")
