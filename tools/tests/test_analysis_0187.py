"""Offline negative control and regression cases. Optional argv is the analyzer path."""
from pathlib import Path
import importlib.util
import sys


def load(path):
    spec = importlib.util.spec_from_file_location("az", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main():
    source = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "analyze_wave2_0186.py"
    az = load(source)
    window = "[w2-window] qpc_s=1.0 flips=22 busy_us=609000 halt_us=365000"
    stage = "[w2-rsx] frames=22 sampled=1 vplan_ms=8.30 tex_ms=5.71 pso_ms=3.11 vcopy_ms=0.68"
    job = "[w2-job] tag=20002 attempted=1162 posted=1162 ready=18 checked=47450 bad=0"
    legacy = "[w2-put] kind=2 resident=HI satisfies=341 unchanged_or_unmet=0 partial=0 last_spu=8195 last_lsa=15B0C"

    def analyze(rows):
        return az.analyze([], az.read_log(rows), dict(valid=1))["wave2_summary"]

    before = analyze([window, legacy, stage, job])
    assert "last_lsa" not in before["put_observations_by_kind_and_resident"]["2/HI"], "legacy aggregate masquerades as a PC attribution"
    assert before["put_attribution"]["by_key"] == []
    assert before["put_attribution"]["scope"] == "unavailable"
    assert before["rsx_totals"]["windows_below_four_samples"] == 1
    assert before["rsx_totals"]["sample_mean_ms"]["vplan_ms"] == 8.30
    assert before["cache_by_stage"]["tex"]["hit_rate"] is None
    hit = "[w3-cache] frame=120 stage=tex lookup=10 hit=6 miss=4 checked=6 bad=0"
    exact = [f"[w3-put] kind=2 spu=8195 image={image} overlay=265 ctx_pc={pc} predicate={pred} count={n}"
             for image, pc, pred, n in ((249, "15B0C", 2, 3), (236, "15B0C", 2, 7),
                                        (249, "04AFC", 2, 331), (249, "15B0C", 1, 4))]
    totals = "[w3-put-total] recorded=345 dropped=0 overflow=0 initializing=0"
    aggregate = "[w2-put] kind=2 resident=HI satisfies=341 unchanged_or_unmet=4 partial=0"
    good = analyze([hit, window, aggregate, stage, job, *exact, totals, hit])
    assert good["put_attribution"]["scope"] == "recorded_contexts"
    assert len(good["put_attribution"]["by_key"]) == 4
    assert sorted(x["count"] for x in good["put_attribution"]["by_key"]) == [3, 4, 7, 331]
    assert good["cache_by_stage"]["tex"]["lookup"] == 20
    assert good["cache_by_stage"]["tex"]["hit_rate"] == 0.6
    skip = analyze([window, hit + " bypass=20"])["cache_by_stage"]["tex"]
    assert skip["hit_rate"] == 0.6 and skip["hit_per_call"] == 0.2 and skip["calls"] == 30
    assert good["same_frame_jobs"]["by_tag"]["20002"]["on_time_per_posted"] == 18/1162
    assert good["same_frame_jobs"]["by_tag"]["20002"]["checked"] == 47450
    partial = analyze([window, *exact, totals.replace("dropped=0 overflow=0", "dropped=1 overflow=1")])
    assert partial["put_attribution"]["scope"] == "partial"
    invalid = analyze([window, aggregate, *exact[:-1], totals, hit.replace("hit=6", "hit=9")])
    assert invalid["put_attribution"]["scope"] == "partial"
    assert invalid["cache_by_stage"]["tex"]["hit_rate"] is None
    bad = analyze([window, "[w3-batch] pc=14480 attempts=4 admitted=3 complete=1 late=1 bad=1",
                   hit.replace("bad=0", "bad=1")])
    assert bad["bad"] == 2
    weighted = analyze([window, stage, window, "[w2-rsx] frames=30 sampled=6 vplan_ms=1"])
    assert abs(weighted["rsx_totals"]["sample_mean_ms"]["vplan_ms"] - 14.3/7) < 1e-8
    print("0187 ANALYSIS legacy_guard=PASS mixed_pc=PASS denominator=PASS low_sample=PASS overflow=PASS mismatch=PASS")


if __name__ == "__main__":
    main()
