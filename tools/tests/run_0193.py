"""Non-game 0193 correctness tests. Use a new directory in an x64 VS shell.
The live fixture takes fresh run_0185.py and run_0189.py --build-only outputs.
Run without --only for both. No timing runs.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_0191 import build_live
from run_0190 import ROOT, SRC, T, H, E, replace_once
from prepare_be38_0192 import prepare


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("out", type=Path)
    ap.add_argument("f85", type=Path)
    ap.add_argument("f89", type=Path)
    ap.add_argument("--only", choices=["mesh", "live"])
    args = ap.parse_args()
    cc = shutil.which("clang-cl")
    out = args.out.resolve()
    if not cc or out.exists():
        ap.error("requires clang-cl and a new directory")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("LD_", "SPU_", "GT6_", "GCM_", "RSX_", "VERIFY86", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1",
               LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1", LD_NO_PSO_LIBRARY="1")

    def run(*cmd, **extra):
        subprocess.run(cmd, cwd=out, env={**env, **extra}, check=True, timeout=120)

    inc = [SRC, ROOT, E / "libs/video", E / "runtime/spu", T, H, out]
    inc += [E / s for s in ("include", "runtime", "libs/input", ".", "runtime/ppu",
                            "libs/video/rsx", "libs/sys", "libs", "runtime/platform",
                            "libs/system", "runtime/syscalls", "libs/sync", "runtime/spu/tests",
                            "libs/misc", "runtime/memory")]
    c = [cc, "/nologo", "/TC", "/std:c11", "/O2", "/W4", "/WX", "/Gy", "/Gw",
         "/arch:AVX2", "/clang:-ffp-contract=off", *("/I" + str(p) for p in inc)]
    if args.only != "live":
        prepare(ROOT / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c", out)
        adapter = out / "mask_adapter193.c"
        adapter.write_text('#include "gt6_native_smoothmesh.c"\n'
                           'void test_masks193(u128 s, unsigned n, uint8_t b[32], uint64_t a[5])\n'
                           '{ sm_be38_masks193(s, n, b, a); }\n', encoding="ascii")
        run(*c, "/D_CRT_SECURE_NO_WARNINGS", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS",
            "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma",
            "/DSPU_ASSUME_RZ=1", H / "test_be38_0193.c", adapter,
            H / "pdi_leaf_callbacks.c", "/Fe:be193.exe", "/link", "/WX", "/opt:ref", "/incremental:no")
        for mode in ("0", "1"):
            run(out / "be193.exe", GT6_BE38_MASK_0193=mode)
        run(out / "be193.exe", GT6_BE38_0192="0", GT6_BE38_MASK_0193="1")
    if args.only != "mesh":
        # Construct the existing WARP fixture's upload from the actual planner.
        # Its independent pixel oracle, guest mutation, and fence checks stay intact.
        warp = (T / "test_warp_0192.h").read_text(encoding="utf8")
        warp = replace_once(warp, "SPAN = 5049", "SPAN = 5056")
        warp = replace_once(warp, "        ld_upload_reset();",
                            "        warp_plan193(&plan, SPAN, GUEST_STEP);\n        ld_upload_reset();")
        (out / "plan_warp193.h").write_text(warp, encoding="utf8", newline="\n")

        def prepare_live(*cmd):
            if "/Folive191.obj" in cmd:
                src = Path(cmd[cmd.index("/c") + 1])
                body = src.read_text(encoding="utf8")
                key = '#include "test_warp_0191.h"'
                body = replace_once(body, key, key + '\n#include "test_pull_0192.h"\n'
                                    '#include "test_mix_0192.h"\n#include "test_plan_0193.h"\n'
                                    '#include "plan_warp193.h"')
                key = "    if(test183(argc,argv))return 0;"
                body = replace_once(body, key, "".join(
                    f'    if(!strcmp(argv[1],"{k}")) {{{k}();return 0;}}\n' for k in (
                        "pull192", "dirty192", "zeta192", "screen192", "mix192", "warp192",
                        "plan193", "screen_plan193")) + key)
                src.write_text(body, encoding="utf8", newline="\n")
            run(*cmd)

        build_live(out, args.f85.resolve(), args.f89.resolve(), cc, c, prepare_live)
        exe = out / "live193.exe"
        (out / "live191.exe").rename(exe)
        run(exe, "plan193")
        for mode in ("0", "1"):
            run(exe, "warp192", LD_PULL_PLAN_0193=mode)
        for name in ("pull192", "dirty192", "zeta192", "warp191", "data189"):
            run(exe, name)
    print("CHECKED193", args.only or "ALL", "PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
