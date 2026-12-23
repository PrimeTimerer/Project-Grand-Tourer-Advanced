"""Offline verification for the 0203 early SPU prefix. No timing runs."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
import run_0202 as base


def adapt_owner(text):
    text, marker, _ = text.partition("int main(void)")
    if not marker:
        raise ValueError("0202 owner main is missing")
    replacements = {
        "SM_XFORM_HDR + 64u * 32u": "SM_XFORM_HDR + prefix203 * 32u",
        "(const uint8_t*)in) == 64u": "(const uint8_t*)in) == prefix203",
        "(count >> 2) - 16u": "(count >> 2) - prefix203 / 4u",
        "UPPER188_IN + 64u * stride": "UPPER188_IN + prefix203 * stride",
        "fused ? 64u : 32u": "fused ? prefix203 : 32u",
        "i = 64u; i < count": "i = prefix203; i < count",
        "63u * stride": "(prefix203 - 1u) * stride",
        "i == 37u": "i == prefix203 - 3u",
    }
    for old, new in replacements.items():
        if old not in text:
            raise ValueError("0202 owner fixture changed: " + old)
        text = text.replace(old, new)
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    out = args.out.resolve()
    compiler = shutil.which("clang-cl")
    if out.exists() or not compiler:
        parser.error("use an x64 VS shell and a new output directory")
    out.mkdir()
    p = base.previous
    root, src, engine, tests = p.ROOT, p.SRC, p.E, p.H
    inc = [src, root, engine / "libs/video", engine / "runtime/spu", p.T, tests, out]
    inc += [engine / name for name in (
        "include", "runtime", "libs/input", ".", "runtime/ppu", "libs/video/rsx", "libs/sys",
        "libs", "runtime/platform", "runtime/syscalls", "libs/system", "libs/misc", "runtime/memory")]
    common = [compiler, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
              "/clang:-ffp-contract=off", "/D_CRT_SECURE_NO_WARNINGS", *("/I" + str(path) for path in inc)]
    cc = [*common, "/std:c11", "/TC", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS", "-fno-strict-aliasing",
          "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    cpp = [*common, "/std:c++17", "/TP", "/EHsc"]
    staged = ["/DGT6_PREFIX_0200_STAGED=1", "/DGT6_LEAD_0201_STAGED=1", "/DGT6_FUSE_0202_STAGED=1"]
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    env = {key: value for key, value in os.environ.items() if not key.startswith(
        ("GT6_", "GCM_", "SPU_", "RSX_", "LD_", "PS3_", "LLVM_PROFILE", "VERIFY86"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")
    checks = []

    def run(label, *cmd, **settings):
        res = subprocess.run(cmd, cwd=out, env={**env, **settings}, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, timeout=100)
        (out / (label + ".log")).write_bytes(res.stdout)
        msg = res.stdout.decode("utf8", "replace")
        if res.returncode or re.search(r"(?i): (?:fatal )?(?:error|warning)\b", msg):
            raise RuntimeError(f"{label} rc={res.returncode}\n{msg[-3000:]}")
        checks.append(label)
        print(label, "PASS", flush=True)

    p.stage(out, lambda *cmd: run("stage", *cmd))
    text = (out / "img249.c").read_text(encoding="utf8")
    for pc, count in (("13220", 3), ("13790", 2)):
        if text.count(f"gt6_job200_ready(ctx, 0x{pc}u);") != count:
            raise ValueError(f"missing verified split sites at {pc}")
    image = root / "spu_jobs/jobmod_9039b3cc346b_e0030"
    run("syntax_249", *cc, "/DSPU_CALL_FAST_PATH=1", "/I" + str(image), "/Zs", "img249.c")
    run("extract_249", sys.executable, "-B", tests / "prepare_split_pool_0200.py", out)
    text = adapt_owner((tests / "test_upper_0202.c").read_text(encoding="utf8"))
    (out / "early_owner.inc").write_text(text, encoding="utf8", newline="\n")
    run("owner_link", *cc, *staged, tests / "test_early_0203.c", "/Fe:early_owner.exe", *link)
    for mode in ("0", "1", "2"):
        run("owner_" + mode, out / "early_owner.exe", GT6_JOB_EARLY_0203=mode)

    names = ("gt6_work_scheduler", "gt6_vspu_executor", "gt6_vehicle_hub", "gt6_vehicle_trace")
    objects = [name + ".obj" for name in names]
    run("host", *cpp, *staged, "/c", *(src / (name + ".cpp") for name in names), src / "gt6_wave2_0186.cpp")
    run("executor_link", *cpp, tests / "test_executor_0203.cpp", *objects[:2], "/Fe:executor.exe", *link)
    run("executor", out / "executor.exe")

    text = (tests / "test_split_pool_0200.c").read_text(encoding="utf8")
    text = text.replace("GT6_JOB_PREFIX_0200", "GT6_JOB_EARLY_0203").replace("sm_prefix200_stats", "sm_early203_stats")
    text = text.replace('#include "../../src/gt6_img249_0194.h"', '#include "gt6_img249_0194.h"')
    text = text.replace("PREFIX200", "EARLY203").replace("SPLIT_POOL_0200", "EARLY_ORACLE_0203")
    if text.count("int main(void)") != 1:
        raise ValueError("ambiguous real-pool fixture entry")
    (out / "early_oracle.c").write_text(text, encoding="utf8", newline="\n")
    (out / "early_source.inc").write_text(text.replace("int main(void)", "int early_oracle203(void)"),
                                           encoding="utf8", newline="\n")
    run("oracle_link", *cc, *staged, "early_oracle.c", *objects, "gt6_wave2_0186.obj", "/Fe:early_oracle.exe", *link)
    for mode in ("1", "2"):
        for body, unpack in (("1", "1"), ("1", "0"), ("0", "0")):
            run("oracle_" + mode + body + unpack, out / "early_oracle.exe", GT6_JOB_EARLY_0203=mode,
                GT6_JOB_DISPATCH_0203="1", GT6_BODY_0192=body, GT6_IMG249_UNPACK_0194=unpack)
    for label, setting in (("alert_off",{"GT6_JOB_PREWAKE_0203":"0"}),
                           ("dispatch_off",{"GT6_JOB_DISPATCH_0203":"0"})):
        run(label, out / "early_oracle.exe", GT6_JOB_EARLY_0203="1", **setting)
        log = (out / (label+".log")).read_text(encoding="utf8")
        if ("EXACT=1" not in log or (label=="dispatch_off" and "[dispatch203]" in log)
                or (label=="alert_off" and "[dispatch203] alerts=0 joined=0" not in log)):
            raise RuntimeError(label+" did not roll back")
    run("cost_bridge", *cpp, *staged, "/c", tests / "test_early_pool_0203.cpp")
    run("cost_link", *cc, *staged, tests / "test_early_cost_0203.c", *objects,
        "test_early_pool_0203.obj", "/Fe:early_cost.exe", *link)
    run("cost_check", out / "early_cost.exe", "--check")
    (out / "checks_0203.json").write_text(json.dumps(checks), encoding="utf8", newline="\n")
    print(f"CHECKED203 {len(checks)} PASS TIMING_RUNS=0")
    print(f'Optional QTC: "{out / "early_cost.exe"}" --bench')


if __name__ == "__main__":
    main()
