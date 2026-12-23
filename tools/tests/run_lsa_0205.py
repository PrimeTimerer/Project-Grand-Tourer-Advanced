"""Strict offline check for 0x4030 LS provenance and actual DMA GET matching."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SRC = ROOT if (ROOT / "gt6_native_smoothmesh.c").is_file() else ROOT / "src"
ENGINE = ROOT / "ps3recomp"


def replace_once(source, old, new):
    if source.count(old) != 1:
        raise RuntimeError(f"expected one source anchor: {old}")
    return source.replace(old, new, 1)


def entry_fixture(out, old):
    native = SRC / "gt6_native_smoothmesh.c"
    label = "old" if old else "new"
    if old:
        text = native.read_text(encoding="utf8")
        start = text.index("void gt6_job189_enter(spu_context* ctx)\n{")
        end = text.index("    if (!ctx || !gt6_job189_mode()", start)
        prior = replace_once(text[start:end], "s_strict_ea205 ? 0u : ctx->gpr[3]._u32[0]);",
                             "ctx->gpr[3]._u32[0]);")
        native = out / "native_old.c"
        native.write_text(text[:start] + prior + text[end:], encoding="utf8", newline="\n")
    upper = (HERE / "test_upper_0188.c").read_text(encoding="utf8")
    upper = replace_once(upper, '#include "../../src/gt6_native_smoothmesh.c"',
                         f'#include "{native.as_posix()}"')
    upper = replace_once(upper, '#include "../../src/gt6_upper_0188.h"',
                         f'#include "{(SRC / "gt6_upper_0188.h").as_posix()}"')
    upper_path = out / f"upper_{label}.inc"
    upper_path.write_text(upper, encoding="utf8", newline="\n")
    job = (HERE / "test_job_0189.c").read_text(encoding="utf8")
    job = replace_once(job, '#include "test_upper_0188.c"', f'#include "{upper_path.as_posix()}"')
    job_path = out / f"job_{label}.inc"
    job_path.write_text(job, encoding="utf8", newline="\n")
    unit = out / f"entry_{label}.c"
    unit.write_text(f'#define LSA_JOB_FIXTURE205 "{job_path.as_posix()}"\n'
                    '#include "test_lsa_0205.c"\n', encoding="utf8", newline="\n")
    return unit


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: run_lsa_0205.py OUT")
    compiler = shutil.which("clang-cl")
    if not compiler or not Path(compiler).with_name("clang.exe").is_file():
        raise SystemExit("Use a VS x64 shell with clang-cl and clang on PATH")
    out = Path(sys.argv[1]).resolve()
    out.mkdir(exist_ok=False)
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("LD_", "GCM_", "RSX_", "SPU_", "PS3_", "GT6_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")

    def run(label, *command, rc=0, marker=None):
        proc = subprocess.run(command, cwd=out, env=env, timeout=120,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (out / f"{label}.log").write_bytes(proc.stdout)
        if proc.returncode != rc or (marker and marker not in proc.stdout):
            raise RuntimeError(f"{label}: exit {proc.returncode}\n"
                               + proc.stdout.decode(errors="replace")[-3500:])
        print(label, "PASS", flush=True)

    inc = [SRC, ROOT, HERE, ENGINE / "tests"] + [ENGINE / part for part in (
        "include", "runtime", "runtime/spu", "runtime/spu/tests", "runtime/ppu", "runtime/platform",
        "runtime/syscalls", "runtime/memory", "libs", "libs/video", "libs/system", "libs/sys", "libs/sync")]
    flags = [compiler, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
             "/D_CRT_SECURE_NO_WARNINGS", "/clang:-ffp-contract=off", *("/I" + str(p) for p in inc)]
    cpp = [*flags, "/TP", "/std:c++17", "/EHsc"]
    native = [*flags, "/TC", "/std:c11", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS",
              "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    # The MFC fixture owns its process globals. Only the real GET bridge
    # delimits that address space from the owner and entry fixture. Same
    # IR isolation scheme as the established MFC 0174 fixture runner.
    run("dma_ir", *flags, "/TC", "/std:c11", "/DLSA_DMA205=1", "/clang:-S", "/clang:-emit-llvm",
        HERE / "test_lsa_0205.c", "/clang:-o", "/clang:dma.ll")
    ir = (out / "dma.ll").read_bytes()
    if not re.search(rb"(?m)^define dso_local [^\n]*@lsa_dma_get205\(", ir):
        raise RuntimeError("missing exported GET bridge")
    ir = re.sub(rb"(?m)^define dso_local (?![^\n]*@lsa_dma_get205\()", b"define internal ", ir)
    ir = re.sub(rb"(?m)^(@[^ \n]+ = )dso_local (?!dllexport)", rb"\1internal ", ir)
    ir = re.sub(rb"(?m)^(define internal [^\n]+?) comdat(?:\(\$[^)]+\))?", rb"\1", ir)
    ir = re.sub(rb"(?m)^(@[\w.$]+ = internal [^\n]+?), comdat(?:\(\$[^)]+\))?", rb"\1", ir)
    (out / "dma_local.ll").write_bytes(ir)
    run("dma_obj", Path(compiler).with_name("clang.exe"), "-O2", "-c", "dma_local.ll", "-o", "dma.obj")
    run("owner", *cpp, "/c", HERE / "test_lsa_0205.cpp", "/Foprovenance.obj")
    run("lod", *cpp, "/c", SRC / "gt6_lod_0190.cpp", "/Folod.obj")
    for old in (False, True):
        label = "old" if old else "new"
        run(f"entry_{label}", *native, "/c", entry_fixture(out, old), f"/Foentry_{label}.obj")
        exe = out / f"lsa_{label}.exe"
        run(f"link_{label}", compiler, "/nologo", f"entry_{label}.obj", "dma.obj", "provenance.obj", "lod.obj",
            "synchronization.lib", f"/Fe:{exe}", "/link", "/WX", "/opt:ref", "/incremental:no")
        run(f"collision_{label}", exe, rc=3 if old else 0,
            marker=(b"FALSE_ENTRY_MATCH=1 OBSERVED_EA=00012000 REAL_GET_MATCH=1 UNRELATED_GET=1 IRQ_SKIPPED=1" if old
                    else b"FALSE_ENTRY_MATCH=0 OBSERVED_EA=00000000 REAL_GET_MATCH=1 UNRELATED_GET=1 IRQ_SKIPPED=1"))
        if not old:
            env["GT6_JOB_ENTRY_EA_0205"] = "0"
            run("collision_rollback", exe, rc=3,
                marker=b"FALSE_ENTRY_MATCH=1 OBSERVED_EA=00012000 REAL_GET_MATCH=1 UNRELATED_GET=1 IRQ_SKIPPED=1")
            del env["GT6_JOB_ENTRY_EA_0205"]
    print("LSA_0205 CHECKED=3 TIMING_RUNS=0")


if __name__ == "__main__":
    main()
