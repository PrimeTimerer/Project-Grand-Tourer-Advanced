"""Standalone 0189 correctness and explicit timing modes."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_0188 import E, H, ROOT, T, prepare_live, replace_once


ACTIONS = {
    "pages189": "page189()",
    "slab189": "slab189()",
    "page_screen189": "page_screen189()",
    "slab_screen189": "slab_screen189()",
    "mix189": "mix189()",
    "warp189": "page189();slab189();warp188()",
    "data189": "warp_data189()",
}


def prepare189(fix, out):
    prepare_live(fix, out)
    source = (out / "live188.c").read_text(encoding="utf8")
    marker = '#include "test_12k_0188.h"'
    includes = "".join(f'\n#include "test_{name}_0189.h"' for name in ("page", "slab", "mix", "warp"))
    source = replace_once(source, marker, marker + includes)
    marker = "    if(test183(argc,argv))return 0;"
    dispatch = "".join(f'    if(!strcmp(argv[1],"{name}")) {{{call};return 0;}}\n'
                       for name, call in ACTIONS.items())
    source = replace_once(source, marker, dispatch + marker)
    live = out / "live189.c"
    live.write_text(source, encoding="utf8", newline="\n")
    return live


def prepare_writers189(fix, out):
    # In the 0185 fixture both producers write the first 16 bytes of a tile.
    # Include that page in a true cross-boundary span and exclude it in a
    # neighbouring span with the same (newer) tile maximum.
    src = (fix / "writers85.c").read_text(encoding="utf8")
    src = replace_once(src, "            missed+=ld_ww_clean_since(ranges[i].p,16,stamp)!=0;",
                       """            const u8* at = ranges[i].p;
            missed += ld_ww_clean_since(at - 4u*4096u + 19u, 8u*4096u - 35u, stamp) != 0;
            missed += !ld_ww_clean_since(at + 4096u + 17u, 6u*4096u - 37u, stamp);
            missed += !ld_ww_clean_since(at - 4u*4096u + 19u, 8u*4096u - 35u, g_ww_gen);""")
    dest = out / "writers189.c"
    dest.write_text(src, encoding="utf8", newline="\n")
    return dest


def prepare_job189(out):
    # Retain 0188's workload/owner, change only the registration sites. The
    # synthetic independent work is identical and follows the actual seal.
    source = (H / "bench_upper_0188.c").read_text(encoding="utf8")
    source = replace_once(source, '        ctx->pc = 0x9A38u;',
                          '        ctx->pc = 0x4030u;\n'
                          '        ctx->gpr[4] = spu_pref_u32(0);\n'
                          '        if (arm) gt6_job189_enter(ctx);\n'
                          '        ctx->pc = 0x99D0u;')
    source = replace_once(source, '        sm_write_be32(ls + UPPER188_IN',
                          '        if (arm) gt6_job189_select(ctx);\n'
                          '        sm_write_be32(ls + UPPER188_IN')
    source = replace_once(source, '        if (arm) gt6_native_smoothmesh_upper_0188(ctx);',
                          '        ctx->pc = 0x9A38u;\n'
                          '        if (arm) gt6_native_smoothmesh_upper_0188(ctx);')
    source = replace_once(source, '        if (!gt6_native_smoothmesh_14480(ctx)) return 0;',
                          '        if (!gt6_native_smoothmesh_14480(ctx)) return 0;\n'
                          '        if (arm) gt6_job189_leave(ctx);')
    source = replace_once(source, 'GT6_UPPER_SPU_0188', 'GT6_JOB_SPU_0189')
    source = replace_once(source, 'gt6_upper188_mode() != 1', 'gt6_job189_mode() != 1')
    source = source.replace('upper188 arm=', 'job189 arm=').replace('upper188 pair=', 'job189 pair=')
    path = out / "job_screen189.c"
    path.write_text(source, encoding="utf8", newline="\n")
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("new_output", type=Path)
    parser.add_argument("fixtures_0185", type=Path)
    parser.add_argument("mode", nargs="?", choices=ACTIONS)
    parser.add_argument("--build-only", action="store_true")
    for track in ("vertex", "page", "slab"):
        parser.add_argument("--skip-" + track, action="store_true")
    args = parser.parse_args()
    if args.build_only and args.mode:
        parser.error("--build-only cannot run a mode")
    out, fix = args.new_output.resolve(), args.fixtures_0185.resolve()
    cc = shutil.which("clang-cl")
    if not cc or not (fix / "draw85.c").is_file():
        parser.error("Need clang-cl and the 0185 fixtures")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("SPU_", "GCM_", "GT6_", "LD_", "RSX_", "LLVM_PROFILE", "VERIFY86", "MIX_"))}
    env.update(TMP=str(out), TEMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")
    env.update(LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1", LD_NO_PSO_LIBRARY="1")
    mix_defs = [f"/DMIX_{track.upper()}189=0" for track in ("vertex", "page", "slab")
                if getattr(args, "skip_" + track)]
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
        crt = "/D_CRT_SECURE_NO_WARNINGS" + ("=" if name in ("live189", "writers189") else "")
        run(*flags, *mode, crt, *defs, "/c", src, "/Fo" + name + ".obj")
        return out / (name + ".obj")

    def link(name, objects, *libs):
        run(cc, "/nologo", *objects, *libs, "/Fe:" + name + ".exe", "/link",
            "/WX", "/opt:ref", "/incremental:no")
        return out / (name + ".exe")

    libs = ["d3d12.lib", "dxgi.lib", "d3dcompiler.lib", "dxguid.lib", "uuid.lib"]
    objects = [obj(name, ROOT / (name + ".cpp"), cpp=True) for name in (
        "gt6_vehicle_hub", "gt6_work_scheduler", "gt6_vspu_executor", "gt6_vehicle_trace",
        "gt6_wave2_0186")]
    pooltest = link("reserve189", [obj("reserve189", H / "test_reserve_0189.cpp", cpp=True),
                                   objects[1], objects[2]])
    jobtests = []
    for rz in ("0", "1"):
        name = "job189_" + rz
        jobtests.append(link(name, [obj(name, H / "test_job_0189.c", *native, "/DSPU_ASSUME_RZ=" + rz)]))
    obj("native189", ROOT / "gt6_native_smoothmesh.c", *native, "/DSPU_ASSUME_RZ=1",
        "/DGT6_WAVE2_LINK=1", "/DGT6_BATCH187_LINK=1", "/DGT6_UPPER188_LINK=1", "/DGT6_JOB189_LINK=1")
    link("job_screen189", [obj("jobbench", prepare_job189(out), *native, "/I" + str(H),
                               "/DSPU_ASSUME_RZ=1", "/DGT6_JOB189_LINK=1"), *objects])
    bench = out / "cpu188.c"
    bench.write_text('#include "bench_spu_0187.c"\nvoid fixture188_clip(int on) { sm_clip188 = on; }\n',
                     encoding="ascii")
    cpu = obj("cpu86", bench, *native, "/I" + str(H), "/DSPU_ASSUME_RZ=1",
              "/DGT6_UPPER188_LINK=1", "/DWAVE2_COUPLED_FIXTURE")
    draw = obj("live189", prepare189(fix, out), "/DWAVE2_COUPLED_FIXTURE", "/DLD_189_FIXTURE",
               *mix_defs)
    compact = obj("rsx_vertex_compact189", E / "libs/video/rsx_vertex_compact.c", "/DLD_189_FIXTURE")
    dispatch = fix / "rsx_dispatch.obj"
    engine = [dispatch, compact, *(fix / ("rsx_" + k + ".obj") for k in
                                  ("vp_decompiler", "fp_decompiler", "texture_layout"))]
    engine += [fix / "fixtures" / x for x in ("idle.obj", "fixtures/put.obj", "fixtures/sample.obj")]
    libs += [x + ".lib" for x in ("user32", "ole32", "synchronization", "advapi32", "gdi32",
                                  "shlwapi", "winmm", "psapi", "ws2_32", "dbghelp")]
    live = link("live189", [draw, cpu, *objects, *engine], *libs)
    writers = link("writers189", [obj("writers189", prepare_writers189(fix, out)), *engine[:5]], *libs)
    vertex = link("vertex189", [obj("test_vertex_0189", T / "test_vertex_0189.c",
                                 "/DLD_189_FIXTURE"), dispatch])
    if args.build_only:
        print(live, vertex, sep="\n")
    elif args.mode:
        run(live, args.mode)
    else:
        run(sys.executable, "-B", H / "test_analysis_0189.py")
        run(pooltest)
        for flag in ("0", "1"):
            run(writers, LD_WW_PARTIAL_0189=flag)
        for job in jobtests:
            run(job)
        run(vertex)
        run(live, "pages189", LD_WW_SUB_SUMMARY="0")
        run(live, "warp189")
        run(live, "data189")
        run(live, "data189", LD_VERTEX_CONVERT_0189="0", LD_WW_PARTIAL_0189="0", LD_SLAB_FAST_0189="0")
        print("CORRECTNESS_0189=PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
