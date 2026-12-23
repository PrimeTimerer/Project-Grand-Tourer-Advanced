"""Offline reservation denominator checks. No hardware or game dependency."""
from pathlib import Path
import sys

from test_analysis_0187 import load


def main():
    tool = Path(__file__).parents[1] / "analyze_wave2_0186.py"
    analyzer = load(Path(sys.argv[1]) if len(sys.argv) > 1 else tool)
    jobs = ("[w5-job] enter=8 selected_book=2 booked=8 refused=2 cancelled=3 "
            "armed=5 arm_failed=1 pre_us=75 expired_at_select=1")
    outcomes = ("[w5-result] pc=14480 mode=2 attempts=6 admitted=5 tiles=15 refused=1 "
                "cancelled=0 complete=3 stale=1 late=1 bad=0 lead_us=79 delivered=11")
    window = "[w2-window] qpc_s=1.0 flips=30 busy_us=420000 halt_us=320000"

    def analyze(*records):
        return analyzer.analyze([], analyzer.read_log(records), dict(valid=1))["wave2_summary"]

    summary = analyze(jobs, window, outcomes, "[w5-limit] skipped=63")
    data = summary["job_reservation"]
    assert data["coverage"] == "recorded" and data["results"]["shadow"]
    assert data["results"]["complete_per_attempt"] == 3 / 6
    assert data["results"]["complete_per_admitted"] == 3 / 5
    assert data["complete_per_booking"] == 3 / 8 and data["activated_per_booking"] == 5 / 8
    assert data["booking_to_activation_mean_us"] == 15 and data["skipped"] == 63
    assert not summary["upper_batch"]["attempts"] and not summary["upper_batch"]["skipped_before_freeze"]
    assert analyze(window)["job_reservation"]["coverage"] == "unavailable"
    for broken in (jobs.replace("armed=5", "armed=6"), jobs.replace("booked=8", "booked=-1"),
                   jobs.replace("enter=8", "enter=9"), ""):
        partial = analyze(window, broken, outcomes)["job_reservation"]
        assert partial["coverage"] == "partial" and partial["complete_per_booking"] is None
    assert analyze(jobs, window, outcomes.replace("bad=0", "bad=1"))["bad"] == 1
    print("ANALYSIS189 BOOKED=PASS ARMED=PASS STALE=PASS MISSING=PASS LEGACY=PASS")


if __name__ == "__main__":
    main()
