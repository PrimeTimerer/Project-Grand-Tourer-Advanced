"""Build exact 0203 vs 0204 ready-count checks. No timing runs."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_request_0203 import ROOT, SRC, segment


def function(text, address):
    return segment(text, f"void func_{address}(ppu_context* ctx) {{", "\n}") + "\n}\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    out = args.out.resolve()
    cc, cmake = shutil.which("clang-cl"), shutil.which("cmake")
    if not cc or not cmake or out.exists():
        parser.error("use a VS x64 shell and a fresh output directory")
    out.mkdir()
    env = {key: val for key, val in os.environ.items() if not key.startswith(("GT6_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")
    checks = []

    def run(label, *command, expect=0, **settings):
        result = subprocess.run(command, cwd=out, env={**env, **settings}, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, timeout=70)
        (out / (label + ".log")).write_bytes(result.stdout)
        text = result.stdout.decode("utf8", "replace")
        if result.returncode != expect or re.search(r"(?i): (?:fatal )?(?:warning|error)\b", text):
            raise RuntimeError(f"{label} rc={result.returncode} expected={expect}\n{text[-3000:]}")
        checks.append(label)
        print(label, "PASS", text.strip()[-350:], flush=True)

    tests = Path(__file__).resolve().parent
    ppu = ROOT / "recompiled"
    unit, ready = ppu / "ppu_recomp_033.cpp", ppu / "ppu_recomp_057.cpp"
    staged = out / "lift203.cpp"
    new = out / "lift204.cpp"
    functions = segment((ROOT / "CMakeLists.txt").read_text(encoding="utf8"),
                        "function(gt6_stage_request203 ", "# END REQUEST_0203")
    cm = f'''cmake_minimum_required(VERSION 3.20)
{functions}
include("{(tests / "request_0204.cmake").as_posix()}")
gt6_stage_request203("{unit.as_posix()}" "{staged.as_posix()}" old)
gt6_stage_ready204("{staged.as_posix()}" "{ready.as_posix()}" "{new.as_posix()}" new)
if(NOT old OR NOT new)
    message(FATAL_ERROR "pinned 0203 or 057 source rejected")
endif()
file(READ "{staged.as_posix()}" mutant)
file(WRITE "bad203.cpp" "${{mutant}}\n")
file(READ "{ready.as_posix()}" mutant)
file(WRITE "bad057.cpp" "${{mutant}}\n")
gt6_stage_ready204("bad203.cpp" "{ready.as_posix()}" "reject1.cpp" bad1)
gt6_stage_ready204("{staged.as_posix()}" "bad057.cpp" "reject2.cpp" bad2)
if(bad1 OR bad2 OR EXISTS "reject1.cpp" OR EXISTS "reject2.cpp")
    message(FATAL_ERROR "mutation admitted")
endif()
'''
    (out / "sites.cmake").write_text(cm, encoding="utf8", newline="\n")
    run("stage", cmake, "-P", "sites.cmake")
    old = staged.read_text(encoding="utf8")
    changed = new.read_text(encoding="utf8")
    old_fn, new_fn = function(old, "00B32998"), function(changed, "00B32998")
    if (changed.replace(new_fn, old_fn).replace('#include "gt6_request_0204.h"\n', "") != old or
            new_fn.count("gt6_req_ready204(ctx);") != 1 or new_fn.count("func_00B318F4(ctx);") != 1 or
            new_fn.count("DRAIN_TRAMPOLINE(ctx);") != 1):
        raise ValueError("unexpected ready specialization")

    env_text = segment((tests / "test_request_0203.cpp").read_text(encoding="utf8"),
                       "/* A disposable address space", "void func_00B318F4(")
    hook = "uint32_t rd32_203(const ppu_mm* m,uint64_t ea) {"
    if env_text.count(hook) != 1:
        raise ValueError("ready read observer seam missing")
    env_text = env_text.replace(hook, hook + "\n    read_observe204();")
    (out / "request_env204.inc").write_text(env_text, encoding="utf8", newline="\n")
    helpers = (segment(old, "#define PPU_MM_SNAP ", "static inline uint32_t ppc_rlwinm(") +
               segment(old, "static inline uint64_t ppc_rotl64(", "static inline uint64_t ppc_rldicr("))
    pin = helpers + '\n__declspec(noinline) ' + function(ready.read_text(encoding="utf8"), "00B318F4")
    pin += '''
#include "gt6_request_0204.h"
#ifdef OBSERVE203
static inline void observe_inline204(ppu_context* ctx) { ++inline204; gt6_req_ready204(ctx); }
#define gt6_req_ready204(ctx) observe_inline204(ctx)
#endif
'''
    pin += '\n__declspec(noinline) ' + old_fn.replace("func_00B32998(", "old204(")
    pin += '\n__declspec(noinline) ' + new_fn.replace("func_00B32998(", "new204(")
    (out / "pins204.inc").write_text(pin, encoding="utf8", newline="\n")
    common = [cc, "/TP", "/std:c++17", "/O2", "/W4", "/WX", "/EHsc", "/nologo",
              "/D_CRT_SECURE_NO_WARNINGS", "/I"+str(ppu), "/I"+str(SRC), "/I"+str(out),
              tests / "test_request_0204.cpp"]
    for name, extra in (("observed", ["/DOBSERVE203"]), ("cost", [])):
        run(name + "_link", *common, *extra, "/Fe:" + name + ".exe", "/link", "/WX", "/incremental:no")
    run("off", out / "observed.exe", "--check", expect=3, GT6_REQ_READY_0204="0")
    run("on", out / "observed.exe", "--check", GT6_REQ_READY_0204="1")
    run("default", out / "observed.exe", "--check", expect=3)
    run("race", out / "cost.exe", "--race", GT6_REQ_READY_0204="1")
    run("cost_check", out / "cost.exe", "--check", GT6_REQ_READY_0204="1")
    print(f"REQUEST_0204 {len(checks)} PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
