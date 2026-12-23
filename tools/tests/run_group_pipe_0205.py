"""Build the real grouped 0205 fixture with read-only 0204 runner inputs."""
import argparse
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
    parser.add_argument("batch_0204_out", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    prior = args.batch_0204_out.resolve()
    out = args.out.resolve()
    compiler = shutil.which("clang-cl")
    if not compiler or out.exists() or out.is_relative_to(prior):
        parser.error("use an x64 VS shell and a new output directory outside the prior output")
    for name in ("batch_source_0204.inc", "pipeline204.inc", "prefix200.inc"):
        if not (prior / name).is_file():
            parser.error(f"missing 0204 generated input {prior / name}")
    source = (prior / "batch_source_0204.inc").read_text(encoding="utf8")
    for decl in ("unsigned continuations0200;", "uint32_t split_rng0200;"):
        old = "static " + decl
        if source.count(old) != 1:
            parser.error(f"0204 fixture declaration changed: {old}")
        source = source.replace(old, "static SPU_THREAD_LOCAL " + decl)
    out.mkdir()
    (out / "group_pipe_source_0205.inc").write_text(source, encoding="utf8", newline="\n")

    root, src, engine, tests = base.ROOT, base.SRC, base.E, base.H
    inc = [out, prior, src, root, engine / "libs/video", engine / "runtime/spu", base.T, tests]
    inc += [engine / s for s in (
        "include", "runtime", "libs/input", ".", "runtime/ppu", "libs/video/rsx", "libs/sys",
        "libs", "runtime/platform", "runtime/syscalls", "libs/system", "libs/misc", "runtime/memory")]
    common = [compiler, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
              "/clang:-ffp-contract=off", "/D_CRT_SECURE_NO_WARNINGS", *('/I' + str(p) for p in inc),
              "/DGT6_PREFIX_0200_STAGED=1", "/DGT6_LEAD_0201_STAGED=1", "/DGT6_FUSE_0202_STAGED=1",
              "/DGT6_BATCH_0204_STAGED=1"]
    cc = [*common, "/std:c11", "/TC", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS", "/DGT6_PIPE_0204_STAGED=1",
          "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    cpp = [*common, "/std:c++17", "/TP", "/EHsc"]
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("GT6_", "GCM_", "SPU_", "RSX_", "LD_", "PS3_", "LLVM_PROFILE", "VERIFY86"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")

    def run(label, *cmd):
        res = subprocess.run(cmd, cwd=out, env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, timeout=120)
        (out / (label + ".log")).write_bytes(res.stdout)
        msg = res.stdout.decode("utf8", "replace")
        if res.returncode or re.search(r"(?i): (?:fatal )?(?:error|warning)\b", msg):
            raise RuntimeError(f"{label} rc={res.returncode}\n{msg[-4000:]}")
        print(label, "PASS", flush=True)
        return msg

    names = ("gt6_work_scheduler", "gt6_vspu_executor", "gt6_vehicle_hub", "gt6_vehicle_trace")
    run("owner", *cc, "/c", tests / "test_group_pipe_0205.c", "/Fo:owner205.obj")
    run("host", *cpp, "/c", *(src / (n + ".cpp") for n in names), tests / "test_group_pipe_0205.cpp")
    run("link", compiler, "/nologo", "/WX", "owner205.obj", "test_group_pipe_0205.obj",
        *(n + ".obj" for n in names), "/Fe:group_pipe.exe", "/link", "/WX", "/opt:ref", "/incremental:no")
    for name in ("check", "shadow"):
        msg = run(name, out / "group_pipe.exe", "--" + name)
        if msg.count("DIFF=0") != 1:
            raise RuntimeError(f"missing verified comparison in {name}")
        print(next(line for line in msg.splitlines() if line.startswith("PAIR=")))
    print(f'Optional measurement: "{out / "group_pipe.exe"}" --bench-pipe205')


if __name__ == "__main__":
    main()
