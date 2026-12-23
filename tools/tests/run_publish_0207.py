"""Apply the production transform to a verified trace033.cpp from run_request_0206.py."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_request_0203 import ROOT, SRC, segment
from run_request_0204 import function


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    source, out = args.source.resolve(), args.out.resolve()
    tests = Path(__file__).resolve().parent
    cc, cmake = shutil.which("clang-cl"), shutil.which("cmake")
    if not cc or not cmake or out.exists() or not source.is_file():
        parser.error("use a VS x64 shell, the 0206 queue and a fresh output directory")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(("GT6_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out))
    checks = []

    def run(label, *command, expected=0, **settings):
        p = subprocess.run(command, cwd=out, env={**env, **settings}, timeout=45,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (out / (label + ".log")).write_bytes(p.stdout)
        text = p.stdout.decode("utf8", "replace")
        if p.returncode != expected or re.search(r"(?i): (?:fatal )?(?:warning|error)\b", text):
            raise RuntimeError(f"{label} rc={p.returncode} expected={expected}\n{text[-1800:]}")
        checks.append(label)
        print(label, "PASS", text.strip()[-205:], flush=True)
        return text

    stage = f'''cmake_minimum_required(VERSION 3.20)
include("{(tests / "publish_0207.cmake").as_posix()}")
gt6_stage_publish207("{source.as_posix()}" "trace033.cpp" ok)
gt6_stage_publish207("trace033.cpp" "repeat.cpp" repeated)
gt6_stage_publish207("mutant.cpp" "mutation.cpp" bad)
if(NOT ok OR repeated OR bad OR EXISTS "repeat.cpp" OR EXISTS "mutation.cpp")
    message(FATAL_ERROR "unverified publish walk")
endif()
'''
    raw = source.read_text(encoding="utf8")
    (out / "mutant.cpp").write_text(raw.replace("loc_00B329BC:", "bad:", 1), encoding="utf8", newline="\n")
    (out / "stage.cmake").write_text(stage, encoding="utf8", newline="\n")
    run("stage", cmake, "-P", "stage.cmake")
    staged = (out / "trace033.cpp").read_text(encoding="utf8")
    old, new = (function(t, "00B32998") for t in (raw, staged))
    for marker in ("ppu_stdcx64(", "trace206.commit(", "PPU_FENCE(", "DRAIN_TRAMPOLINE("):
        if new.count(marker) != 1:
            raise RuntimeError(marker)
    if (new.split("commit207:\n")[1] != old[old.index("        { uint64_t ea = ctx->gpr[9]; int _sc"):]
            or staged.replace(new, old).replace('#include "gt6_publish_0207.h"\n', "") != raw):
        raise RuntimeError("scope drift")

    fixture = (tests / "test_request_0203.cpp").read_text(encoding="utf8")
    context = fixture.split("void func_00B318F4(")[0]
    hook = "uint32_t rd32_203(const ppu_mm* m,uint64_t ea) {"
    context = context.replace(hook, hook + "\n    read_observe204();")
    (out / "request_env204.inc").write_text(context, encoding="utf8", newline="\n")
    extra = (segment(fixture, "static ppu_context seed203(", "static int check203()") +
             segment(fixture, "static int race_check203()", "int main("))
    extra = extra.replace("old203", "old204").replace("new203", "new204")
    # Run both caller classes on *every* depth, including the same free head.
    pick = "style==11?0xdeadbeefu:(depth&1u)?0x8eb19cu:0xc2b498u"
    if extra.count(pick) != 1:
        raise RuntimeError("caller fixture moved")
    extra = "static unsigned caller207;\n" + extra.replace(pick, "style==11?0xdeadbeefu:caller207")
    # Count the distinct register sets only in the differential fixture.
    # The 0203 analytic counts describe the stock lift, not this baseline.
    extra = extra.replace("A_REG_SETS=%llu B_REG_SETS=%llu", "STOCK_SETS=%llu BASE203_SETS=%llu")
    (out / "walk207.inc").write_text(extra, encoding="utf8", newline="\n")
    helpers = (segment(raw, "#define PPU_MM_SNAP ", "static inline uint32_t ppc_rlwinm(") +
               segment(raw, "static inline uint64_t ppc_rotl64(", "static inline uint64_t ppc_rldicr("))
    callee = (ROOT / "recompiled/ppu_recomp_057.cpp").read_text(encoding="utf8")
    code = helpers + '\n__declspec(noinline) ' + function(callee, "00B318F4") + '''
#include "gt6_request_0204.h"
#include "gt6_request_0206.h"
#include "gt6_publish_0207.h"
#ifdef OBSERVE203
static inline int observe207(ppu_context* ctx,const ppu_mm& mm,uint64_t& scans) {
    const auto result=gt6_publish_probe207(ctx,mm,scans);
    trace203.found+=(result==GT6_REQ_CLAIM203);
    return result;
}
#define gt6_publish_probe207(c,m,s) observe207(c,m,s)
#endif
'''
    code += '\n__declspec(noinline) ' + old.replace("func_00B32998(", "old204(")
    code += '''
#ifdef OBSERVE203
static inline void observe_inline204(ppu_context* ctx) { ++inline204; gt6_req_ready204(ctx); }
#define gt6_req_ready204(c) observe_inline204(c)
#endif
'''
    code += '\n__declspec(noinline) ' + new.replace("func_00B32998(", "new204(")
    (out / "pins204.inc").write_text(code, encoding="utf8", newline="\n")
    flags = [cc, "/TP", "/nologo", "/std:c++17", "/O2", "/W4", "/WX", "/EHsc",
             "/D_CRT_SECURE_NO_WARNINGS", "/DNOMINMAX", "/I" + str(ROOT / "recompiled"),
             "/I" + str(SRC), "/I" + str(out), tests / "test_publish_0207.cpp"]
    for name, defs in (("obs", ["/DOBSERVE203"]), ("cost", [])):
        run(name + "_link", *flags, *defs, "/Fe:" + name + ".exe", "/link", "/WX", "/incremental:no")
    for name, opt, expected in (("off", {"GT6_REQ_WALK_0207": "0"}, 3),
                                ("on", {"GT6_REQ_WALK_0207": "1"}, 0),
                                ("bad", {"GT6_REQ_WALK_0207": "long"}, 3),
                                ("legacy_off", {"GT6_REQ_SCAN_0203": "0"}, 3),
                                ("default", {}, 0)):
        result = run(name, out / "obs.exe", "--walk", expected=expected, **opt)
        want = "MODEL=198 AGGREGATE=198" if name=="on" else (
            "MODEL=198 AGGREGATE=0" if name=="default" else "MODEL=0 AGGREGATE=0")
        if want not in result or "CASES=864" not in result or "SLOT_READS=56664" not in result:
            raise RuntimeError("incorrect caller policy or probe count")
    for s in ("0", "1"):
        run("notify" + s, out / "obs.exe", "--check", GT6_REQ_READY_0204=s,
            GT6_REQ_WALK_0207="1", expected=0 if s == "1" else 3)
    result = run("stats", out / "obs.exe", "--walk", GT6_REQ_WALK_0207="1",
                 GT6_REQ_STATS_0203="1", GT6_REQ_TRACE_0206="1")
    if result.count("[req203]") != 2 or "phase=aggregate_cas " not in result or "phase=model_cas " not in result:
        raise RuntimeError("missing original telemetry")
    run("writers", out / "cost.exe", "--writers", GT6_REQ_WALK_0207="1")
    run("ready_race", out / "cost.exe", "--race", GT6_REQ_WALK_0207="1", GT6_REQ_READY_0204="1")
    print("PUBLISH207 CHECKS", len(checks), "TIMING_RUNS=0")


if __name__ == "__main__":
    main()
