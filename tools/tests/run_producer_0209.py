"""Build the direct img249 producer differential fixture. Timing is opt-in."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
import prepare_producer_0209 as prepare


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out",type=Path)
    parser.add_argument("--bench",action="store_true",help="also run the bounded QTC screen")
    args=parser.parse_args()
    compiler=shutil.which("clang-cl")
    out=args.out.resolve()
    if not compiler or out.exists():
        parser.error("requires an x64 VS shell and a fresh output directory")
    tests=Path(__file__).resolve().parent
    root=tests.parents[1]
    engine=root/"ps3recomp"
    lift=root/"spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c"
    raw=lift.read_text(encoding="utf8")
    staged=prepare.transform(raw)
    fixture=prepare.fixture(raw)
    if any(staged.count(f"switch (gt6_producer_fuse_{pc}(ctx))")!=1 for pc in ("13080","13598")):
        raise ValueError("missing or duplicate direct producer hook")
    changed=raw.replace("ctx->gpr[51] = spu_ilhu(0x3F00);",
                        "ctx->gpr[51] = spu_ilhu(0x3F01);",1)
    try:
        prepare.transform(changed)
    except ValueError as exc:
        if str(exc)!="unverified img249 image for 0208":
            raise
    else:
        raise ValueError("mutated img249 image admitted")

    out.mkdir()
    (out/"producer0209.inc").write_text(fixture,encoding="utf8",newline="\n")
    (out/"staged249.c").write_text(staged,encoding="utf8",newline="\n")
    env={k:v for k,v in os.environ.items()
         if not k.startswith(("GT6_","SPU_","GCM_","LD_","RSX_","PS3_","LLVM_PROFILE"))}
    env.update(TEMP=str(out),TMP=str(out),TMPDIR=str(out),PYTHONDONTWRITEBYTECODE="1")
    includes=[root,out,lift.parent,engine/"include",engine/"runtime/spu",engine/"runtime/platform",
              engine/"runtime",engine/"libs",engine/"libs/input",engine/"libs/video",
              engine/"libs/video/rsx",engine/"runtime/ppu",engine/"runtime/syscalls"]
    cc=[compiler,"/nologo","/TC","/std:c11","/O2","/W4","/WX","/Gy","/Gw","/DNDEBUG","/arch:AVX2",
        "/D_CRT_SECURE_NO_WARNINGS","/DSPU_DIRECT_TAILCALLS","/DSPU_CALL_FAST_PATH",
        "/DSPU_ASSUME_RZ=1","/DSPU_CTX_TRAMPOLINE=1","/DGT6_PIPE_0204_STAGED=1",
        "/clang:-ffp-contract=off","/clang:-fno-strict-aliasing","/clang:-fwrapv",
        "/clang:-msse4.1","/clang:-mavx2","/clang:-mfma", *("/I"+str(path) for path in includes)]

    def run(label,*command,timeout=120,**settings):
        completed=subprocess.run(command,cwd=out,env={**env,**settings},
                                 capture_output=True,timeout=timeout)
        result=completed.stdout+completed.stderr
        (out/f"{label}.log").write_bytes(result)
        message=result.decode("utf8",errors="replace")
        if completed.returncode or re.search(r"(?i): (?:fatal )?(?:warning|error)\b",message):
            raise RuntimeError(f"{label} rc={completed.returncode}\n{message[-5000:]}")
        print(label,"PASS",message.rstrip(),flush=True)
        return message

    run("stage_syntax",*cc,"/Zs","staged249.c")
    exe=out/"producer_0209.exe"
    run("compile",*cc,tests/"test_producer_0209.c","/Fe:"+str(exe),
        "/link","/WX","/opt:ref","/incremental:no")
    production=run("default",exe)
    enabled=run("both",exe,GT6_PRODUCER_PAIR_0209="1")
    disabled=run("rollback",exe,GT6_PRODUCER_FUSE_0209="0",GT6_PRODUCER_PAIR_0209="1")
    if ("VECTORS=424 REJECTED=32 FUSED=196 GROUPS=7840 DIFFS=0" not in production or
        "VECTORS=424 REJECTED=32 FUSED=392 GROUPS=15680 DIFFS=0" not in enabled or
        "VECTORS=424 REJECTED=32 FUSED=0 GROUPS=0 DIFFS=0" not in disabled):
        raise RuntimeError("missing producer differential coverage")
    if args.bench:
        run("screen",exe,"--bench",timeout=14)
    else:
        print(f'Optional measurement: "{exe}" --bench')


if __name__=="__main__":
    main()
