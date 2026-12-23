"""Compile and verify real executor grouping. Do not run the timing switch."""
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
    parser.add_argument("out", type=Path)
    options = parser.parse_args()
    out = options.out.resolve()
    compiler = shutil.which("clang-cl")
    if out.exists() or not compiler:
        parser.error("use an x64 VS shell and a fresh output directory")
    out.mkdir()
    engine, root, tests, src = base.E, base.ROOT, base.H, base.SRC
    include = [src, root, tests, engine / "include", engine / "libs/video", engine / "runtime/spu"]
    cpp = [compiler, "/nologo", "/O2", "/W4", "/WX", "/std:c++17", "/TP", "/EHsc", "/arch:AVX2",
           "/Gy", "/Gw", "/clang:-ffp-contract=off", "/D_CRT_SECURE_NO_WARNINGS",
           *("/I" + str(path) for path in include)]
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    env = {key: val for key, val in os.environ.items() if not key.startswith(("GT6_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")

    def run(label, *command):
        result = subprocess.run(command, cwd=out, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=100)
        (out / (label + ".log")).write_bytes(result.stdout)
        text = result.stdout.decode("utf8", "replace")
        if result.returncode or re.search(r"(?i): (?:fatal )?(?:warning|error)\b", text):
            raise RuntimeError(f"{label} rc={result.returncode}\n{text[-3000:]}")
        print(label, "PASS", text.strip()[-600:], flush=True)

    run("core", *cpp, "/c", src / "gt6_vspu_executor.cpp", src / "gt6_work_scheduler.cpp")
    objects = ("gt6_vspu_executor.obj", "gt6_work_scheduler.obj")
    run("bridge", *cpp, "/c", "/DGT6_LEAD_0201_STAGED=1", "/DGT6_FUSE_0202_STAGED=1",
        "/DGT6_BATCH_0204_STAGED=1", src / "gt6_wave2_0186.cpp")
    run("group_link", *cpp, tests / "test_group_0205.cpp", *objects, "/Fe:group205.exe", *link)
    run("group_check", out / "group205.exe")
    run("legacy_link", *cpp, tests / "test_executor_0203.cpp", *objects, "/Fe:legacy203.exe", *link)
    run("legacy_check", out / "legacy203.exe")
    print(f'Optional timing: "{out / "group205.exe"}" --bench-205')


if __name__ == "__main__":
    main()
