#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
temp=$(mktemp -d)
git clone -q https://github.com/microsoft/DirectX-Headers.git "$temp/dxheaders"
git -C "$temp/dxheaders" checkout -q 61c7718954ec73dbdd43c723240fe1a0452a3724
cd ps3recomp
mkdir -p "$temp/fixture"
python3 libs/video/tests/generate_live_descriptor_fixture.py "$temp/fixture"
python3 libs/video/tests/generate_live_lookup_fixture.py "$temp/fixture"
python3 libs/video/tests/generate_render_state_fixture.py "$temp/fixture"
python3 libs/video/tests/generate_draw_descriptor_history_fixture.py "$temp/fixture"
flags=(-std=gnu17 -O2 "-I$temp/dxheaders/include/wsl/stubs" "-I$temp/dxheaders/include/directx" -Iinclude "-I$temp/fixture")
for test in test_live_descriptor_cpu test_live_texture_lru_cpu test_live_lookup_cpu test_draw_descriptor_history test_present_aa_plan; do
    gcc "${flags[@]}" "libs/video/tests/$test.c" -lm -o "$temp/$test"
    "$temp/$test"
done
gcc "${flags[@]}" libs/video/tests/test_live_mrt_state_cpu.c libs/video/rsx_dispatch.c -lm -o "$temp/mrt"
"$temp/mrt"
gcc "${flags[@]}" libs/video/tests/test_live_texture_units_cpu.c libs/video/rsx_dispatch.c libs/video/rsx_vp_decompiler.c -lm -o "$temp/units"
"$temp/units"
LD_BIND_ALL_UNITS=1 "$temp/units"
LD_FEEDBACK_MEMO=0 "$temp/test_live_lookup_cpu"
LD_DEPTH_VIEW_MEMO=0 "$temp/test_live_descriptor_cpu"
LD_SRV_COMPUTE_PACK=0 "$temp/test_live_descriptor_cpu"
LD_SRV_TABLE_MEMO=0 "$temp/test_live_descriptor_cpu"
LD_ZDEPTH_DIRECT_WINDOW=0 "$temp/test_live_lookup_cpu"
gcc "${flags[@]}" libs/video/tests/test_live_texture_typed_cpu.c libs/video/rsx_texture_layout.c -lm -o "$temp/typed"
"$temp/typed"
gcc "${flags[@]}" libs/video/tests/test_live_unnorm_cpu.c libs/video/rsx_fp_decompiler.c -lm -o "$temp/unnorm"
"$temp/unnorm"
gcc "${flags[@]}" libs/video/tests/test_live_texture_metadata_cpu.c libs/video/rsx_texture_layout.c libs/video/rsx_fp_decompiler.c -lm -o "$temp/metadata"
"$temp/metadata"
gcc "${flags[@]}" -Ilibs/video libs/video/tests/test_vertex_fetch_plan.c libs/video/rsx_vertex_compact.c libs/video/rsx_dispatch.c -o "$temp/vertex-fetch"
"$temp/vertex-fetch"
