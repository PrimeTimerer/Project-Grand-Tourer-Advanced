"""Standalone Wave 2 gates. Run in a VS x64 environment with clang-cl.
Pass the output of ps3recomp/tests/run_0185.py and the frozen 0185 cull C file.
Creates a new output directory. No timing runs, game target, or cleanup here.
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
    warp = replace_once(warp, mark, "        prime86(&warm);\n" + mark)
    source = replace_once(source, '#include "test_pso_warp_0185.h"',
                          "static void prime86(const ld_draw_key*);\n" + warp +
                          '\n#include "test_live_wave2_0186.h"')
    mark = "    if(test183(argc,argv))return 0;"
    source = replace_once(source, mark,
                          '    if(!strcmp(argv[1],"warp86")) {warp86();return 0;}\n'
                          '    if(!strcmp(argv[1],"coupled86")) {coupled86();return 0;}\n' + mark)
    (out / "live86.c").write_text(source, encoding="utf8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("new_output", type=Path)
    parser.add_argument("fixtures_0185", type=Path)
    parser.add_argument("cull_0185", type=Path)
    args = parser.parse_args()
    out, fix, old = args.new_output.resolve(), args.fixtures_0185.resolve(), args.cull_0185.resolve()
    cc = shutil.which("clang-cl")
    if not cc or not old.is_file() or not (fix / "draw85.c").is_file():
        parser.error("Need clang-cl, a frozen cull source and 0185 fixtures")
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
        crt = "/D_CRT_SECURE_NO_WARNINGS" + ("=" if name == "live86" else "")
        run(*flags, *mode, crt, *defs, "/c", src, "/Fo" + name + ".obj")
        return out / (name + ".obj")

    def link(name, objects, *libs):
        run(cc, "/nologo", *objects, *libs, "/Fe:" + name + ".exe", "/link",
            "/WX", "/opt:ref", "/incremental:no")
        return out / (name + ".exe")

    python = [sys.executable, "-B"]
    run(*python, ROOT / "tools/analyze_wave2_0186.py", "--selftest")
    run(*python, H / "prepare_cull_wave2_0186.py", out)
    cold = obj("cold", old, *native, "/Dgt6_native_cull_13d20=gt6_native_cull_0185")
    abi = obj("abi", H / "pdi_leaf_callbacks.c", *native)
    for suffix, extra in (("plain", []), ("counts", ["/DGT6_CULL_TEST_COUNTS"])):
        objects = [obj("c" + suffix, ROOT / "gt6_native_cull.c", *native, *extra),
                   obj("t" + suffix, H / "test_cull_wave2_0186.c", *native, *extra), cold, abi]
        exe = link("cull_" + suffix, objects)
        for opts in ({}, {"GT6_CULL_FAST_0186": "0"}, {"GT6_CULL_FAST_0185": "0"}):
            run(exe, "mod9039.bin", *(["--counts"] if extra else []), **opts)
    for rz in ("0", "1"):
        name = "mesh" + rz
        run(link(name, [obj(name, H / "test_mesh_wave2_0186.c", *native, "/DSPU_ASSUME_RZ=" + rz)]))
    obj("mesh_link", ROOT / "gt6_native_smoothmesh.c", *native, "/DSPU_ASSUME_RZ=1", "/DGT6_WAVE2_LINK=1")
    run(link("put86", [obj("put86", T / "test_wave2_put_0186.c")]))
    run(link("pure86", [obj("pure86", T / "test_rsx_wave2_0186.c"),
                         fix / "rsx_dispatch.obj", fix / "rsx_vertex_compact.obj"]))
    libs = ["d3d12.lib", "dxgi.lib", "d3dcompiler.lib", "dxguid.lib", "uuid.lib"]
    run(link("g1", [obj("g1", T / "test_rsx_0186_prepare.c")], *libs))
    objects = [obj(name, ROOT / (name + ".cpp"), cpp=True) for name in (
        "gt6_vehicle_hub", "gt6_work_scheduler", "gt6_vspu_executor", "gt6_vehicle_trace",
        "gt6_wave2_0186")]
    dag = H / "test_vspu_scheduler_0186.cpp"
    run(link("dag", [obj("oracle", dag), obj("dag", dag, cpp=True), *objects[:-1]]), "trace.csv")
    run(*python, ROOT / "tools/analyze_vehicle_work_0186.py", "trace.csv")
    check = link("integration", [obj("bridge", H / "test_wave2_integration_0186.cpp", cpp=True), *objects])
    run(check, "off")
    for pool, shadow in (("1", "1"), ("2", "1"), ("4", "1"), ("2", "0")):
        run(check, GT6_VH_TRACE="1", GT6_VH_HUB="1", GT6_VH_VSPU="1", GT6_VH_WORKERS=pool,
            GT6_VH_REUSE="1", GT6_VH_SCHED="2", LD_VH_RSX_PREP="1", GT6_VH_VERIFY=shadow,
            LD_VH_VERIFY=shadow)
    prepare_live(fix, out)
    bench = H / "bench_mesh_wave2_0186.c"
    link("mesh_screen", [obj("meshbench", bench, *native, "/DSPU_ASSUME_RZ=1"), *objects])
    cpu = obj("cpu86", bench, *native, "/DSPU_ASSUME_RZ=1", "/DWAVE2_COUPLED_FIXTURE")
    draw = obj("live86", out / "live86.c", "/DWAVE2_COUPLED_FIXTURE")
    engine = [fix / ("rsx_" + k + ".obj") for k in ("dispatch", "vertex_compact", "vp_decompiler",
                                                    "fp_decompiler", "texture_layout")]
    engine += [fix / "fixtures" / x for x in ("idle.obj", "fixtures/put.obj", "fixtures/sample.obj")]
    libs += [x + ".lib" for x in ("user32", "ole32", "synchronization", "advapi32", "gdi32",
                                  "shlwapi", "winmm", "psapi", "ws2_32", "dbghelp")]
    exe = link("screen86", [draw, cpu, *objects, *engine], *libs)
    for opts in ({}, {"VERIFY86": "1"}):
        run(exe, "warp86", LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1",
            LD_NO_PSO_LIBRARY="1", **opts)
    print("WAVE2_CORRECTNESS=PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
