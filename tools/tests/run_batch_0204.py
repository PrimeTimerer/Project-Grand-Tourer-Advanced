"""Build and run standalone 0204 correctness checks. Timing is opt-in on cost.exe."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
import run_0201 as base


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    out = args.out.resolve()
    compiler = shutil.which("clang-cl")
    if out.exists() or not compiler:
        parser.error("use an x64 VS shell and a new output directory")
    out.mkdir()
    root, src, engine, tests = base.ROOT, base.SRC, base.E, base.H
    includes = [src, root, engine / "libs/video", engine / "runtime/spu", base.T, tests, out]
    includes += [engine / name for name in (
        "include", "runtime", "libs/input", ".", "runtime/ppu", "libs/video/rsx", "libs/sys",
        "libs", "runtime/platform", "runtime/syscalls", "libs/system", "libs/misc", "runtime/memory")]
    common = [compiler, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
              "/clang:-ffp-contract=off", "/D_CRT_SECURE_NO_WARNINGS", *("/I" + str(path) for path in includes)]
    cc = [*common, "/std:c11", "/TC", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS", "-fno-strict-aliasing",
          "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    cpp = [*common, "/std:c++17", "/TP", "/EHsc"]
    legacy = ["/DGT6_PREFIX_0200_STAGED=1", "/DGT6_LEAD_0201_STAGED=1", "/DGT6_FUSE_0202_STAGED=1"]
    staged = [*legacy, "/DGT6_BATCH_0204_STAGED=1"]
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    env = {key: value for key, value in os.environ.items() if not key.startswith(
        ("GT6_", "GCM_", "SPU_", "RSX_", "LD_", "PS3_", "LLVM_PROFILE", "VERIFY86"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")
    checks = []

    def run(label, *cmd, expect=0, **settings):
        res = subprocess.run(cmd, cwd=out, env={**env, **settings}, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, timeout=120)
        (out / (label + ".log")).write_bytes(res.stdout)
        msg = res.stdout.decode("utf8", "replace")
        if res.returncode != expect or re.search(r"(?i): (?:fatal )?(?:error|warning)\b", msg):
            raise RuntimeError(f"{label} rc={res.returncode} expected={expect}\n{msg[-4000:]}")
        checks.append(label)
        print(label, "PASS", flush=True)

    base.stage(out, lambda *cmd: run("stage", *cmd))
    source = root / "spu_jobs/jobmod_9039b3cc346b_e0030"
    run("stage_syntax", *cc, "/DSPU_CALL_FAST_PATH=1", "/DGT6_PIPE_0204_STAGED=1",
        "/I" + str(source), "/Zs", "img249.c")
    run("extract", sys.executable, "-B", tests / "prepare_batch_0204.py", out)

    run("owner_legacy_link", *cc, *legacy, tests / "test_upper_0202.c", "/Fe:owner_legacy.exe", *link)
    for mode in ("0", "1", "2"):
        run("owner_legacy_" + mode, out / "owner_legacy.exe", expect=3 if mode == "0" else 0,
            GT6_JOB_FUSE_0202=mode, GT6_JOB_BATCH_0204="1")
    run("owner_link", *cc, *staged, tests / "test_batch_owner_0204.c", "/Fe:batch_owner.exe", *link)
    for mode in ("0", "1", "2"):
        run("owner_" + mode, out / "batch_owner.exe", GT6_JOB_BATCH_0204=mode)

    names = ("gt6_work_scheduler", "gt6_vspu_executor", "gt6_vehicle_hub", "gt6_vehicle_trace")
    objects = [name + ".obj" for name in names]
    bridge = src / "gt6_wave2_0186.cpp"
    run("legacy_bridge", *cpp, *legacy, "/c", bridge, "/Fo:legacy_bridge.obj")
    run("host", *cpp, *staged, "/c", *(src / (name + ".cpp") for name in names), bridge)
    run("executor_legacy_link", *cpp, tests / "test_executor_0203.cpp", *objects[:2], "/Fe:executor.exe", *link)
    run("executor_legacy", out / "executor.exe")
    run("sealed_link", *cpp, tests / "test_sealed_0204.cpp", *objects[:2], "/Fe:sealed.exe", *link)
    run("sealed", out / "sealed.exe")
    run("oracle_link", *cc, *staged, "batch_oracle_0204.c", *objects, "gt6_wave2_0186.obj", "/Fe:oracle.exe", *link)
    for mode in ("1", "2"):
        for body, unpack in (("1", "1"), ("1", "0"), ("0", "0")):
            run("oracle_" + mode + body + unpack, out / "oracle.exe", GT6_JOB_BATCH_0204=mode,
                GT6_BODY_0192=body, GT6_IMG249_UNPACK_0194=unpack)
    run("cost_bridge", *cpp, *staged, "/c", tests / "test_batch_bridge_0204.cpp")
    run("cost_link", *cc, *staged, tests / "test_batch_cost_0204.c", *objects,
        "test_batch_bridge_0204.obj", "/Fe:cost.exe", *link)
    run("cost_check", out / "cost.exe", "--check")
    run("pipe_link", *cc, *staged, "/DGT6_PIPE_0204_STAGED=1", tests / "test_pipeline_0204.c",
        *objects, "test_batch_bridge_0204.obj", "/Fe:pipe.exe", *link)
    run("pipe_vectors", out / "pipe.exe", "--vectors")
    run("body_default", out / "pipe.exe", "--local")
    run("body_off", out / "pipe.exe", "--local", expect=3, GT6_BODY_LOCAL_0204="0")
    run("pipe_check", out / "pipe.exe", "--check")
    run("pipe_shadow", out / "pipe.exe", "--shadow")
    run("pipe_standby_off", out / "pipe.exe", "--check", GT6_JOB_STANDBY_0204="0")
    if "INTERVALS=0 ARRIVALS=0 ACTIVE=0" not in (out / "pipe_standby_off.log").read_text():
        raise RuntimeError("standby rollback was not effective")
    run("trace204", sys.executable, "-B", tests / "analyze_0204.py", "--check", out)
    (out / "checks_batch_0204.json").write_text(json.dumps(checks), encoding="utf8", newline="\n")
    print(f"CHECKED_BATCH_0204 {len(checks)} PASS TIMING_RUNS=0")
    print(f'Optional measurement: "{out / "cost.exe"}" --bench')


if __name__ == "__main__":
    main()
