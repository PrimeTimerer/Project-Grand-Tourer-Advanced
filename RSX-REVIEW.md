# RSX quality and performance R1–R11 (source-review candidate)

This branch isolates the renderer portion of the previously combined R11 candidate. It contains the 45 original renderer-only patch files from the combined candidate `8406f7ba22ab8c7dc3fc933e7a593e0638d69f6d`, grouped by the original R1–R11 stages. The wheel patch 0109 and all associated host, CMake and USB changes are deliberately omitted. The gap in numbering is intentional. No generated game code or binaries are included.

## Base and integration

- Tested source base: port `ff3d77241c2db32643caac01a862ad465724fe5c`; ps3recomp `4e8f3ca87a3e1d87bb83b8b7e9348fe2685cd514`.
- Original renderer patches 0091–0108 and 0110–0136; the 89 earlier port patches are unchanged.
- This is a **draft for source review**, not a merge-ready update to the current port. Current upstream `2d8668ff` has its own patches 0091–0101. Please reconcile numbering and any overlapping renderer changes in the private development tree; do not blindly apply both series.
- Separate wheel contribution: #52. Neither this proposal nor its tests depend on it.

## Changes by group

| Stage | Quality and correctness | Performance / scheduling |
| --- | --- | --- |
| R1–R4 (0091–0108) | Depth-only color writes, explicit zero-depth clear, physical MRT routing/channel masks/blending, clear coverage, depth/alias selection, texture LOD bias and guest-requested AF (cap 4) | Address lookup/cache, immutable SRV tables, lazy LRU, exact-size GPU AA directly to scanout, deferred diagnostic hash |
| R5–R6 (0110–0117) | Convolution approximation, secondary target feedback, vertex texture alias selection | Batched resource transitions, sampled units only, depth-state decode, feedback snapshot reuse, cache retry/recycling |
| R7–R8 (0118–0128) | Independent constant alpha blend factors, masked color/stencil clears, D24 precision, clear coherency, stencil view packing, biased/explicit LOD coordinates and depth windows | Sampler last-hit memo, descriptor reuse/packing, avoid full depth copies, metadata reuse |
| R9–R10 (0129–0133) | Bind raw depth scale after choosing the actual snapshot; upscale shadow UV fidelity | Cache immutable D3D12 address bases, texture register decode reuse, skip inactive PSO hash rows |
| R11 (0134–0136) | Preserve vertex attributes and topology via existing validated fetch/decode paths | Linear contiguous DRAW_ARRAYS fetch; conditional GPU array pulling; descriptor ring reservations only for actual misses |

## Offline validation versus unknowns

The original combined R11 candidate passed the CPU regression suite, sanitizer checks for vertex fetch and descriptor tests (LSan disabled), and syntax checks for the D3D12 fixtures. Its CPU microbenchmark measured roughly 2.9–3.2x the throughput of the specific contiguous vertex conversion operation in comparison with the former remap path. This is **not** a game FPS or GPU performance claim. The descriptor tests verified ordered lookup/store behavior including near-full rings; the direct-AA planner models the two avoided copy operations for eligible frames. Actual savings depend on scene, cache hit rate, presentation mode, GPU and driver.

For this separated version, all 134 patch files apply to the pinned runtime without wheel changes, and the renderer CPU/mock regression suite was rerun on December 5 and passed (including 911,323 memo-aware ring checks, the 20,000 DRAW_ARRAYS plans and 64-vertex raw-pull fixture). The CI script is included; run from a fresh recursive checkout:

```sh
python3 tools/apply_rsx_patches.py
python3 ps3recomp/tools/test_rsx_immediate_vertices.py
python3 ps3recomp/tools/test_live_draw_sampler_key.py
bash tools/test_rsx_cpu.sh
```

No complete Windows/D3D12 build, GPU fixture execution, visual parity, in-race testing or real frametime measurement has been performed for this renderer-only branch. The attempt to build the separate native-wheel EXE encountered upstream missing audio helper sources and an unstable baseline; it does not validate these renderer changes. The proposed changes remain candidates for your own tests, review and selection (including rejecting or modifying anything that does not suit the port).

## Suggested qualification

Build using your known-good game-derived code and normal toolchain. Compare baseline and candidate using the same car, track, start grid, camera, settings, resolution, drivers and warmed caches. Check MRT color, clears, depth/stencil, mirrors, shadow edges, road texture detail, AA and vertex geometry. Run the existing D3D12 fixtures `test_live_draw_mrt_color_state`, `test_live_draw_replay_clear`, `test_live_draw_depth_textures`, `test_live_draw_depth_export`, `test_live_draw_array_pull`; inspect the D3D12 debug layer. Measure CPU/GPU timings, median/p95/p99 frame times and actual FPS, not just individual microbenchmarks.

For isolation turn off one change at a time: `LD_ANISO_MAX=1`, `LD_GPU_AA_DIRECT=0`, `LD_ALPHA_BLEND_FACTOR=0`, `LD_MASKED_CLEAR=0`, `LD_SMP_LAST=0`, `LD_DEPTH_UNNORM_DYNAMIC=0`, `LD_ZDEPTH_DIRECT_WINDOW=0`, `LD_DEPTH_VIEW_MEMO=0`, `LD_SRV_COMPUTE_PACK=0`, `LD_STENCIL_VIEW=0`, `LD_ARRAY_RUN=0`, `LD_GPU_ARRAY_PULL=0`. Logs `[gpu-aa] direct`, `[vertex-pull]`, `[srv-reserve]` help identify eligible paths. They are not direct GPU-time measurements.
