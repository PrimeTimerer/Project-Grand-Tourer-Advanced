"""Compile and verify real executor input cohorts without timing."""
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
    run("cohort_link", *cpp, tests / "test_cohort_0206.cpp", *objects, "/Fe:cohort206.exe", *link)
    run("cohort_check", out / "cohort206.exe")


if __name__ == "__main__":
    main()
