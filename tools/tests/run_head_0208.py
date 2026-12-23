"""Apply the production transform to a verified trace033.cpp from run_publish_0207.py."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_request_0203 import ROOT, SRC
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
        parser.error("use a VS x64 shell, the 0207 queue and a fresh output directory")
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
include("{(tests / "head_0208.cmake").as_posix()}")
gt6_stage_head208("{source.as_posix()}" "trace033.cpp" ok)
gt6_stage_head208("trace033.cpp" "repeat.cpp" repeated)
gt6_stage_head208("mutant.cpp" "mutation.cpp" bad)
if(NOT ok OR repeated OR bad OR EXISTS "repeat.cpp" OR EXISTS "mutation.cpp")
    message(FATAL_ERROR "unverified head stage")
endif()
'''
    raw = source.read_text(encoding="utf8")
    (out / "mutant.cpp").write_text(raw.replace("loc_00B329BC:", "bad:", 1), encoding="utf8", newline="\n")
    (out / "stage.cmake").write_text(stage, encoding="utf8", newline="\n")
    run("stage", cmake, "-P", "stage.cmake")
    staged = (out / "trace033.cpp").read_text(encoding="utf8")
    old = function(raw, "00B32998")
    prefix = '#include "gt6_head_0208.h"'
    block = staged[staged.index(prefix):staged.index(function(staged, "00B32998"))] + function(staged, "00B32998")
    if staged.replace(block, old) != raw or block.count("ppu_stdcx64(") != 2 or block.count("PPU_FENCE(") != 2:
        raise RuntimeError("scope or SC drift")
    if old.replace("void func_00B32998(", "static __declspec(noinline) void gt6_queue_legacy208(") not in block:
        raise RuntimeError("rollback drift")
    (out / "head208.inc").write_text(block, encoding="utf8", newline="\n")
    ready = (tests / "test_request_0204.cpp").read_text(encoding="utf8")
    ready = ready.replace('#include "pins204.inc"', '#include "pins204.inc"\n#include "head208.inc"')
    (out / "ready208.inc").write_text(ready.replace("new204(", "func_00B32998(").replace(
        "race_arm204(new204)", "race_arm204(func_00B32998)"), encoding="utf8", newline="\n")
    walk = (source.parent / "walk207.inc").read_text(encoding="utf8").split("static int bench203()")[0]
    (out / "walk208.inc").write_text(walk.replace("new204(", "func_00B32998("), encoding="utf8", newline="\n")
    flags = [cc, "/TP", "/nologo", "/std:c++17", "/O2", "/W4", "/WX", "/EHsc",
             "/D_CRT_SECURE_NO_WARNINGS", "/DNOMINMAX", "/I" + str(ROOT / "recompiled"),
             "/I" + str(SRC), "/I" + str(out), "/I" + str(source.parent), tests / "test_head_0208.cpp"]
    for name, defs in (("obs", ["/DOBSERVE203"]), ("cost", [])):
        run(name + "_link", *flags, *defs, "/Fe:" + name + ".exe", "/link", "/WX", "/incremental:no")
    for name, opt, expected in (("off", {"GT6_REQ_HEAD_0208": "0"}, 3),
                                ("bad", {"GT6_REQ_HEAD_0208": "10"}, 3),
                                ("walk_off", {"GT6_REQ_WALK_0207": "0"}, 3),
                                ("scan_off", {"GT6_REQ_SCAN_0203": "0"}, 3),
                                ("on", {"GT6_REQ_HEAD_0208": "1", "GT6_REQ_WALK_0207": "1"}, 0),
                                ("default", {}, 0)):
        result = run(name, out / "obs.exe", "--walk", expected=expected, **opt)
        if "CASES=864" not in result or "READS=56664" not in result:
            raise RuntimeError("incorrect differential coverage")
    for s in ("0", "1"):
        run("notify" + s, out / "obs.exe", "--check", GT6_REQ_READY_0204=s, expected=0 if s=="1" else 3)
    result = run("stats", out / "obs.exe", "--walk", GT6_REQ_STATS_0203="1", GT6_REQ_TRACE_0206="1")
    if result.count("[req203]") != 2 or "phase=aggregate_cas " not in result or "phase=model_cas " not in result:
        raise RuntimeError("missing telemetry")
    run("receipts", out / "obs.exe", "--receipts", GT6_REQ_TRACE_0206="1", GT6_REQ_ATTR_0208="1")
    run("receipts_legacy", out / "obs.exe", "--receipts", GT6_REQ_TRACE_0206="1",
        GT6_REQ_ATTR_0208="1", GT6_REQ_HEAD_0208="0")
    run("receipts_stock", out / "obs.exe", "--receipts", GT6_REQ_TRACE_0206="1",
        GT6_REQ_ATTR_0208="1", GT6_REQ_SCAN_0203="0")
    run("rotate", out / "cost.exe", "--rotate", GT6_REQ_TRACE_0206="1", GT6_REQ_ATTR_0208="1")
    run("normal", out / "cost.exe", "--walk")
    run("writers", out / "cost.exe", "--writers")
    run("ready_race", out / "cost.exe", "--race", GT6_REQ_READY_0204="1")
    print("HEAD208 CHECKS", len(checks), "TIMING_RUNS=0")


if __name__ == "__main__":
    main()
