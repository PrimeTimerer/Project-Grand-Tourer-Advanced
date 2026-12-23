"""Compile and run the real Showroom LOD clamp in an isolated x64 VS shell."""
import argparse
import os
import shutil
import subprocess
from pathlib import Path


FIXTURE = r'''
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

struct Gt6SmoothLodEnv {
    bool has_override;
    float custom_max_y;
    int mode;
};
static Gt6SmoothLodEnv environment{};
static int menu_mode;
static volatile LONG g_gt6_scene_interval_game;
static uint32_t divisor_bits;
static unsigned reads, writes, observations, menu_reads;
static int observed_full, observed_race;
static bool readable;
static constexpr uint32_t divisor_ea = 4;

static const Gt6SmoothLodEnv& gt6_smooth_lod_env() { return environment; }
static int gt6_smooth_lod_get_mode() { ++menu_reads; return menu_mode; }
static bool peek_ok(uint32_t ea, unsigned size) {
    return readable && ea == divisor_ea && size == sizeof(divisor_bits);
}
static uint32_t vm_read32(uint32_t ea) {
    if (!peek_ok(ea, 4)) std::abort();
    ++reads;
    return divisor_bits;
}
static void vm_write32(uint32_t ea, uint32_t raw) {
    if (!peek_ok(ea, 4)) std::abort();
    ++writes;
    divisor_bits = raw;
}
static void gt6_lod_0190_observe_scene_divisor(int full, int race) {
    ++observations;
    observed_full = full;
    observed_race = race;
}
static uint32_t bits(float value) {
    uint32_t result;
    std::memcpy(&result, &value, sizeof(result));
    return result;
}

#include "scene_0198.inc"

static bool check_case(int kind, int interval, int mode, bool use_env, bool valid,
                       float input, float expected, bool expect_read, bool expect_full,
                       float custom = 0.0f) {
    environment = {use_env, custom, use_env ? mode : (mode + 1) % 4};
    menu_mode = use_env ? (mode + 1) % 4 : mode;
    g_gt6_scene_interval_game = interval;
    readable = valid;
    divisor_bits = bits(input);
    reads = writes = observations = menu_reads = 0;
    observed_full = observed_race = -1;
    gt6_smooth_lod_clamp(divisor_ea, kind);
    const bool ok = divisor_bits == bits(expected) &&
        reads == static_cast<unsigned>(expect_read) &&
        writes == static_cast<unsigned>(bits(input) != bits(expected)) &&
        menu_reads == static_cast<unsigned>(!use_env) &&
        observations == static_cast<unsigned>(kind == 1) &&
        (kind != 1 || (observed_full == expect_full && observed_race == (interval == 1)));
    if (!ok) {
        std::fprintf(stderr, "kind=%d interval=%d mode=%d env=%d valid=%d got=%08X want=%08X\n",
                     kind, interval, mode, static_cast<int>(use_env), static_cast<int>(valid),
                     static_cast<unsigned>(divisor_bits), static_cast<unsigned>(bits(expected)));
    }
    return ok;
}

int main() {
    unsigned cases = 0;
    for (int kind = 0; kind < 2; ++kind) {
        for (int interval = 1; interval <= 2; ++interval) {
            for (int mode = 0; mode < 4; ++mode) {
                for (int source = 0; source < 2; ++source) {
                    constexpr float input = 2.47f;
                    const bool full = mode == 2 || (mode == 1 && interval == 2);
                    const float expected = full ? 1.0f : mode == 3 ? (kind == 0 ? 25.0f : 10.0f) : input;
                    if (!check_case(kind, interval, mode, source != 0, true,
                                    input, expected, full || mode == 3, full))
                        return 1;
                    ++cases;
                }
            }
        }
    }
    if (!check_case(1, 2, 1, false, false, 2.47f, 2.47f, false, false) ||
        !check_case(1, 2, 1, true, true, 1.0f, 1.0f, true, true) ||
        !check_case(1, 1, 0, true, true, 2.47f, 1.5f, true, false, 1.5f) ||
        !check_case(0, 2, 2, false, true, std::numeric_limits<float>::infinity(),
                    1.0f, true, false))
        return 1;
    std::printf("SHOWROOM_0198 MATRIX=%u CONTROLS=4 BIT_DIFFS=0\n", cases);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fresh_output", type=Path)
    args = parser.parse_args()
    compiler = shutil.which("clang-cl")
    if compiler is None:
        parser.error("clang-cl is required in an x64 Visual Studio environment")
    root = Path(__file__).resolve().parents[2]
    header = root / "src" / "gt6_frame_timing.h"
    if not header.is_file():
        header = root / "gt6_frame_timing.h"
    timing = header.read_text(encoding="utf-8")
    start = timing.index('extern "C" void gt6_smooth_lod_clamp(uint32_t ea, int kind)\n{')
    end = timing.index('\nextern "C" void gt6_render_wait_target', start)
    out = args.fresh_output.resolve()
    out.mkdir()
    (out / "scene_0198.inc").write_text(timing[start:end], encoding="utf-8", newline="\n")
    (out / "showroom_0198.cpp").write_text(FIXTURE, encoding="ascii", newline="\n")
    env = {**os.environ, "TEMP": str(out), "TMP": str(out)}
    subprocess.run([compiler, "/nologo", "/std:c++17", "/O2", "/W4", "/WX", "/EHsc",
                    "showroom_0198.cpp", "/Fe:showroom_0198.exe", "/link", "/WX",
                    "/INCREMENTAL:NO"], cwd=out, env=env, check=True, timeout=90)
    subprocess.run([str(out / "showroom_0198.exe")], cwd=out, env=env, check=True, timeout=15)


if __name__ == "__main__":
    main()
