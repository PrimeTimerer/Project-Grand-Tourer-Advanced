"""Check opt-in request phase counters and the exact lifted flush boundary."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[2]
TESTS = Path(__file__).resolve().parent


def cmake_function(text, name):
    start = text.index(f"function({name} ")
    end = text.index("\nendfunction()", start) + len("\nendfunction()")
    return text[start:end]


def threshold_block(text):
    end = text.index("\nloc_00C2F800:")
    anchor = "        ctx->gpr[0] = (int64_t)(int32_t)((uint32_t)0x4 << 16);"
    start = text.rindex(anchor, 0, end)
    return text[start:end + len("\nloc_00C2F800:")]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    out = args.out.resolve()
    cc, cmake = shutil.which("clang-cl"), shutil.which("cmake")
    if not cc or not cmake or out.exists():
        parser.error("use a VS x64 shell and a fresh output directory")
    out.mkdir()
    env = {key: value for key, value in os.environ.items()
           if not key.startswith(("GT6_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out))

    def run(label, *command, **settings):
        result = subprocess.run(command, cwd=out, env={**env, **settings},
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=90)
        (out / f"{label}.log").write_bytes(result.stdout)
        output = result.stdout.decode("utf8", "replace")
        if result.returncode or re.search(r"(?i): (?:fatal )?(?:warning|error)\b", output):
            raise RuntimeError(f"{label} rc={result.returncode}\n{output[-3000:]}")
        print(label, "PASS", flush=True)
        return output

    ppu = ROOT / "recompiled"
    top = (ROOT / "CMakeLists.txt").read_text(encoding="utf8")
    definitions = "\n".join(cmake_function(top, name) for name in
                            ("gt6_stage_owner_trace_ppu_0190", "gt6_stage_request203"))
    owner_hashes = {}
    for kind in ("026", "036"):
        match = re.search(rf'"{kind}\|ppu_recomp_{kind}\.cpp\|([a-f0-9]{{64}})"', top)
        if not match:
            raise ValueError(f"missing owner input pin for {kind}")
        owner_hashes[kind] = match[1]
    script = f'''cmake_minimum_required(VERSION 3.20)
{definitions}
include("{(TESTS / "request_0204.cmake").as_posix()}")
include("{(TESTS / "request_0206.cmake").as_posix()}")
gt6_stage_owner_trace_ppu_0190("{ppu.as_posix()}/ppu_recomp_026.cpp" "base026.cpp" "{owner_hashes['026']}" "026" ok026)
gt6_stage_owner_trace_ppu_0190("{ppu.as_posix()}/ppu_recomp_036.cpp" "base036.cpp" "{owner_hashes['036']}" "036" ok036)
gt6_stage_request203("{ppu.as_posix()}/ppu_recomp_033.cpp" "base203.cpp" ok203)
gt6_stage_ready204("base203.cpp" "{ppu.as_posix()}/ppu_recomp_057.cpp" "{out.as_posix()}/base033.cpp" ok033)
if(NOT ok026 OR NOT ok036 OR NOT ok203 OR NOT ok033)
    message(FATAL_ERROR "upstream staging failed")
endif()
foreach(kind IN ITEMS 026 036 033)
    gt6_stage_request206("base${{kind}}.cpp" "trace${{kind}}.cpp" "${{kind}}" pass "{ppu.as_posix()}/ppu_recomp_057.cpp")
    if(NOT pass)
        message(FATAL_ERROR "request staging failed at ${{kind}}")
    endif()
endforeach()
file(READ "base036.cpp" mutant)
string(REPLACE ">> 2) & 1))) goto loc_00C2F800" ">> 1) & 1))) goto loc_00C2F800" mutant "${{mutant}}")
file(WRITE "invalid036.cpp" "${{mutant}}")
gt6_stage_request206("invalid036.cpp" "reject.cpp" "036" accepted)
gt6_stage_request206("trace036.cpp" "repeat.cpp" "036" repeated)
gt6_stage_request206("base036.cpp" "./base036.cpp" "036" same_file)
if(accepted OR repeated OR same_file OR EXISTS "reject.cpp" OR EXISTS "repeat.cpp")
    message(FATAL_ERROR "unexpected staging admission")
endif()
'''
    (out / "verify.cmake").write_text(script, encoding="ascii", newline="\n")
    run("stage", cmake, "-P", "verify.cmake")
    for kind in ("026", "036", "033"):
        source = (out / f"base{kind}.cpp").read_text(encoding="utf8")
        staged = (out / f"trace{kind}.cpp").read_text(encoding="utf8")
        if kind == "026":
            start = staged.index("        trace206.before_counter();")
            end = staged.index("        trace206.after_counter();",start) + len("        trace206.after_counter();")
            call = staged[start:end]
            if call.count("DRAIN_TRAMPOLINE(ctx)") != 1 or call.count("func_00C2E574(ctx)") != 1:
                raise ValueError("unexpected counter call")
            staged = staged[:start] + "        ctx->lr = 0x008EB3F4; func_00C2E574(ctx); DRAIN_TRAMPOLINE(ctx);" + staged[end:]
            staged = staged.replace('#include "gt6_counter_0206.h"\n', "")
        rollback = "".join(line for line in staged.splitlines(keepends=True)
                           if "trace206." not in line and "gt6_request206::" not in line
                           and 'include "gt6_request_0206.h"' not in line)
        if rollback != source:
            raise ValueError(f"unexpected lift changes in {kind}")

    raw = (ppu / "ppu_recomp_036.cpp").read_text(encoding="utf8")
    staged = (out / "trace036.cpp").read_text(encoding="utf8")
    branch = threshold_block(staged)
    if branch != threshold_block(raw):
        raise ValueError("flush boundary changed")
    (out / "threshold206.inc").write_text(branch + "\n", encoding="ascii", newline="\n")
    run("build", cc, "/TP", "/std:c++17", "/O2", "/W4", "/WX", "/EHsc", "/nologo",
        f"/I{ROOT}", f"/I{out}", TESTS / "test_request_0206.cpp",
        "/Fe:test206.exe", "/link", "/WX", "/incremental:no")
    for label, mode in (("default", None), ("rollback", "0"), ("invalid", "10"), ("on", "1")):
        settings = {} if mode is None else {"GT6_REQ_TRACE_0206": mode}
        output = run(label, out / "test206.exe", "on" if mode == "1" else "off", **settings)
        if ("[req206]" in output) != (mode == "1"):
            raise ValueError(f"{label} unexpected diagnostic output")
    raw57=(ppu / "ppu_recomp_057.cpp").read_text(encoding="utf8")
    helper=raw57[raw57.index("static inline uint64_t ppc_rlw64("):raw57.index("static inline uint32_t ppc_rlwinm(")]
    start=raw57.index("void func_00C2E574(ppu_context* ctx) {")
    end=raw57.index("\n}",start)
    (out/"counter206.inc").write_text(helper+"\n__declspec(noinline) "+raw57[start:end+2]+"\n",
                                      encoding="utf8",newline="\n")
    run("counter_build",cc,"/TP","/std:c++17","/O2","/W4","/WX","/EHsc","/nologo",
        "/D_CRT_SECURE_NO_WARNINGS",f"/I{ROOT}",f"/I{ppu}",f"/I{out}",TESTS/"test_counter_0206.cpp",
        "/Fe:counter206.exe","/link","/WX","/incremental:no")
    for mode in ("0","1","11","default"):
        settings={} if mode=="default" else {"GT6_REQ_COUNTER_0206":mode}
        result=run("counter_"+mode,out/"counter206.exe", "1" if mode in ("default","1") else "0",
                   GT6_REQ_TRACE_0206="1",**settings)
        print(next(line for line in result.splitlines() if line.startswith("COUNTER206 ")))
    print("REQUEST_0206 11 PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
