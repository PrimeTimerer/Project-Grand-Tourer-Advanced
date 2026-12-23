"""Non-game 0191 checks. Requires fresh isolated 0185, 0189, 0190 test outputs."""
import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
from run_0189 import prepare_job189
from run_0190 import ROOT, SRC, T, H, E, live_source, replace_once


def build_live(out, fix, previous, cc, flags, run):
    src = live_source(fix, out)
    body = src.read_text(encoding="utf8")
    key = '#include "test_state_0190.h"'
    body = replace_once(body, key, key + "".join(
        f'\n#include "test_{k}_0191.h"' for k in ("pull", "tex", "slab", "mix", "warp")))
    key = "    if(test183(argc,argv))return 0;"
    body = replace_once(body, key, "".join(
        f'    if(!strcmp(argv[1],"{k}191")) {{{k}191();return 0;}}\n'
        for k in ("pull", "tex", "slab", "screen", "mix", "warp")) + key)
    src.write_text(body, encoding="utf8", newline="\n")
    run(*flags, "/D_CRT_SECURE_NO_WARNINGS=", "/DWAVE2_COUPLED_FIXTURE", "/DLD_189_FIXTURE",
        "/I" + str(fix / "fixtures/fixtures"), "/c", src, "/Folive191.obj")
    objects = [previous / (name + ".obj") for name in (
        "cpu86", "gt6_vehicle_hub", "gt6_work_scheduler", "gt6_vspu_executor",
        "gt6_vehicle_trace", "gt6_wave2_0186", "rsx_vertex_compact189")]
    objects += [fix / ("rsx_" + k + ".obj") for k in
                ("dispatch", "vp_decompiler", "fp_decompiler", "texture_layout")]
    objects += [fix / "fixtures" / x for x in ("idle.obj", "fixtures/put.obj", "fixtures/sample.obj")]
    libs = [x + ".lib" for x in ("d3d12", "dxgi", "d3dcompiler", "dxguid", "uuid", "user32",
                                 "ole32", "synchronization", "advapi32", "gdi32", "shlwapi",
                                 "winmm", "psapi", "ws2_32", "dbghelp")]
    run(cc, "/nologo", "live191.obj", *objects, *libs, "/Fe:live191.exe", "/link",
        "/WX", "/opt:ref", "/incremental:no")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("empty_output", type=Path)
    parser.add_argument("fixtures_0185", type=Path)
    parser.add_argument("fixtures_0189", type=Path)
    parser.add_argument("fixtures_0190", type=Path)
    parser.add_argument("--only", nargs="+", choices=("ppu", "spu", "xform", "job", "pool", "live", "owner"))
    args = parser.parse_args()
    def need(name):
        return args.only is None or name in args.only
    out = args.empty_output.resolve()
    out.mkdir(exist_ok=True)
    cc = shutil.which("clang-cl")
    if not cc or any(out.iterdir()):
        parser.error("Use a VS x64 shell and an empty, isolated directory")
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("SPU_", "GT6_", "LD_", "RSX_", "GCM_", "LLVM_PROFILE", "VERIFY86"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1",
               LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1", LD_NO_PSO_LIBRARY="1")

    def run(*cmd, **extra):
        subprocess.run(cmd, cwd=out, env={**env, **extra}, check=True, timeout=100)

    inc = [SRC, ROOT, E / "libs/video", E / "runtime/spu", T, out, args.fixtures_0190.resolve()]
    inc += [E / s for s in ("include", "runtime", "libs/input", ".", "runtime/ppu",
                            "libs/video/rsx", "libs/sys", "libs", "runtime/platform",
                            "libs/system", "runtime/syscalls", "libs/sync", "runtime/spu/tests",
                            "libs/misc", "runtime/memory")]
    flags = [cc, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
             "/clang:-ffp-contract=off", *("/I" + str(p) for p in inc)]
    c = [*flags, "/TC", "/std:c11"]
    native = [*c, "/D_CRT_SECURE_NO_WARNINGS", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS",
              "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma",
              "/DSPU_ASSUME_RZ=1"]

    previous = args.fixtures_0189.resolve()
    cpp = [*flags, "/D_CRT_SECURE_NO_WARNINGS", "/TP", "/std:c++17", "/EHsc"]
    if need("spu") or need("job"):
        for k in (("fill", "job") if need("spu") else ("job",)):
            run(*native, H / f"test_{k}_0191.c", f"/Fe:{k}.exe", "/link", "/WX", "/opt:ref")
            if k == "job":
                for mode in ("0", "2"):
                    run(out / "job.exe", GT6_JOB_AHEAD_0191=mode)
            else:
                run(out / "fill.exe")
        run(*cpp, "/c", SRC / "gt6_perf_0190.cpp", "/Foperf191.obj")
    if need("xform"):
        run(*native, H / "test_xform_0191.c", "/Fe:xform.exe", "/link", "/WX", "/opt:ref")
        run(out / "xform.exe")
    if need("pool"):
        run(*cpp, H / "test_reserve_0191.cpp", previous / "gt6_work_scheduler.obj",
            previous / "gt6_vspu_executor.obj", "/Fe:reserve191.exe", "/link", "/WX", "/opt:ref")
        run(out / "reserve191.exe")
        bench = prepare_job189(out)
        code = bench.read_text(encoding="utf8")
        code = replace_once(code, "upper188_seed(ctx, ls, VERTICES);",
                            "upper188_seed(ctx, ls, VERTICES);\n    ctx->image_id = 0x15b62b86u;")
        code = replace_once(code, 'GT6_JOB_SPU_0189', 'GT6_JOB_AHEAD_0191')
        bench.write_text(code.replace("job189 arm=", "job191 arm=").replace("job189 pair=", "job191 pair="),
                         encoding="utf8", newline="\n")
        run(*native, "/I" + str(H), "/DGT6_JOB189_LINK=1", "/c", bench, "/Fobench191.obj")
        run(cc, "/nologo", "bench191.obj", *(previous / (k + ".obj") for k in
            ("gt6_work_scheduler", "gt6_vehicle_hub", "gt6_vspu_executor", "gt6_vehicle_trace",
             "gt6_wave2_0186")), "/Fe:bench191.exe", "/link", "/WX", "/opt:ref")
    if need("ppu"):
        spec = (ROOT / "CMakeLists.txt").read_text(encoding="utf8")
        chunk = spec.split("# BEGIN OWNER_TRACE_0190")[1].split("# END OWNER_TRACE_0190")[0]
        script = chunk.split("set(_owner190_ppu_ok")[0]
        parts = re.findall(r'"(\d+)\|(ppu_recomp_\d+.cpp)\|([a-f0-9]{64})"', chunk)
        assert len(parts) == 3
        for kind, name, digest in parts:
            src = (ROOT / "recompiled" / name).as_posix()
            script += (f'gt6_stage_owner_trace_ppu_0190("{src}" "{name}" "{digest}" "{kind}" ok)\n'
                       f'gt6_stage_owner_trace_ppu_0190("{src}" "reject_{name}" "0" "{kind}" bad)\n'
                       f'if(NOT ok OR bad OR EXISTS "reject_{name}")\n'
                       f'  message(FATAL_ERROR "PPU stage {kind}")\nendif()\n')
        (out / "ppu.cmake").write_text(script, encoding="utf8")
        run(shutil.which("cmake"), "-P", "ppu.cmake")
        for _, name, _ in parts:
            orig = (ROOT / "recompiled" / name).read_text(encoding="utf8")
            staged = (out / name).read_text(encoding="utf8")
            keep = [line for line in staged.splitlines(True) if
                    not line.strip().startswith(('#include "gt6_ppu_hooks_0190.h"', 'Gt6CarSubmitGuard190 ',
                                                 'gt6_owner190_ppu_modelset_submit(', 'gt6_owner190_ppu_j_complete('))]
            assert orig == "".join(keep)
        (out / "header191.cpp").write_text('#include "ppu_recomp.h"\n#include "gt6_ppu_hooks_0190.h"\n',
                                           encoding="utf8")
        run(*cpp, "/I" + str(ROOT / "recompiled"), "/Zs", "header191.cpp")
        print("PPU191 STAGE=3 REJECT=3 RESIDUE=0 HEADER=PASS")
    if need("owner"):
        for k in ("gt6_lod_0190", "gt6_owner_trace_0190"):
            run(*cpp, "/c", SRC / (k + ".cpp"), "/Fo" + k + ".obj")
        for k in ("owner_0190", "clock_0191"):
            run(*cpp, H / ("test_" + k + ".cpp"), "gt6_lod_0190.obj", "gt6_owner_trace_0190.obj",
                "/Fe:" + k + ".exe", "/link", "/WX", "/opt:ref")
            run(out / (k + ".exe"))
            if k == "owner_0190":
                run(out / (k + ".exe"), GT6_VEHICLE_HUB_0191="0")
    if need("live"):
        build_live(out, args.fixtures_0185.resolve(), previous, cc, c, run)
        for key in ("pull191", "tex191", "slab191", "warp191", "sequence190", "state190", "warp190",
                    "lodwarp190", "data189"):
            run(out / "live191.exe", key)
        run(out / "live191.exe", "warp191", LD_PULL_STREAM_0191="0", LD_TEX_LOOKUP_0191="0",
            LD_SLAB_BOUNDS_0191="0")
    print("CHECKED191", args.only or "ALL", "PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
