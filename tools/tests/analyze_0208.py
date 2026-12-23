"""Read-only 0208 evidence. Episode snapshots and recovery attempts overlap."""
import argparse
import bisect
import csv
import hashlib
import json
import math
from pathlib import Path
import re

from analyze_0206 import analyze as previous, check, percent

FIELDS = ("modelwait linked first busy retry lead scan cas service first_wait busy_wait "
          "retry_wait unknown").split()
ROUTES = {"gcm-queue208": ("gcm-episode206", "seq"),
          "gcm-recover208": ("gcm-age206", "ordinal")}


def numbers(text, n):
    row = {}
    for item in text.split():
        k, eq, value = item.partition("=")
        check(eq and k not in row and value.isascii() and value.isdecimal() and int(value) < 2**64,
              n, "duplicate or invalid field")
        row[k] = int(value)
    return row


def analyze(lines):
    parents, snapshots, groups, flow_hz, lead = {}, {}, {}, {}, {}
    pulls = {}
    wide = {}

    def stream():
        for n, raw in enumerate(lines, 1):
            yield raw
            m = re.match(r"^\[([^]]+)\]\s*(.*)$", raw.strip())
            if not m:
                continue
            tag, data = m.groups()
            if tag == "gcm-flow202":
                fields = dict(t.split("=", 1) for t in data.split())
                flow_hz[int(fields["ordinal"])] = int(fields["hz"])
            if tag in ("gcm-episode206", "gcm-age206"):
                row = numbers(data, n)
                parents[tag, row.get("ordinal", row.get("seq"))] = row
            if tag == "pull207":
                parent = numbers(data,n)
                pulls[parent["present"]] = parent
            if tag == "pull208":
                r = numbers(data,n)
                check(set(r)=={"present","draws","logical","written","pressure"},n,"wide subset fields")
                full = pulls.get(r["present"])
                check(full and 0 < r["draws"] <= full["wide"] and r["pressure"] <= r["draws"] and
                      0 < r["written"] <= full["wide_written"] and r["logical"] <= full["wide_logical"]
                      and 4*r["written"] <= 3*r["logical"],n,"wide subset bounds")
                check(not wide or r["present"]>wide["last_present"],n,"duplicate wide subset")
                wide["last_present"]=r.pop("present")
                for k,v in r.items():
                    wide[k]=wide.get(k,0)+v
            if tag == "pipe208":
                row = numbers(data, n)
                check(not lead and set(row) == set("offered admitted entered startup_us abandoned".split()),
                      n, "lead fields")
                check(row["entered"] + row["abandoned"] <= row["admitted"] <= row["offered"],
                      n, "lead accounting")
                lead.update(row)
            if tag not in ROUTES:
                continue
            name, key = ROUTES[tag]
            row = numbers(data, n)
            check(set(row) == set(FIELDS + [key, "hz"]), n, "receipt fields")
            parent = parents.get((name, row[key]))
            check(parent and parent["modelwait"] == row["modelwait"] and
                  0 < row["linked"] <= parent["forwarded"], n, "receipt parent")
            hz = parent.get("hz", flow_hz.get(row[key]))
            check(row["hz"] and row["hz"] == hz, n, "clock mismatch")
            check(row["first"] + row["busy"] + row["retry"] == row["linked"], n, "receipt bins")
            check(row["lead"] + row["scan"] + row["cas"] + row["service"] + row["unknown"] ==
                  row["modelwait"], n, "model wait not conserved")
            check(sum(row[k+"_wait"] for k in ("first","busy","retry")) == row["scan"] + row["cas"]
                  and all(row[k] or not row[k+"_wait"] for k in ("first","busy","retry")),
                  n, "queue wait not conserved")
            if key == "seq":
                check(not snapshots or (row[key] > snapshots[key] and all(
                    row[k] >= snapshots[k] for k in FIELDS)), n, "snapshot decreased")
                snapshots.update(row)
            else:
                check(row[key] not in groups, n, "duplicate flow")
                groups[row[key]] = row

    out = previous(stream())

    def summary(data, parent):
        if not data or not parent:
            return None
        row = {k: data[k] for k in FIELDS}
        # Missing child rows have no proved contribution. Do not assign them
        # to queue execution, even if a sibling from that run was matched.
        row["unknown"] += parent["modelwait"] - row["modelwait"]
        row["modelwait"] = parent["modelwait"]
        row["hz"] = parent["hz"]
        row["queue_ticks"] = row["scan"] + row["cas"]
        row["queue_pct_of_modelwait"] = percent(row["queue_ticks"], row["modelwait"])
        row["queue_pct_of_request_to_write"] = percent(row["queue_ticks"], parent["queue"])
        row["linked_pct"] = percent(row["linked"], parent["forwarded"])
        return row

    totals = {k: sum(row[k] for row in groups.values()) for k in FIELDS} if groups else None
    out["gcm_queue208_latest"] = summary(snapshots, out["gcm_episode206_latest"])
    out["gcm_recover208"] = summary(totals, out["gcm_age206"])
    if wide:
        wide["saved_bytes"] = wide["logical"] - wide["written"]
        wide["note"] = "9-16 streams only; subset of pull207, not an extra saving"
    out["pull208"] = wide or None
    out["pipe208"] = lead or None
    if lead:
        lead["mean_startup_us"] = lead["startup_us"] / lead["entered"] if lead["entered"] else None
    return out


def read(path):
    with path.open(encoding="utf-8-sig", errors="replace") as f:
        return analyze(f)


def verify(folder):
    for which in ("1","2"):
        for tag, field in (("queue","gcm_queue208_latest"), ("recover","gcm_recover208")):
            row = read(folder / (tag+"208_"+which+".log"))[field]
            check((row is None) if which == "1" else row and row["linked"] == row["first"] == 1,
                  0, "bridge coverage")
    for name in ("episode206_2", "age206_2"):
        out = read(folder / (name+".log"))
        check(not out["gcm_queue208_latest"] and not out["gcm_recover208"], 0, "false attribution")
    stage = "[gcm-stages200] seq=7 hz=1000 owner=1 job=1 queue=20 input=10 tries=121"
    age = ("[gcm-episode206] seq=7 hz=1000 direct=1 forwarded=1 input=10 assembly=2 sent=4 "
           "noissue=4 queue=20 premodel=3 modelwait=10 produce=5 nomodel=2")
    q = ("[gcm-queue208] seq=7 hz=1000 modelwait=10 linked=1 first=1 busy=0 retry=0 "
         "lead=1 scan=2 cas=1 service=4 first_wait=3 busy_wait=0 retry_wait=0 unknown=2")
    rows = [stage,age,q]
    result = analyze(rows + [x.replace("seq=7", "seq=8") for x in rows])
    check(result["gcm_queue208_latest"]["queue_ticks"] == 3, 0, "cumulative double count")
    invalid = [[stage,q], rows+[q], [stage,age,q+" linked=1"]]
    for a,b in (("hz=1000","hz=1"), ("seq=7","seq=8"), ("first=1","first=0"),
                ("unknown=2","unknown=3"), ("first_wait=3","first_wait=2"),
                ("cas=1","cas=-1"), ("linked=1","linked=2"), ("service=4","service=4.0")):
        invalid.append([stage,age,q.replace(a,b)])
    parent = ("[pull207] present=11 exact=0 compact=1 direct_bytes=120 reused_bytes=0 "
              "wide=2 wide_logical=400 wide_written=240 wide_direct=1")
    child = "[pull208] present=11 draws=1 logical=200 written=120 pressure=1"
    pipe = "[pipe208] offered=12 admitted=10 entered=8 startup_us=12 abandoned=2"
    verified = analyze([parent,child,pipe])
    check(verified["pull208"]["saved_bytes"]==80 and verified["pipe208"]["mean_startup_us"]==1.5,
          0,"subset or lead summary")
    invalid.extend([[child],[parent,child,child],[parent,child.replace("pressure=1","pressure=2")],
                    [pipe,pipe],[pipe.replace("entered=8","entered=9")]])
    for case in invalid:
        try:
            analyze(case)
        except ValueError:
            continue
        raise ValueError("bad receipt accepted")
    print("ANALYZE208 PATHS=2 DIRECT=EXCLUDED CUMULATIVE=PASS REJECTED="+str(len(invalid)))


def archive(folder):
    """Bound the historical opportunities. hp_* is flushed every 256 attempts,
    so it cannot identify the queue or be attributed to an individual frame."""
    manifest = {name: digest.lower() for digest,name in (x.split(None,1) for x in
                (folder/"SHA256SUMS.txt").read_text(encoding="utf-8-sig").splitlines() if x.strip())}
    hashes = {}
    for name in ("play_err.txt","perf_0190.csv","frames.csv"):
        with (folder/name).open("rb") as f:
            hashes[name] = hashlib.file_digest(f,"sha256").hexdigest()
        check(hashes[name] == manifest[name],0,"capture digest "+name)
    log = (folder/"play_err.txt").read_text(encoding="utf8",errors="replace")
    perf = [(float(t),float(f),int(d),int(h),int(b)) for t,f,d,h,b in re.findall(
        r"\[perf\] t=([\d.]+) fps=([\d.]+) draws=(\d+) .*?h=(\d+)/.*?busy=(\d+)ms",log)]
    with (folder/"perf_0190.csv").open(encoding="utf-8-sig") as f:
        windows = list(csv.DictReader(f))
    with (folder/"frames.csv").open(encoding="utf-8-sig") as f:
        frames = [(float(r["qpc_s"]),float(r["interval_ms"])) for r in csv.DictReader(f)]
    check(all(a[0] <= b[0] for a,b in zip(frames,frames[1:])),0,"frame order")
    ticks = [a for a,_ in frames]
    phase = [numbers(s,0) for s in re.findall(r"^\[gcm-halt-phase\]\s+(.+)$",log,re.M)]
    producers = [numbers(x.split(" pc226_candidate")[0],0) for x in
                 re.findall(r"^\[producer192\]\s+(.+)$",log,re.M)]
    check(phase and (not producers or len(phase)==len(producers)),0,"incomplete groups")
    clock = {int(w["qpc_hz"]) for w in windows} | {x["qpc_hz"] for x in phase}
    check(len(clock)==1,0,"mixed clocks")
    hz = clock.pop()
    total = lambda key: sum(int(r[key]) for r in windows)
    merged = {k:sum(x[k] for x in phase) for k in phase[0] if k!="qpc_hz"}
    for key,other in (("paired","hp_paired"),("unpaired","hp_unpaired"),
                      ("wait_to_put_qpc_sum","hp_wait_to_put_qpc"),("put_to_return_qpc_sum","hp_put_to_ret_qpc")):
        check(merged[key]==total(other),0,"phase/CSV disagreement")
    before,after = merged["wait_to_put_qpc_sum"],merged["put_to_return_qpc_sum"]
    attempts = merged["paired"]+merged["unpaired"]
    check(attempts==256*len(phase),0,"incomplete phase")
    seen = sum(r["seen"] for r in producers)
    eligible = sum(r["wait"] for r in producers)
    check(eligible<=before,0,"producer overlap")
    bands = {t:[] for t in ("6-10K","10-12K","12-15K","15K+")}
    timed = []
    for idx,(w,(stamp,fps,draws,halt,busy)) in enumerate(zip(windows,perf)):
        start, end = int(w["qpc_start"])/hz, int(w["qpc_end"])/hz
        if (not fps or draws<6000 or not 0.8<=end-start<=1.2 or abs(stamp-end)>0.1 or
                abs(busy*1000-int(w["busy_us"]))>1500 or abs(halt*1000-int(w["halt_us"]))>1500):
            continue
        i, j = bisect.bisect_right(ticks,start), bisect.bisect_right(ticks,end)
        if j<=i:
            continue
        r = dict(window=idx, fps=fps, draws=draws, n=j-i,
                 busy_us=int(w["busy_us"]), halt_us=int(w["halt_k2_us"]),
                 ring_us=int(w["ring_wait_us"]), vb=int(w["pull_committed_vb_bytes"]),
                 span_ms=(end-start)*1000, intervals=[v for _,v in frames[i:j]])
        timed.append(r)
        band = "15K+" if draws>=15000 else "12-15K" if draws>=12000 else "10-12K" if draws>=10000 else "6-10K"
        bands[band].append(r)

    def summarize(items):
        if not items:
            return None
        values = sorted(x for r in items for x in r["intervals"])
        count = len(values)
        avg = lambda field: sum(r[field] for r in items)/count
        return dict(windows=len(items), returns=count, worst_window_fps=min(r["fps"] for r in items),
                    p50=values[math.ceil(.50*count)-1],p95=values[math.ceil(.95*count)-1],
                    p99=values[math.ceil(.99*count)-1],maximum=values[-1],
                    over20=sum(v>20 for v in values),ms_per_return=avg("span_ms"),
                    busy_ms_per_return=avg("busy_us")/1000,halt_k2_ms_per_return=avg("halt_us")/1000,
                    vb_per_return=avg("vb"),ring_us_per_return=avg("ring_us"),
                    windows_over20ms=[r["window"] for r in items if r["fps"]<50])
    worst = min((r for r in timed if r["draws"]>=12000),key=lambda r:r["fps"],default=None)
    return dict(capture=folder.name, hashes=hashes, hz=hz, phase_groups=len(phase), phase=merged,
                k2_us=total("halt_k2_us"), k2_attempts=total("halt_k2_n"), grouped_attempts=attempts,
                unmatched_attempts_pct=percent(merged["unpaired"],attempts),
                wait_to_put_ms=before*1000/hz,put_to_return_ms=after*1000/hz,
                wait_to_put_pct_paired=percent(before,before+after),
                producer192_seen=seen if producers else None,
                producer192_eligible_ms=eligible*1000/hz if producers else None,
                producer192_pct_paired_before=percent(eligible,before) if producers else None,
                ring_count=total("ring_wait_count"),ring_us=total("ring_wait_us"),
                vb_ring_flushes=total("flush_vertex_ring"), fence_us=total("fence_wait_us"),
                vb_committed=total("pull_committed_vb_bytes"), model_queue_ticks=None,
                matched_windows={b:summarize(v) for b,v in bands.items()},
                worst_12k_plus={k:v for k,v in worst.items() if k!="intervals"} if worst else None,
                note="Per-window rates use QPC-matched Present returns. The 256-attempt phase sums are capture-wide only.")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    group = cli.add_mutually_exclusive_group(required=True)
    group.add_argument("--check", type=Path)
    group.add_argument("--log", type=Path)
    group.add_argument("--archive", type=Path)
    args = cli.parse_args()
    if args.check:
        verify(args.check)
    else:
        print(json.dumps(archive(args.archive) if args.archive else read(args.log),indent=2))
