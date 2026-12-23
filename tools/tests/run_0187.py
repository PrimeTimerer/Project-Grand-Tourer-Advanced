"""Standalone 0187 non-timing gates, VS x64 + clang-cl. Supply a fresh
directory and the standalone run_0185.py output. Only the named fixtures are
built. With no extra invocation no timing workload runs.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
E = ROOT / "ps3recomp"
T = E / "tests"
H = ROOT / "tools/tests"


def replace_once(source, marker, replacement):
    if source.count(marker) != 1:
        raise ValueError("Check the standalone fixture version: " + marker)
    return source.replace(marker, replacement)


def prepare_live(fix, out):
    source = (fix / "draw85.c").read_text(encoding="utf8")
    warp = (T / "test_pso_warp_0185.h").read_text(encoding="utf8")
    mark = "        const u32 memo = ld_draw_hash(&warm);"
    warp = replace_once(warp, mark, "        prime187(&warm);\n" + mark)
    source = replace_once(source, '#include "test_pso_warp_0185.h"',
                          "static void prime187(const ld_draw_key*);\n" + warp +
                          '\n#include "test_dirty_0187.h"\n#include "test_rsx_0187_screen.h"')
    mark = "    if(test183(argc,argv))return 0;"
    source = replace_once(source, mark,
                          '    if(!strcmp(argv[1],"dirty187")) {dirty187();return 0;}\n'
                          '    if(!strcmp(argv[1],"screen187")) {screen187();return 0;}\n'
                          '    if(!strcmp(argv[1],"warp187")) {warp187();return 0;}\n'
                          '    if(!strcmp(argv[1],"bench187")) {bench187();return 0;}\n' + mark)
    (out / "live187.c").write_text(source, encoding="utf8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("new_output", type=Path)
    parser.add_argument("fixtures_0185", type=Path)
    args = parser.parse_args()
    out, fix = args.new_output.resolve(), args.fixtures_0185.resolve()
    cc = shutil.which("clang-cl")
    if not cc or not (fix / "draw85.c").is_file():
        parser.error("Need clang-cl and the 0185 fixtures")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("SPU_", "GCM_", "GT6_", "LD_", "RSX_", "LLVM_PROFILE", "VERIFY86"))}
    env.update(TMP=str(out), TEMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")
    inc = [ROOT, E / "libs/video", E / "runtime/spu", T, out, fix / "fixtures/fixtures"]
    inc += [E / s for s in ("include", "runtime", "libs/input", ".", "runtime/ppu",
                            "libs/video/rsx", "libs/sys", "libs", "runtime/platform",
                            "libs/system", "runtime/syscalls", "libs/sync", "runtime/spu/tests",
                            "libs/misc", "runtime/memory")]
    flags = [cc, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
             "/clang:-ffp-contract=off", *("/I" + str(p) for p in inc)]
    native = ["/DNDEBUG", "/DSPU_DIRECT_TAILCALLS", "-fno-strict-aliasing", "/clang:-fwrapv",
              "-msse4.1", "-mavx2", "-mfma"]

    def run(*args, **extra):
        subprocess.run(args, cwd=out, env={**env, **extra}, check=True, timeout=120)

    def obj(name, src, *defs, cpp=False):
        mode = ["/TP", "/std:c++17", "/EHsc"] if cpp else ["/TC", "/std:c11"]
        crt = "/D_CRT_SECURE_NO_WARNINGS" + ("=" if name == "live187" else "")
        run(*flags, *mode, crt, *defs, "/c", src, "/Fo" + name + ".obj")
        return out / (name + ".obj")

    def link(name, objects, *libs):
        run(cc, "/nologo", *objects, *libs, "/Fe:" + name + ".exe", "/link",
            "/WX", "/opt:ref", "/incremental:no")
        return out / (name + ".exe")

    python = [sys.executable, "-B"]
    run(*python, ROOT / "tools/analyze_wave2_0186.py", "--selftest")
    run(*python, H / "test_analysis_0187.py")
    run(link("hist", [obj("hist", H / "test_put_0187.cpp", cpp=True)]))
    for rz in ("0", "1"):
        name = "producer" + rz
        run(link(name, [obj(name, H / "test_spu_producer_0187.c", *native, "/DSPU_ASSUME_RZ=" + rz)]))
    obj("native", ROOT / "gt6_native_smoothmesh.c", *native, "/DSPU_ASSUME_RZ=1",
        "/DGT6_WAVE2_LINK=1", "/DGT6_BATCH187_LINK=1")
    libs = ["d3d12.lib", "dxgi.lib", "d3dcompiler.lib", "dxguid.lib", "uuid.lib"]
    objects = [obj(name, ROOT / (name + ".cpp"), cpp=True) for name in (
        "gt6_vehicle_hub", "gt6_work_scheduler", "gt6_vspu_executor", "gt6_vehicle_trace",
        "gt6_wave2_0186")]
    bridge = link("bridge", [obj("bridge", H / "test_batch_bridge_0187.cpp", cpp=True), *objects])
    run(bridge, "off")
    run(bridge)
    prepare_live(fix, out)
    bench = H / "bench_spu_0187.c"
    link("mesh_screen", [obj("meshbench", bench, *native, "/DSPU_ASSUME_RZ=1"), *objects])
    cpu = obj("cpu86", bench, *native, "/DSPU_ASSUME_RZ=1", "/DWAVE2_COUPLED_FIXTURE")
    draw = obj("live187", out / "live187.c", "/DWAVE2_COUPLED_FIXTURE")
    engine = [fix / ("rsx_" + k + ".obj") for k in ("dispatch", "vertex_compact", "vp_decompiler",
                                                    "fp_decompiler", "texture_layout")]
    engine += [fix / "fixtures" / x for x in ("idle.obj", "fixtures/put.obj", "fixtures/sample.obj")]
    libs += [x + ".lib" for x in ("user32", "ole32", "synchronization", "advapi32", "gdi32",
                                  "shlwapi", "winmm", "psapi", "ws2_32", "dbghelp")]
    exe = link("screen187", [draw, cpu, *objects, *engine], *libs)
    run(exe, "dirty187")
    for opts in ({"LD_STATE_CACHE_0187": "0", "LD_STATE_VERIFY_0187": "1"},
                 {"LD_STATE_CACHE_0187": "1"},
                 {"LD_STATE_VERIFY_0187": "1"},
                 {"LD_STATE_CACHE_0187": "1", "LD_TEX_CACHE_0187": "0"},
                 {}):
        run(exe, "warp187", LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1",
            LD_NO_PSO_LIBRARY="1", **opts)
    print("CORRECTNESS_0187=PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
