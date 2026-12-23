"""Isolated 0194 correctness checks, no game or benchmark invocation.
Use clang-cl in an x64 VS shell, new out directory and 0185/0189 fixtures.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_0190 import ROOT, SRC, T, H, E, replace_once
from run_0191 import build_live
from replay_geometry_0194 import R26_PREFIX, PAIR_PREFIX, eval_record, inspect_pairs


def warp_fixture(out):
    # Keep the 0192 independent pixel shader, reference upload and fences.
    # Six draws cover direct -> witness -> hit -> stale and a 3-span control.
    code = (T / "test_warp_0192.h").read_text(encoding="utf8")
    for key, new in (
        ("W = 4, H = 2, SPAN = 5049", "W = 6, H = 2, SPAN = 2560"),
        ("        ld_upload_reset();", "        warp_plan193(&plan, SPAN, GUEST_STEP);\n        ld_upload_reset();"),
        ("const int admit = ld_pull_admit192(&plan);", "int admit = 0;"),
        ("admit ? ld_pull_upload(&plan, &reuse) : NULL", "ld_pull_choose194(&plan, &reuse, &admit)"),
        ("CHECK151(reuse == (x == 2 || (x == 1 && !g_ld_pull_stream192)));",
         "CHECK151(reuse == (x >= (y == 0 && g_ld_pull_stream194 ? 4 : 2) && x < W-1));"),
        ("CHECK151(bypasses == (g_ld_pull_stream192 ? H : 0u));",
         "CHECK151(bypasses == (g_ld_pull_stream194 ? 5u : 2u));"),
        ("g_ld_pull_stream192, slab_mode", "g_ld_pull_stream194, slab_mode"),
        ("CASES=8 BYPASS", "CASES=12 BYPASS"),
    ):
        code = replace_once(code, key, new)
    (out / "warp194.h").write_text(code.replace("warp192(", "warp194(").replace("WARP192", "WARP194"),
                                  encoding="ascii", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--fixtures", type=Path, nargs=2, metavar=("DIR85", "DIR89"))
    parser.add_argument("--only", choices=("live", "submit", "spu", "last", "phase", "tess"))
    args = parser.parse_args()
    cc = shutil.which("clang-cl")
    out = args.out.resolve()
    if not cc or out.exists() or (args.only in ("live", None) and not args.fixtures):
        parser.error("need clang-cl, unused output path and both fixtures for live")
    out.mkdir()
    env = {k:v for k,v in os.environ.items() if not k.startswith(
        ("LD_", "GT6_", "SPU_", "GCM_", "RSX_", "PS3_", "VERIFY86", "LLVM_PROFILE", "MIX_"))}
    env.update(TMP=str(out), TEMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1",
               LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1", LD_NO_PSO_LIBRARY="1")

    def run(*cmd, expect=0, **extra):
        p = subprocess.run(cmd, cwd=out, env={**env, **extra}, timeout=120, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
        log = p.stdout.decode("utf8", errors="replace")
        print("\n".join(line for line in log.splitlines() if not line.startswith(R26_PREFIX)).rstrip(),
              flush=True)
        if p.returncode != expect or ": warning " in log.lower() or ": error " in log.lower():
            raise RuntimeError(f"expected {expect}, got {p.returncode} at {cmd[0]}")
        return log

    inc = [SRC, ROOT, E / "libs/video", E / "runtime/spu", T, H, out]
    inc += [E / s for s in ("include", "runtime", "libs/input", ".", "runtime/ppu",
                            "libs/video/rsx", "libs/sys", "libs", "runtime/platform",
                            "libs/system", "runtime/syscalls", "libs/sync", "runtime/spu/tests",
                            "libs/misc", "runtime/memory")]
    base = [cc, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
            "/clang:-ffp-contract=off", *("/I"+str(path) for path in inc)]
    c = [*base, "/TC", "/std:c11"]
    crt = "/D_CRT_SECURE_NO_WARNINGS"
    cpp = [*base, crt, "/TP", "/std:c++17", "/EHsc"]
    native = [*c, crt, "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS", "-fno-strict-aliasing",
              "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    if args.only in ("live", None):
        warp_fixture(out)

        def prepare(*cmd):
            if "/Folive191.obj" in cmd:
                src = Path(cmd[cmd.index("/c") + 1])
                text = src.read_text(encoding="utf8")
                key = '#include "test_warp_0191.h"'
                text = replace_once(text, key, key + "".join(
                    f'\n#include "{name}.h"' for name in (
                        "test_pull_0192", "test_mix_0192", "test_plan_0193",
                        "test_pull_0194", "test_mix_0194", "warp194")))
                key = "    if(test183(argc,argv))return 0;"
                text = replace_once(text, key, "".join(
                    f'    if(!strcmp(argv[1],"{k}")) {{{k}();return 0;}}\n' for k in (
                        "pull192", "dirty192", "zeta192", "screen192", "mix192", "plan193",
                        "screen_plan193", "pull194", "pull_gate194", "pull_micro194", "mix194", "warp194")) + key)
                src.write_text(text, encoding="utf8", newline="\n")
            run(*cmd)

        build_live(out, *(p.resolve() for p in args.fixtures), cc, c, prepare)
        exe = out / "live194.exe"
        (out / "live191.exe").rename(exe)
        run(exe, "pull_gate194", LD_PULL_STREAM_0194="0", expect=3)
        run(exe, "pull_gate194")
        run(exe, "pull194")
        for mode in ("0", "1"):
            log = run(exe, "warp194", LD_PULL_STREAM_0194=mode)
            if not all(s in log for s in ("WARP debug=ON errors=0 warnings=0 COM_FINAL_REFS=0",
                                          "BYTE_DIFFS=0 PIXEL_DIFFS=0", "WARP194 PULL="+mode)):
                raise ValueError("missing WARP evidence")
        for mode in ("pull192", "dirty192", "zeta192", "plan193", "warp191", "data189"):
            run(exe, mode)
    if args.only in ("spu", None):
        run(sys.executable, "-B", H / "prepare_spuprod_0194.py",
            ROOT / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c", out / "img249_body_0192.inc")
        run(*native, H / "test_spuprod_0194.c", "/Fe:prod.exe", *link)
        for mode in ("0", "1"):
            run(out / "prod.exe", GT6_IMG249_UNPACK_0194=mode)
    if args.only in ("last", None):
        run(sys.executable, "-B", H / "prepare_img236_0194.py",
            ROOT / "spu_jobs/jobmod_44ed3fe39dae_e0030/spu_recomp.c", out / "img236_0185.inc")
        run(*native, "/DSPU_USE_DISPATCH_MT", "/DSPU_CALL_FAST_PATH", "/DSPU_NO_LS_DIAG=1",
            "/DSPU_CTX_TRAMPOLINE=1", "/DSPU_WRCH_INLINE=1", "/GS-",
            H / "test_img236_0194.c", "/Fe:last.exe", *link)
        for mode in ("0", "1"):
            run(out / "last.exe", GT6_IMG236_LAST_0194=mode)
    if args.only in ("submit", None):
        run(*cpp, H / "test_submit_0194.cpp", SRC / "gt6_lod_0190.cpp", "/Fe:submit.exe", *link)
        run(out / "submit.exe", GT6_OWNER_SELECT_0194="0", expect=3)
        run(out / "submit.exe")
        run(*cpp, H / "test_pass_0192.cpp", "/Fe:pass.exe", *link)
        for mode in ("0", "1"):
            run(out / "pass.exe", GT6_OWNER_SELECT_0194=mode)
        run(out / "pass.exe", GT6_PASS_VIEW_0192="0")
    if args.only in ("tess", None):
        run(*cpp, H / "test_tess_0194.cpp", SRC / "gt6_lod_0190.cpp", "/Fe:tess.exe", *link)
        run(out / "tess.exe", GT6_TESS_PAIR_0194="0", expect=3)
        log = run(out / "tess.exe", GT6_TESS_PAIR_0194="1")
        if log.count("[tess194] ") != 2 or log.count("[r26-192] ") != 2:
            raise ValueError("expected two distinct AI pairs")
        records = [eval_record(line) for line in log.splitlines() if line.startswith(R26_PREFIX)]
        pairs = [line for line in log.splitlines() if line.startswith(PAIR_PREFIX)]
        result = inspect_pairs(pairs, records, records[0][0][0])
        if result != dict(job_pairs=2, s_zero=1, s_nonzero=1, main=1, protected=1):
            raise ValueError(f"unexpected runtime record join {result}")
        run(sys.executable, "-B", H / "replay_geometry_0194.py", "--selftest")
    if args.only in ("phase", None):
        run(*c, crt, T / "test_phase_0194.c", "/Fe:phase.exe", *link)
        run(out / "phase.exe")
    print("CHECKED194", args.only or "ALL", "PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
