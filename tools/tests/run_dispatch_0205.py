"""Test the img249 operand dispatch against the lift. Never run timing here."""
from pathlib import Path
import os
import sys
import shutil
import subprocess
from prepare_dispatch_0205 import SITES, entry, fixture205, transform205


def main():
    if len(sys.argv) != 2:
        raise SystemExit("expected a new output directory")
    tests = Path(__file__).resolve().parent
    root = tests.parents[1]
    engine = root / "ps3recomp"
    p = root / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c"
    src = p.read_text(encoding="utf8")
    out = Path(sys.argv[1]).resolve()
    out.mkdir(exist_ok=False)
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("LD_", "SPU_", "GT6_", "GCM_", "RSX_", "PS3_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out))
    for first, last in SITES:
        for spot in (first, last):
            try:
                transform205(src.replace(entry(spot), entry(spot) + "        (void)ctx;\n"))
            except ValueError:
                continue
            raise RuntimeError("changed sequence accepted")
    staged = transform205(src)
    if staged.count("GT6_JOB_DISPATCH_0205") != 1 or entry(0x15AE8) + "#ifdef SPU_DIRECT_TAILCALLS" not in staged:
        raise RuntimeError("unexpected set of deployed sites")
    print("mutations PASS rejected", len(SITES) * 2, "deployed=15B0C")
    (out / "dispatch205.inc").write_text(fixture205(src), encoding="utf8", newline="\n")
    inc = [root, tests, out, engine, engine / "include", engine / "runtime",
           engine / "runtime/spu", engine / "runtime/platform"]
    cmd = [shutil.which("clang-cl"), "/nologo", "/TC", "/std:c11", "/O2", "/W4", "/WX",
           "/Gy", "/Gw", "/arch:AVX2", "/clang:-ffp-contract=off", "/DSPU_DIRECT_TAILCALLS",
           "/D_CRT_SECURE_NO_WARNINGS", "/DNDEBUG", "-fno-strict-aliasing", "/clang:-fwrapv",
           "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1", *("/I" + str(i) for i in inc)]

    def run(name, *args, expect=0, **extra):
        v = subprocess.run(args, cwd=out, env=env | extra, capture_output=True, timeout=30)
        log = v.stdout + v.stderr
        (out / (name + ".log")).write_bytes(log)
        if v.returncode != expect or (expect == 3 and b"mode=0 diffs=0" not in log):
            raise RuntimeError(str(v.returncode) + "\n" + log.decode(errors="replace")[-1700:])
        print(name, "PASS", log.decode(errors="replace").strip())

    for name, settings in (("callback", []), ("dispatch", ["/DSPU_NO_LS_DIAG=1",
                           "/DSPU_CTX_TRAMPOLINE=1", "/DSPU_WRCH_INLINE=1"])):
        run(name + "_build", *cmd, *settings, tests / "test_dispatch_0205.c",
            "/Fe:" + name + ".exe", "/link", "/WX", "/opt:ref", "/incremental:no")
        exe = out / (name + ".exe")
        run(name + "_off", exe, GT6_JOB_DISPATCH_0205="0", expect=3)
        run(name + "_on", exe)


if __name__ == "__main__":
    main()
