"""Verify the pinned request allocator specialization in an isolated fixture."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[2]
TESTS = Path(__file__).resolve().parent


def body(source, head):
    start = source.index(head)
    end = source.index("\n}", start) + 2
    return source[start:end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace036", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--bench", action="store_true")
    options = parser.parse_args()
    trace = options.trace036.resolve()
    trace026 = trace.with_name("trace026.cpp")
    out = options.out.resolve()
    compiler, cmake = shutil.which("clang-cl"), shutil.which("cmake")
    if out.exists() or not compiler or not cmake or not trace026.is_file():
        parser.error("use an x64 VS shell, adjacent trace026/036 inputs, and a fresh output directory")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(("GT6_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out))

    def run(label, *command, **settings):
        result = subprocess.run(command, cwd=out, env={**env, **settings},
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
        (out / f"{label}.log").write_bytes(result.stdout)
        output = result.stdout.decode("utf8", "replace")
        if result.returncode or re.search(r"(?i): (?:fatal )?(?:warning|error)\b", output):
            raise RuntimeError(f"{label} rc={result.returncode}\n{output[-3000:]}")
        print(label, "PASS", output.strip(), flush=True)

    raw058 = ROOT / "recompiled/ppu_recomp_058.cpp"
    stages = {"026": trace026, "036": trace}
    reject = (out / "wrong036.cpp").as_posix()
    script = f'''cmake_minimum_required(VERSION 3.20)
include("{(TESTS / 'arena_0207.cmake').as_posix()}")
file(READ "{trace.as_posix()}" source)
file(WRITE "{reject}" "${{source}}\n// pin mutation")
gt6_stage_arena207("{reject}" "{raw058.as_posix()}" "reject.cpp" accepted)
gt6_stage_arena207("{trace.as_posix()}" "{raw058.as_posix()}" "{trace.as_posix()}" same)
if(accepted OR same OR EXISTS "reject.cpp")
    message(FATAL_ERROR "arena input pin failed")
endif()
'''
    for kind, path in stages.items():
        script += f'''gt6_stage_arena207("{path.as_posix()}" "{raw058.as_posix()}" "arena{kind}.cpp" ok)
if(NOT ok)
    message(FATAL_ERROR "arena staging failed at {kind}")
endif()
'''
    (out / "stage.cmake").write_text(script, encoding="utf8", newline="\n")
    run("stage", cmake, "-P", "stage.cmake")
    call_sites = (("008EB220",), ("00C2E6A0", "00C2F848", "00C2F89C", "00C2FB8C"))
    generated = []
    imports = []
    for (kind, path), sites in zip(stages.items(), call_sites, strict=True):
        pre = path.read_text(encoding="utf8")
        post = (out / f"arena{kind}.cpp").read_text(encoding="utf8")
        start = post.index('#include "gt6_arena_0207.h"')
        end = post.index("\nstatic inline int64_t ppc_sraw", start)
        imports.append(post[start:end])
        restored = post[:start] + post[end + 1:]
        for lr in sites:
            staged = f"""        ctx->lr = 0x{lr};
        if (gt6_arena207::enabled()) gt6_arena207::arena(ctx);
        else func_00C44AAC(ctx);
        DRAIN_TRAMPOLINE(ctx);"""
            if restored.count(staged) != 1:
                raise ValueError(f"missing specialized call at {lr}")
            restored = restored.replace(staged, f"        ctx->lr = 0x{lr}; func_00C44AAC(ctx); DRAIN_TRAMPOLINE(ctx);")
            generated.append(f"static void site_{lr}(ppu_context* ctx) {{\n{staged}\n}}")
        if restored != pre:
            raise ValueError(f"unrelated source changed in {kind}")
    if imports[0] != imports[1]:
        raise ValueError("staged allocator implementation differs across callers")

    text036 = trace.read_text(encoding="utf8")
    text058 = raw058.read_text(encoding="utf8")
    helpers = [body(text036, f"static inline uint64_t ppc_{name}(")
               for name in ("rlw64", "rotl64", "mask64", "rldicl", "rldimi")]
    original = [body(source, f"void func_{name}(ppu_context* ctx)")
                for source, name in ((text036, "00C44AAC"), (text036, "00C44F2C"), (text058, "00C44E0C"))]
    (out / "fixture207.inc").write_text("\n".join([*helpers, *original, imports[0], *generated]),
                                        encoding="ascii", newline="\n")
    run("build", compiler, "/nologo", "/O2", "/W4", "/WX", "/std:c++17", "/EHsc",
        f"/I{ROOT}", f"/I{ROOT / 'recompiled'}", f"/I{out}", TESTS / "test_arena_0207.cpp",
        "/Fe:arena207.exe", "/link", "/WX", "/incremental:no")
    if options.bench:
        run("bench", out / "arena207.exe", "--bench", GT6_REQ_ARENA_0207="1")
    else:
        for label, mode in (("default", ""), ("rollback", "0"), ("invalid", "11"), ("on", "1")):
            run(label, out / "arena207.exe", "1" if mode == "1" else "0", GT6_REQ_ARENA_0207=mode)


if __name__ == "__main__":
    main()
