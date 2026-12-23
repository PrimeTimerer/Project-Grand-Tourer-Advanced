"""Build and verify the 0202 SPU fusion in a new isolated directory."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
import run_0201 as previous


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    out = args.out.resolve()
    compiler = shutil.which("clang-cl")
    if out.exists() or not compiler:
        parser.error("use an x64 VS shell and a new output directory")
    out.mkdir()
    root, src, engine, tests, engine_tests = previous.ROOT, previous.SRC, previous.E, previous.H, previous.T
    env = {key: value for key, value in os.environ.items() if not key.startswith(
        ("GT6_", "GCM_", "SPU_", "RSX_", "LD_", "PS3_", "LLVM_PROFILE", "VERIFY86"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")
    inc = [src, root, engine / "libs/video", engine / "runtime/spu", engine_tests, tests, out]
    inc += [engine / path for path in (
        "include", "runtime", "libs/input", ".", "runtime/ppu", "libs/video/rsx", "libs/sys",
        "libs", "runtime/platform", "runtime/syscalls", "libs/system", "libs/misc", "runtime/memory")]
    common = [compiler, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
              "/clang:-ffp-contract=off", "/D_CRT_SECURE_NO_WARNINGS", *("/I" + str(path) for path in inc)]
    cc = [*common, "/std:c11", "/TC", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS", "-fno-strict-aliasing",
          "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    cpp = [*common, "/std:c++17", "/TP", "/EHsc"]
    lead = ["/DGT6_PREFIX_0200_STAGED=1", "/DGT6_LEAD_0201_STAGED=1"]
    staged = [*lead, "/DGT6_FUSE_0202_STAGED=1"]
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    trace = []

    def run(label, *cmd, expect=0, **settings):
        completed = subprocess.run(cmd, cwd=out, env={**env, **settings}, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT, timeout=100)
        (out / (label + ".log")).write_bytes(completed.stdout)
        msg = completed.stdout.decode("utf8", "replace")
        if completed.returncode != expect or re.search(r"(?i): (?:fatal )?(?:error|warning)\b", msg):
            raise RuntimeError(f"{label} rc={completed.returncode} expected={expect}\n{msg[-3000:]}")
        trace.append((label, completed.returncode))
        print(label, "PASS", flush=True)

    def verify_stage(*cmd):
        harness = out / "sites.cmake"
        script = harness.read_text(encoding="utf8")
        marker = 'gt6_stage_upper188("bad249.c"'
        if script.count(marker) != 1:
            raise ValueError("missing stage mutation fixture")
        script = script.replace(marker, 'if(NOT _lead201_ready OR NOT _prefix200_ready)\n'
                                '    message(FATAL_ERROR "missing verified lead gates")\nendif()\n' + marker)
        script += '\nif(_lead201_ready OR _prefix200_ready)\n'
        script += '    message(FATAL_ERROR "bad image triggered prefix admission")\nendif()\n'
        harness.write_text(script, encoding="utf8", newline="\n")
        run("stage", *cmd)

    previous.stage(out, verify_stage)
    staged_image = (out / "img249.c").read_text(encoding="utf8")
    for pc, count in (("13220", 3), ("13790", 2)):
        if staged_image.count(f"gt6_job200_ready(ctx, 0x{pc}u);") != count:
            raise ValueError(f"missing verified 0201 split sites at {pc}")
    image = root / "spu_jobs/jobmod_9039b3cc346b_e0030"
    run("stage_syntax", *cc, "/DSPU_CALL_FAST_PATH=1", "/I" + str(image), "/Zs", "img249.c")
    run("stage_extract", sys.executable, "-B", tests / "prepare_split_pool_0200.py", out)

    run("stock_link", *cc, tests / "test_xform_pair_0197.c", "/Fe:stock.exe", *link)
    runner = tests / "test_upper_0202.c"
    run("lead_link", *cc, *lead, runner, "/Fe:lead.exe", *link)
    run("lead_fuse_inert", out / "lead.exe", expect=3, GT6_JOB_FUSE_0202="1")
    run("upper_link", *cc, *staged, runner, "/Fe:upper.exe", *link)
    for mode in ("0", "1", "2"):
        run("upper_" + mode, out / "upper.exe", expect=3 if mode == "0" else 0, GT6_JOB_FUSE_0202=mode)

    bridge = src / "gt6_wave2_0186.cpp"
    run("plain_bridge", *cpp, "/c", bridge, "/Fo:plain_bridge.obj")
    run("lead_bridge", *cpp, *lead, "/c", bridge, "/Fo:lead_bridge.obj")
    names = ("gt6_work_scheduler", "gt6_vspu_executor", "gt6_vehicle_hub", "gt6_vehicle_trace")
    objects = [name + ".obj" for name in names]
    run("host", *cpp, *staged, "/c", *(src / (name + ".cpp") for name in names), bridge)
    run("test_bridge", *cpp, *staged, "/c", tests / "test_fuse_pool_0202.cpp")

    text = (tests / "test_split_pool_0200.c").read_text(encoding="utf8")
    text = text.replace("GT6_JOB_PREFIX_0200", "GT6_JOB_FUSE_0202").replace("sm_prefix200_stats", "sm_lead201_stats")
    text = text.replace('#include "../../src/gt6_img249_0194.h"', '#include "gt6_img249_0194.h"')
    text = text.replace("PREFIX200", "FUSE202").replace("SPLIT_POOL_0200", "FUSE_ORACLE_0202")
    if text.count("int main(void)") != 1:
        raise ValueError("ambiguous real-pool fixture entry")
    (out / "fuse_oracle.c").write_text(text, encoding="utf8", newline="\n")
    (out / "fuse_source.inc").write_text(text.replace("int main(void)", "int fuse_oracle202(void)"),
                                          encoding="utf8", newline="\n")
    run("oracle_link", *cc, *staged, "fuse_oracle.c", *objects, "gt6_wave2_0186.obj", "/Fe:fuse_oracle.exe", *link)
    for mode in ("1", "2"):
        for body, unpack in (("1", "1"), ("1", "0"), ("0", "0")):
            run("oracle_" + mode + body + unpack, out / "fuse_oracle.exe", GT6_JOB_FUSE_0202=mode,
                GT6_BODY_0192=body, GT6_IMG249_UNPACK_0194=unpack)
    run("fuse_cost_link", *cc, *staged, tests / "test_fuse_cost_0202.c", *objects,
        "test_fuse_pool_0202.obj", "/Fe:fuse_cost.exe", *link)
    run("fuse_cost_check", out / "fuse_cost.exe", "--check")
    (out / "checks_0202.json").write_text(json.dumps(trace), encoding="utf8", newline="\n")
    print(f"CHECKED202 {len(trace)} PASS TIMING_RUNS=0")
    print(f'Optional QTC: "{out / "fuse_cost.exe"}" --bench')


if __name__ == "__main__":
    main()
