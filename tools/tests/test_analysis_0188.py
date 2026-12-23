"""Offline fixtures for Wave 4 counters and HALT phase coverage."""
from pathlib import Path
import sys

from test_analysis_0187 import load


def main():
    source = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "analyze_wave2_0186.py"
    analyzer = load(source)
    window = "[w2-window] qpc_s=1.0 flips=22 busy_us=609000 halt_us=365000"
    fifo = "[w4-fifo] frame=120 full=7 rebind=8 checked=4 bad=1"
    mismatch = "[w4-fifo-mismatch] disabled=1"
    upper = ("[w4-upper] pc=14480 mode=2 attempts=8 admitted=6 tiles=16 refused=2 cancelled=1 "
             "complete=4 stale=1 late=0 bad=0 lead_us=90 delivered=12")
    phase = ("[gcm-halt-phase] qpc_hz=1000000 paired=9 unpaired=3 put_before_wait=1 parks=9 "
             "prepark_skips=2 wait_to_put_qpc_sum=24 put_to_return_qpc_sum=36")
    tail = " resumed=5 unchanged=4 unobserved=3 return_to_read_qpc_sum=50"

    def analyze(*rows):
        log = analyzer.read_log(rows)
        return analyzer.analyze([], log, dict(valid=1))["wave2_summary"]

    good = analyze(fifo, phase + tail, upper, window, mismatch,
                   "[w4-vertices] frame=120 path=direct groups=3 ticks=138 vb=160 ib=24",
                   "[w4-validation] frame=120 spans=2 pages=3 bytes=4098")
    assert good["sampled_vertex_paths"]["direct"]["groups"] == 3
    assert good["requested_vc_spans"]["pages"] == 3
    prep = good["fifo_preparation"]
    assert (prep["full"], prep["rebind"], prep["checked"], prep["bad"]) == (7, 8, 4, 1)
    assert prep["scope"] == "recorded" and good["bad"] == 1 and good["checks"] == 4
    batch = good["upper_batch"]
    assert analyze("[w4-upper-limit] skipped=63")["upper_batch"]["skipped_before_freeze"] == 63
    assert batch["shadow"] and batch["complete_per_attempt"] == 4 / 8
    assert batch["complete_per_admitted"] == 4 / 6
    assert batch["delivered"] == 12 and batch["delivered_unit"] == "tiles"
    assert good["producer_batch"]["attempts"] == 0
    assert good["same_frame_jobs"]["totals"]["posted"] == 0
    halt = good["halt_phases"]
    assert (halt["resumed"], halt["unchanged"], halt["unobserved"]) == (5, 4, 3)
    assert (halt["wait_to_put_mean_us"], halt["put_to_return_mean_us"]) == (3, 4)
    assert halt["return_to_read_mean_us"] == 10

    malformed = analyze(window, fifo.replace("checked=4", "checked=0"), mismatch,
                        upper.replace("delivered=12", "delivered=17"),
                        phase + tail.replace("resumed=5", "resumed=4"))
    assert malformed["fifo_preparation"]["invalid_rows"] == 1 and malformed["bad"] == 1
    assert malformed["upper_batch"]["complete_per_attempt"] is None
    assert malformed["upper_batch"]["complete_per_admitted"] is None
    assert malformed["halt_phases"]["return_to_read_mean_us"] is None
    mixed = analyze(phase + tail, phase.replace("1000000", "2000000") + tail)["halt_phases"]
    assert mixed["qpc_hz"] is None and mixed["wait_to_put_mean_us"] is None
    invalid_clock = analyze(phase.replace("1000000", "0") + tail)["halt_phases"]
    assert invalid_clock["invalid_rows"] == 1 and invalid_clock["return_to_read_mean_us"] is None

    old = analyze(window, phase, "[w3-batch] attempts=4 admitted=2 complete=1 delivered=2")
    assert old["producer_batch"]["complete_per_attempt"] == 1 / 4
    assert old["upper_batch"]["complete_per_attempt"] is None
    assert old["fifo_preparation"]["scope"] == "unavailable"
    assert old["halt_phases"]["wait_to_put_mean_us"] == 3
    assert old["halt_phases"]["return_to_read_mean_us"] is None
    assert analyze(mismatch)["bad"] == 1
    print("ANALYSIS188 EARLY=PASS DENOMINATORS=PASS CLOCKS=PASS LEGACY=PASS")


if __name__ == "__main__":
    main()
