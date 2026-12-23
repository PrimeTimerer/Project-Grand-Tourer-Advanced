"""Isolate the two queue-scan versions from the exact staged PPU source."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT if (ROOT / "gt6_request_0203.h").exists() else ROOT / "src"


def segment(text, a, b):
    start = text.index(a)
    return text[start:text.index(b, start)]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("out", type=Path)
    args = ap.parse_args()
    out = args.out.resolve()
    cc = shutil.which("clang-cl")
    cmake = shutil.which("cmake")
    if not cc or not cmake or out.exists():
        ap.error("use a VS x64 shell and a fresh output directory")
    out.mkdir()
    env = {k:v for k,v in os.environ.items() if not k.startswith(("GT6_", "LLVM_PROFILE"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out))
    steps = []

    def run(name, args, expect=0, **kwargs):
        r = subprocess.run(args, cwd=out, env={**env, **kwargs}, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, timeout=50)
        (out/(name+".log")).write_bytes(r.stdout)
        data = r.stdout.decode("utf8", "replace")
        if r.returncode != expect or ": warning" in data or ": error" in data:
            raise RuntimeError(f"{name} exit={r.returncode} expected={expect}\n{data[-2400:]}")
        steps.append(name)
        print(name, "PASS", data.strip()[-280:], flush=True)
        return data

    ppu = ROOT / "recompiled"
    unit = ppu / "ppu_recomp_033.cpp"
    text = unit.read_text(encoding="utf-8")
    cm = (ROOT / "CMakeLists.txt").read_text(encoding="utf8")
    fn = segment(cm, "function(gt6_stage_request203 ", "# END REQUEST_0203")
    cm = ('cmake_minimum_required(VERSION 3.20)\n' + fn +
          f'gt6_stage_request203("{unit.as_posix()}" "@" ok)\n'
          'if(NOT ok)\n message(FATAL_ERROR "pinned source rejected")\nendif()\n'
          'gt6_stage_request203("mutant.cpp" "invalid.cpp" bad)\n'
          'if(bad OR EXISTS "invalid.cpp")\n message(FATAL_ERROR "mutation")\nendif()\n')
    (out/"sites.cmake").write_text(cm.replace('"@"','"' + (out/"lift.cpp").as_posix() + '"'),encoding="utf8")
    (out/"mutant.cpp").write_text(text.replace("loc_00B329B8:", "loc_changed:", 1),encoding="utf8",newline="\n")
    run("stage", [cmake, "-P", "sites.cmake"])
    staged = (out/"lift.cpp").read_text(encoding="utf8")
    prefix = 'void func_00B32998(ppu_context* ctx) {'
    orig = segment(text, prefix, "\n}") + "\n}"
    new = segment(staged, prefix, "\n}") + "\n}"
    if (hashlib.sha256(orig.encode()).hexdigest() !=
            "4c4a09b3f443a262d00b7e2ecf01470dd3470d7081efed4bc2b47d692dde17d9" or
            new.count("gt6_req_scan203(ctx, _mm)") != 1 or new.count("ppu_stdcx64(") != 1 or
            new.count("gt6_req_note203(") != 2 or new.count("++_retries203") != 1 or
            staged.replace(new, orig).replace('#include "gt6_request_0203.h"\n', '') != text):
        raise RuntimeError("unverified staged change")
    helpers = (segment(text, "#define PPU_MM_SNAP ", "static inline uint32_t ppc_rlwinm(") +
               segment(text, "static inline uint64_t ppc_rotl64(", "static inline uint64_t ppc_rldicr("))
    unit = helpers + '\n__declspec(noinline) ' + orig.replace("func_00B32998(", "old203(")
    unit += '\n__declspec(noinline) ' + new.replace("func_00B32998(", "new203(")
    (out/"pins203.inc").write_text(unit+"\n",encoding="utf8",newline="\n")
    common = [cc, "/TP", "/std:c++17", "/O2", "/W4", "/WX", "/EHsc", "/nologo",
              "/D_CRT_SECURE_NO_WARNINGS", "/I"+str(ppu), "/I"+str(SRC), "/I"+str(out),
              str(Path(__file__).with_name("test_request_0203.cpp"))]
    for name,opts in (("observed",["/DOBSERVE203"]),("cost",[])):
        run(name+"_link", common + opts + ["/Fe:"+name+".exe","/link","/WX","/incremental:no"])
    run("rollback", [out/"observed.exe","--check"], 3, GT6_REQ_SCAN_0203="0")
    run("live", [out/"observed.exe","--check"], GT6_REQ_SCAN_0203="1")
    if "[req203]" in run("default", [out/"observed.exe","--check"]):
        raise RuntimeError("telemetry not opt-in")
    def counters(data):
        return {m[1]: [int(k) for k in re.findall(r"=(\d+)", m[2])]
                for m in re.finditer(r"\[req203\] caller=(\w+) (.*)", data)}
    expected = {tag: [0]*6 for tag in ("008EB19C", "00C2B498")}
    for style in range(11):  # style 11 has an unknown caller and must be absent
        for d in (0,1,2,3,4,5,7,16,31,63,128,511):
            row = expected["008EB19C" if d&1 else "00C2B498"]
            depth = d + (style == 5)
            retries = {4:2, 5:1}.get(style, 0)
            row[(depth>0)+(depth>3)+(depth>15)] += 3
            row[4] += 3*(depth+1+retries)
            row[5] += 3*retries
    for mode in ("0","1"):
        stats = counters(run("stats_"+mode, [out/"observed.exe","--check"], 0 if mode=="1" else 3,
                             GT6_REQ_SCAN_0203=mode, GT6_REQ_STATS_0203="1"))
        if ({k:v[:6] for k,v in stats.items()} != expected or
                sum(v[6] for v in stats.values()) != (214 if mode=="1" else 0)):
            raise RuntimeError(f"incorrect counters: {stats} expected {expected}")
    race = counters(run("race", [out/"cost.exe","--race"], GT6_REQ_SCAN_0203="1",
                        GT6_REQ_STATS_0203="1"))["008EB19C"]
    if race[:4] != [192,576,2304,46080] or race[4]-race[5] != 192*256*257//2:
        raise RuntimeError(f"inconsistent concurrent requests: {race}")
    run("cost_check", [out/"cost.exe","--check"], GT6_REQ_SCAN_0203="1")
    print("REQUEST_0203", len(steps), "PASS TIMING_RUNS=0")


if __name__ == "__main__":
    sys.dont_write_bytecode = True
    main()
