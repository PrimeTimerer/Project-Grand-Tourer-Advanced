"""Build and verify the bounded img249 0210 fixture without a timing run."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
import prepare_pipe_0210 as prepare


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    compiler = shutil.which("clang-cl")
    out = args.out.resolve()
    if not compiler or out.exists():
        parser.error("requires an x64 VS shell and a fresh output directory")
    tests = Path(__file__).resolve().parent
    root = tests.parents[1]
    engine = root / "ps3recomp"
    lift = root / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c"
    raw = lift.read_text(encoding="utf8")
    staged = prepare.transform(raw)
    block = prepare.prior.lifted(staged, "099D0")
    sites = (prepare.DESCRIPTOR, "gt6_pipe210_offer(ctx);",
             prepare.SETUP, "gt6_pipe208_offer(ctx);")
    locations = [block.index(site) for site in sites]
    if locations != sorted(set(locations)) or any(block.count(site)!=1 for site in sites):
        raise ValueError("unexpected order of img249 producer hooks")
    changed = raw.replace(prepare.DESCRIPTOR, prepare.DESCRIPTOR.replace("0x20", "0x30"), 1)
    if changed == raw:
        raise ValueError("missing mutation anchor")
    try:
        prepare.transform(changed)
    except ValueError as exc:
        if str(exc) != "unverified img249 image for 0208":
            raise
    else:
        raise ValueError("mutated descriptor accepted")

    out.mkdir()
    (out / "pipe0210.inc").write_text(prepare.fixture(raw), encoding="utf8", newline="\n")
    (out / "staged249.c").write_text(staged, encoding="utf8", newline="\n")
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("GT6_", "SPU_", "GCM_", "LD_", "RSX_", "PS3_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1",
               GT6_JOB_LEAD_0208="1", GT6_JOB_PIPE_0204="1")
    includes = [root, out, lift.parent, engine/"include", engine/"runtime/spu",
                engine/"runtime/platform", engine/"runtime", engine/"libs", engine/"libs/input",
                engine/"libs/video", engine/"libs/video/rsx", engine/"runtime/ppu", engine/"runtime/syscalls"]
    cc = [compiler, "/nologo", "/TC", "/std:c11", "/O2", "/W4", "/WX", "/Gy", "/Gw",
          "/DNDEBUG", "/arch:AVX2", "/D_CRT_SECURE_NO_WARNINGS", "/DSPU_DIRECT_TAILCALLS",
          "/DSPU_CALL_FAST_PATH", "/DSPU_ASSUME_RZ=1", "/DSPU_CTX_TRAMPOLINE=1",
          "/DGT6_PIPE_0204_STAGED=1", "/clang:-ffp-contract=off", "/clang:-fno-strict-aliasing",
          "/clang:-fwrapv", "/clang:-msse4.1", "/clang:-mavx2", "/clang:-mfma",
          *("/I"+str(path) for path in includes)]

    def run(label, *command, **settings):
        completed = subprocess.run(command, cwd=out, env={**env, **settings},
                                   capture_output=True, timeout=120)
        raw_log = completed.stdout + completed.stderr
        (out / f"{label}.log").write_bytes(raw_log)
        message = raw_log.decode("utf8", errors="replace")
        if completed.returncode or re.search(r"(?i): (?:fatal )?(?:warning|error)\b", message):
            raise RuntimeError(f"{label} rc={completed.returncode}\n{message[-5000:]}")
        print(label, "PASS", message.rstrip(), flush=True)
        return message

    run("stage_syntax", *cc, "/Zs", "staged249.c")
    path = out/"pipe_0210.exe"
    run("compile", *cc, tests/"test_pipe_0210.c", "/Fe:"+str(path),
        "/link", "/WX", "/opt:ref", "/incremental:no")
    wide = run("wide", path, GT6_JOB_WIDE_0210="1")
    rollback = run("rollback", path, GT6_JOB_WIDE_0210="0")
    counts = "TAKE=272 STALE=204 MISS=102 REJECT=102"
    if ("WIDE=1 CASES=680 SEALED=578 GROUPS=16048 "+counts+" PACKED=170 PITCHED=408" not in wide or
        "WIDE=0 CASES=680 SEALED=578 GROUPS=10608 "+counts+" PACKED=0 PITCHED=0" not in rollback or
        "DIFFS=0" not in wide or "DIFFS=0" not in rollback):
        raise RuntimeError("missing img249 rollback or packet coverage")


if __name__=="__main__":
    main()
