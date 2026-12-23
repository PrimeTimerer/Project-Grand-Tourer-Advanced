"""Non-game isolated fixtures. VS x64 + clang-cl, fresh 0185/0189/0190 artifacts.
Usage: run_0192.py EMPTY_DIR DIR85 DIR89 DIR90 [--only ...]. No timing runs.
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
from run_0190 import H, T, ROOT, E, SRC, replace_once, stage
from run_0191 import build_live


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for k in ("out", "f85", "f89", "f90"):
        parser.add_argument(k, type=Path)
    parser.add_argument("--only", nargs="+", choices=["be38", "producer", "body", "job", "live", "owner", "pass", "phase", "stage", "fill"])
    args = parser.parse_args()
    out, fix, old, stage90 = [getattr(args, k).resolve() for k in ("out", "f85", "f89", "f90")]
    cc = shutil.which("clang-cl")
    if not cc or out.exists():
        parser.error("Requires clang-cl and an unused output path")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("LD_", "SPU_", "GT6_", "GCM_", "RSX_", "VERIFY86", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1",
               LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1", LD_NO_PSO_LIBRARY="1")

    def run(*cmd, **more):
        subprocess.run(cmd, cwd=out, env={**env, **more}, check=True, timeout=100)

    def need(key):
        return not args.only or key in args.only

    inc = [SRC, ROOT, E / "libs/video", E / "runtime/spu", T, H, out, stage90]
    inc += [E / s for s in ("include", "runtime", "libs/input", ".", "runtime/ppu",
                            "libs/video/rsx", "libs/sys", "libs", "runtime/platform",
                            "libs/system", "runtime/syscalls", "libs/sync", "runtime/spu/tests",
                            "libs/misc", "runtime/memory")]
    common = [cc, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
              "/clang:-ffp-contract=off", *("/I" + str(p) for p in inc)]
    c = [*common, "/TC", "/std:c11"]
    cpp = [*common, "/D_CRT_SECURE_NO_WARNINGS", "/TP", "/std:c++17", "/EHsc"]
    native = [*c, "/D_CRT_SECURE_NO_WARNINGS", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS",
              "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma",
              "/DSPU_ASSUME_RZ=1"]
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    for key, switch in (("job", "GT6_JOB_PREP_0192"), ("producer", "GT6_PRODUCER_0192"),
                        ("body", "GT6_BODY_0192"),
                        ("be38", "GT6_BE38_0192")):
        if not need(key):
            continue
        sources = [H / f"test_{key}_0192.c"]
        if key == "body":
            run(sys.executable, "-B", H / "prepare_body_0192.py",
                ROOT / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c", out / "img249_body_0192.inc")
        if key == "producer":
            run(sys.executable, "-B", H / "prepare_producer_0192.py",
                ROOT / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c", out / "img249_producer_0192.inc")
        if key == "be38":
            run(sys.executable, "-B", H / "prepare_be38_0192.py",
                ROOT / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c", out)
            sources.extend([SRC / "gt6_native_smoothmesh.c", H / "pdi_leaf_callbacks.c"])
        run(*native, *sources, f"/Fe:{key}.exe", *link)
        for mode in ("0", "1"):
            run(out / (key + ".exe"), **{switch: mode})
    if need("stage"):
        stage(out, run)
        staged = (out / "img249.c").read_text(encoding="utf8")
        for anchor in ["gt6_img249_producer_12f50(ctx)", "loc_00013220_0192:", "loc_00013790_0192:",
                       "gt6_owner192_eval(ctx, 1);", "gt6_owner192_eval(ctx, 0);"] + [
                f"gt6_owner192_stage(ctx, {n}u)" for n in (2, 4, 5, 6, 7)]:
            if staged.count(anchor) != 1:
                raise ValueError(anchor)
        prod = ["/DSPU_USE_DISPATCH_MT", "/DSPU_CALL_FAST_PATH", "/DSPU_NO_LS_DIAG=1",
                "/DSPU_CTX_TRAMPOLINE=1", "/DSPU_WRCH_INLINE=1", "/GS-"]
        for num, ident in ((249, "9039b3cc346b"), (236, "44ed3fe39dae")):
            run(*native, *prod, "/I" + str(ROOT / "spu_jobs" / f"jobmod_{ident}_e0030"),
                "/Zs", f"img{num}.c")
        print("STAGE192 EXTRA_SITES=10 GUARD_REJECT=2 SYNTAX=PASS")
    if need("fill"):
        run(*native, H / "test_fill_0192.c", "/Fe:fill.exe", *link)
        run(out / "fill.exe")
    if need("phase"):
        run(*c, "/D_CRT_SECURE_NO_WARNINGS", T / "test_phase_0192.c", "/Fe:phase.exe", *link)
        run(out / "phase.exe")
        for name in ("halt", "halt_live"):
            run(*c, "/D_CRT_SECURE_NO_WARNINGS", T / ("test_" + name + "_0188.c"), f"/Fe:{name}.exe", *link)
            for mode in (("0", "1") if name == "halt_live" else ("1",)):
                run(out / (name + ".exe"), GCM_HALT_READY_0188=mode)
    if need("pass"):
        run(*cpp, H / "test_pass_0192.cpp", "/Fe:pass.exe", *link)
        run(out / "pass.exe")
        run(out / "pass.exe", GT6_PASS_VIEW_0192="0")
    if need("owner"):
        run(*cpp, H / "test_owner_0192.cpp", SRC / "gt6_lod_0190.cpp", "/Fe:owner.exe", *link)
        run(out / "owner.exe")
    if need("live"):
        def prepare(*cmd):
            if "/Folive191.obj" in cmd:
                src = Path(cmd[cmd.index("/c") + 1])
                body = src.read_text(encoding="utf8")
                key = '#include "test_warp_0191.h"'
                body = replace_once(body, key, key + "".join(
                    f'\n#include "test_{k}_0192.h"' for k in ("pull", "mix", "warp")))
                key = "    if(test183(argc,argv))return 0;"
                body = replace_once(body, key, "".join(
                    f'    if(!strcmp(argv[1],"{k}192")) {{{k}192();return 0;}}\n'
                    for k in ("pull", "dirty", "screen", "mix", "warp", "zeta")) + key)
                src.write_text(body, encoding="utf8", newline="\n")
            run(*cmd)
        build_live(out, fix, old, cc, c, prepare)
        exe = out / "live192.exe"
        (out / "live191.exe").rename(exe)
        for action in ("pull192", "dirty192", "zeta192", "warp192", "pull191", "slab191", "tex191", "warp191", "warp190",
                       "lodwarp190", "data189", "state190", "sequence190"):
            run(exe, action)
        run(exe, "warp192", LD_PULL_STREAM_0192="0", LD_SLAB_DIRTY_0192="0")
        run(exe, "warp191", LD_PULL_STREAM_0192="0", LD_SLAB_DIRTY_0192="0")
    print("CHECKED192", args.only or "ALL", "PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
