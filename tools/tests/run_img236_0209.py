"""Build the hash-pinned img236 0209 verifier in a fresh output directory."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
import prepare_img236_0209 as prepare


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--bench", action="store_true", help="also run one bounded QTC screen")
    args = parser.parse_args()
    compiler = shutil.which("clang-cl")
    out = args.out.resolve()
    if not compiler or out.exists():
        parser.error("requires an x64 VS shell and a fresh output directory")
    tests = Path(__file__).resolve().parent
    root = tests.parents[1]
    engine = root / "ps3recomp"
    lift = root / "spu_jobs/jobmod_44ed3fe39dae_e0030/spu_recomp.c"
    raw = lift.read_text(encoding="utf8")
    staged = prepare.transform(raw, True)
    fixture = prepare.transform(raw, False)
    mutated = raw.replace("ctx->gpr[17] = spu_ai(ctx->gpr[17], 16);",
                          "ctx->gpr[17] = spu_ai(ctx->gpr[17], 32);", 1)
    if mutated == raw:
        raise ValueError("missing live 25DE8 mutation test anchor")
    try:
        prepare.transform(mutated, True)
    except ValueError as exc:
        if str(exc) != "img236 lift changed":
            raise
    else:
        raise ValueError("changed image admitted")
    if staged.count("(void)gt6_img236_suffix0209(ctx);") != 1:
        raise ValueError("missing or ambiguous production hook")

    out.mkdir()
    (out / "img236_0185.inc").write_text(fixture, encoding="utf8", newline="\n")
    (out / "staged_img236_0209.c").write_text(staged, encoding="utf8", newline="\n")
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(("GT6_", "SPU_", "LD_", "GCM_", "PS3_", "RSX_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")
    includes = [root, out, lift.parent, engine / "include", engine / "runtime/spu",
                engine / "runtime/platform", engine / "runtime", engine / "libs",
                engine / "libs/input", engine / "libs/video", engine / "libs/video/rsx",
                engine / "runtime/ppu", engine / "runtime/syscalls"]
    cc = [compiler, "/nologo", "/TC", "/std:c11", "/O2", "/W4", "/WX", "/Gy", "/Gw",
          "/GS-", "/DNDEBUG", "/arch:AVX2", "/D_CRT_SECURE_NO_WARNINGS",
          "/DSPU_USE_DISPATCH_MT", "/DSPU_CALL_FAST_PATH", "/DSPU_ASSUME_RZ=1",
          "/DSPU_CTX_TRAMPOLINE=1", "/DSPU_WRCH_INLINE=1",
          "/clang:-ffp-contract=off", "/clang:-fno-strict-aliasing", "/clang:-fwrapv",
          "/clang:-msse4.1", "/clang:-mavx2", "/clang:-mfma",
          *("/I"+str(path) for path in includes)]

    def run(label, *command, timeout=120, **settings):
        result = subprocess.run(command, cwd=out, env={**env, **settings},
                                capture_output=True, timeout=timeout)
        log = result.stdout + result.stderr
        (out / f"{label}.log").write_bytes(log)
        message = log.decode("utf8", errors="replace")
        if result.returncode or re.search(r"(?i): (?:fatal )?(?:warning|error)\b", message):
            raise RuntimeError(f"{label} rc={result.returncode}\n{message[-5000:]}")
        print(label, "PASS", message.rstrip(), flush=True)
        return message

    run("staged_syntax", *cc, "/DSPU_NO_LS_DIAG=1", "/Zs", "staged_img236_0209.c")
    source = tests / "test_img236_0209.c"
    exe = out / "img236_0209.exe"
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    run("compile", *cc, "/DSPU_NO_LS_DIAG=1", source, "/Fe:"+str(exe), *link)
    enabled = run("default", exe)
    disabled = run("rollback", exe, GT6_IMG236_BULK_0209="0")
    if ("COMPOSED=32 SKIPPED=756" not in enabled or "DIFFS=0" not in enabled or
        "COMPOSED=32 SKIPPED=0" not in disabled or "DIFFS=0" not in disabled):
        raise RuntimeError("unexpected copy coverage")
    diag = out / "img236_diag_0209.exe"
    run("compile_diagnostics", *cc, "/DSPU_NO_LS_DIAG=0", source, "/Fe:"+str(diag), *link)
    diagnostics = run("diagnostics", diag)
    if "GUARDS=20 COMPOSED=32 SKIPPED=756" not in diagnostics:
        raise RuntimeError("missing diagnostic gate coverage")
    if args.bench:
        run("screen", exe, "--bench", timeout=10)
    else:
        print(f'Optional measurement: "{exe}" --bench')


if __name__ == "__main__":
    main()
