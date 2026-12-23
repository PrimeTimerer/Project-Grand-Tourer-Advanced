"""Standalone 0197 checks in an x64 VS shell, no timing or game execution.
Supply freshly compiled 0185 and 0189 fixtures for the live-draw tests.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_0190 import ROOT, SRC, H, E, T, replace_once
from run_0191 import build_live
from run_0194 import warp_fixture
from analyze_halt_0196 import parse, validate


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("out", type=Path)
    ap.add_argument("--fixtures", nargs=2, type=Path)
    ap.add_argument("--only", choices=("live", "halt", "owner"))
    args = ap.parse_args()
    out = args.out.resolve()
    cc = shutil.which("clang-cl")
    if not cc or out.exists() or (args.only in (None, "live") and not args.fixtures):
        ap.error("requires clang-cl, an unused directory and 0185/0189 fixtures for live")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("LD_", "SPU_", "GT6_", "GCM_", "RSX_", "PS3_", "VERIFY86", "LLVM_PROFILE", "MIX_"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1",
               LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1", LD_NO_PSO_LIBRARY="1")

    def run(*cmd, expect=0, **extra):
        child = subprocess.run(cmd, cwd=out, env={**env, **extra}, timeout=120,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        log = child.stdout.decode("utf-8", errors="replace")
        if log:
            print(log.rstrip(), flush=True)
        if child.returncode != expect or ": warning " in log.lower() or ": error " in log.lower():
            raise RuntimeError(f"expected {expect}, got {child.returncode} at {cmd[0]}")
        return log

    inc = [SRC, ROOT, E / "libs/video", E / "runtime/spu", T, H, out]
    inc += [E / s for s in ("include", "runtime", "libs/input", ".", "runtime/ppu",
                            "libs/video/rsx", "libs/sys", "libs", "runtime/platform",
                            "libs/system", "runtime/syscalls", "libs/sync", "runtime/spu/tests",
                            "libs/misc", "runtime/memory")]
    c = [cc, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2", "/TC", "/std:c11",
         "/clang:-ffp-contract=off", *("/I" + str(p) for p in inc)]
    native = [*c, "/D_CRT_SECURE_NO_WARNINGS", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS",
              "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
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
                        "test_pull_0194", "test_mix_0194", "warp194", "test_tex_0195",
                        "test_index_0195", "test_mirror_0195", "test_warp_0195", "test_mix_0195",
                        "test_pull_copy_0196", "test_reuse_0196", "test_warp_0196", "test_mix_0196",
                        "test_delta_bytes_0197", "test_delta_slot_0197", "test_mix_0197")))
                key = "    if(test183(argc,argv))return 0;"
                text = replace_once(text, key, "".join(
                    f'    if(!strcmp(argv[1],"{k}")) {{{k}();return 0;}}\n' for k in (
                        "pull192", "dirty192", "zeta192", "screen192", "mix192", "plan193",
                        "screen_plan193", "pull194", "pull_gate194", "pull_micro194", "mix194", "warp194",
                        "tex195", "tex_micro195", "index195", "index_micro195", "gate195", "mirror195",
                        "mirror_micro195", "warp195", "mix195", "gate196", "reuse196",
                        "copy196", "copy_check196", "warp196", "mix_check196",
                        "copy_micro196", "reuse_micro196", "mix196", "resident_check196", "resident_micro196",
                        "delta_bytes_check197", "delta_bytes_micro197", "warp197", "gate197", "mix_check197", "mix197")) + key)
                src.write_text(text, encoding="utf8", newline="\n")
            run(*cmd)

        build_live(out, *(p.resolve() for p in args.fixtures), cc, c, prepare)
        exe = out / "live191.exe"
        run(exe, "gate197", LD_PULL_DELTA_0197="0", expect=3)
        run(exe, "gate197", LD_PULL_DELTA_0197="1")
        run(exe, "gate196", LD_PULL_REUSE_0196="0", LD_PULL_LARGE_0196="0", expect=3)
        run(exe, "gate196", LD_PULL_REUSE_0196="1", LD_PULL_LARGE_0196="1")
        for case in ("mix_check197", "reuse196", "copy196", "mix_check196", "resident_check196"):
            run(exe, case, LD_PULL_REUSE_0196="1", LD_PULL_LARGE_0196="1")
        log = run(exe, "copy_check196")
        if "PAYLOAD_DIFFS=0" not in log or "WARP debug=ON errors=0 warnings=0 COM_FINAL_REFS=0" not in log:
            raise RuntimeError("copy readback validation unavailable")
        run(exe, "gate195", LD_INDEX16_0195="0", expect=3)
        run(exe, "gate195")
        for case in ("index195", "tex195", "mirror195"):
            run(exe, case)
        run(exe, "tex195", LD_TYPED_TEXTURES="0")
        run(exe, "mirror195", LD_MIRROR_INDEX_0195="0")
        log = run(exe, "delta_bytes_check197")
        if "BYTE_DIFFS=0" not in log or "WARP debug=ON errors=0 warnings=0 COM_FINAL_REFS=0" not in log:
            raise RuntimeError("delta readback validation unavailable")
        for case in ("warp197", "warp196", "warp195", "warp194", "warp191", "data189"):
            log = run(exe, case)
            if ("WARP debug=ON errors=0 warnings=0 COM_FINAL_REFS=0" not in log or
                    "PIXEL_DIFFS=0" not in log):
                raise RuntimeError("WARP validation unavailable")
        for case in ("pull194", "plan193", "pull192", "dirty192", "zeta192", "tex191", "slab191"):
            run(exe, case)
    if args.only in ("owner", None):
        cpp = [a for a in c if a not in ("/TC", "/std:c11")]
        cpp += ["/std:c++17", "/TP", "/EHsc", "/D_CRT_SECURE_NO_WARNINGS"]
        src_names = ("gt6_work_scheduler", "gt6_vspu_executor", "gt6_wave2_0186",
                     "gt6_vehicle_hub", "gt6_vehicle_trace")
        run(*cpp, "/c", *(SRC / (n + ".cpp") for n in src_names))
        objs = [n + ".obj" for n in src_names]
        defs = ["/DGT6_" + k + "_LINK=1" for k in ("WAVE2", "BATCH187", "UPPER188", "JOB189")]
        run(*native, *defs, "/c", SRC / "gt6_native_smoothmesh.c", "/Fosmooth197.obj")
        for name in ("test_prefix_0197", "test_reserve_0189", "test_reserve_0191"):
            run(*cpp, H / (name + ".cpp"), *objs[:2], "/Fe:" + name + ".exe", *link)
            run(out / (name + ".exe"))
        for name in ("test_lead_0197", "test_pool_lead_0197", "test_xform_pair_0197",
                     "test_clip_0188", "test_job_0189", "test_xform_0191", "test_job_0191",
                     "test_job_0192", "test_sm_window_0195"):
            exe = out / (name + ".exe")
            run(*native, H / (name + ".c"), *(objs if name == "test_pool_lead_0197" else []),
                "/Fe:" + name + ".exe", *link)
            if name == "test_lead_0197":
                run(exe, GT6_JOB_PREP_0192="1", GT6_JOB_LEAD_0197="0", expect=3)
                run(exe, GT6_JOB_PREP_0192="1", GT6_JOB_LEAD_0197="1")
                run(exe, GT6_JOB_PREP_0192="0", GT6_JOB_LEAD_0197="2")
            elif name == "test_job_0191":
                for v in ("0", "2"):
                    run(exe, GT6_JOB_AHEAD_0191=v)
            elif name == "test_job_0192":
                for v in ("0", "1"):
                    run(exe, GT6_JOB_PREP_0192=v)
            elif name in ("test_clip_0188", "test_xform_0191"):
                for v in ("0", "1"):
                    run(exe, GT6_SM_PAIRS_0197=v)
            else:
                run(exe)
    if args.only in ("halt", None):
        for test in ("test_notify_0197", "test_halt_0196", "test_gcm_halt_0196"):
            run(*native, T / (test + ".c"), "/Fe:" + test + ".exe", *link)
            log = run(out / (test + ".exe"))
            if test == "test_gcm_halt_0196":
                old_log = run(out / (test + ".exe"), GCM_PUT_MATCH_0197="0")
                if parse(old_log.splitlines()) != parse(log.splitlines()):
                    raise RuntimeError("notify rollback diagnostic differences")
                if not validate(parse(log.splitlines())):
                    raise RuntimeError("missing diagnostic partitions")
                for old, new in (("inside_to_return=416", "inside_to_return=0"),
                                 ("classified=208", "classified=207"),
                                 ("gap_qpc=0", "gap_qpc=1"),
                                 ("[gcm-put-evidence196]", "missing")):
                    if old not in log:
                        raise RuntimeError("invalid test fixture")
                    try:
                        validate(parse(log.replace(old, new, 1).splitlines()))
                    except ValueError:
                        continue
                    raise RuntimeError("corrupt diagnostic accepted")
                print("ANALYZE196 REJECTED=4/4")
    print("CHECKED197", args.only or "all", "PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
