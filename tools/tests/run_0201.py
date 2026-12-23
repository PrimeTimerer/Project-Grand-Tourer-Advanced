"""Offline 0201 verification in a fresh isolated directory. No timing runs."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_0190 import E, ROOT, H, SRC, T, stage
from prepare_img224_0195 import transform


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--only", choices=("tri", "lead", "pool", "stream", "mix", "route"))
    args = parser.parse_args()
    out = args.out.resolve()
    compiler = shutil.which("clang-cl")
    if out.exists() or not compiler:
        parser.error("use an x64 VS shell and a new directory")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("GT6_", "GCM_", "SPU_", "RSX_", "LD_", "PS3_", "LLVM_PROFILE", "VERIFY86"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")
    inc = [SRC, ROOT, E / "libs/video", E / "runtime/spu", T, H, out] + [E / s for s in (
        "include", "runtime", "libs/input", ".", "runtime/ppu", "libs/video/rsx", "libs/sys",
        "libs", "runtime/platform", "runtime/syscalls", "libs/system", "libs/misc", "runtime/memory")]
    common = [compiler, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
              "/clang:-ffp-contract=off", "/D_CRT_SECURE_NO_WARNINGS", *("/I" + str(p) for p in inc)]
    cc = [*common, "/std:c11", "/TC", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS",
          "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    cpp = [*common, "/std:c++17", "/TP", "/EHsc"]
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    staged = ["/DGT6_PREFIX_0200_STAGED=1", "/DGT6_LEAD_0201_STAGED=1"]
    log = []

    def run(label, *cmd, expect=0, **settings):
        res = subprocess.run(cmd, cwd=out, env={**env, **settings}, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, timeout=100)
        (out / (label + ".log")).write_bytes(res.stdout)
        msg = res.stdout.decode("utf8", "replace")
        if res.returncode != expect or re.search(r"(?i): (?:fatal )?(?:error|warning)\b", msg):
            raise RuntimeError(f"{label} rc={res.returncode} expected={expect}\n{msg[:2200]}")
        log.append([label, res.returncode, expect])
        print(label, "PASS", flush=True)
        return msg

    if args.only in (None, "route"):
        run("route_build", *cpp, "/DGT6_TEST_ROUTE_0201", H/"test_owner_0199.cpp",
            SRC/"gt6_lod_0190.cpp", "synchronization.lib", "user32.lib", "advapi32.lib",
            "/Fe:route.exe", *link)
        for setting in ("0", "1"):
            raw = run("route_"+setting, out/"route.exe", GT6_OWNER_CHAIN_0201=setting)
            row, = [json.loads(line) for line in raw.splitlines() if line.startswith("{")]
            if ("route201" in row) != (setting == "1"):
                raise ValueError("wrong chain switch")
    if args.only in (None, "tri"):
        path = ROOT/"spu_jobs/jobmod_a8dec1c06729_e0030/spu_recomp.c"
        source = transform(path.read_text(encoding="utf8"), True)
        (out/"stage224.c").write_text(source, encoding="utf8", newline="\n")
        run("syntax224", *cc, "/DSPU_CALL_FAST_PATH=1", "/I"+str(path.parent), "/Zs", "stage224.c")
        run("extract224", sys.executable, "-B", H/"prepare_tri_0201.py", out)
        run("tri_build", *cc, H/"test_tri_0201.c", "/Fe:tri.exe", *link)
        run("tri_off", out/"tri.exe", expect=3, GT6_IMG224_TRI_0201="0")
        run("tri_on", out/"tri.exe", GT6_IMG224_TRI_0201="1")
        run("tri_default", out/"tri.exe")
        run("tri_qtc_build", *cc, "/DTRI_QTC201=1", H/"test_tri_0201.c", "/Fe:tri_qtc.exe", *link)
    if args.only in (None, "stream"):
        source = H / "test_xform_stream_0201.c"
        run("stream_build", *cc, source, "/Fe:stream.exe", *link)
        run("stream_off", out/"stream.exe", GT6_SM_STREAM_0201="0", expect=3)
        run("stream_on", out/"stream.exe", GT6_SM_STREAM_0201="1")
        run("stream_qtc_build", *cc, "/DGT6_BENCH_STREAM201", source, "/Fe:stream_qtc.exe", *link)
        run("stream_production", out/"stream_qtc.exe")
    if args.only in (None, "lead"):
        run("lead_build", *cc, *staged, H/"test_lead_0201.c", "/Fe:lead.exe", *link)
        run("lead", out/"lead.exe")
        run("lead_fallback_build", *cc, staged[0], H/"test_lead_0201.c", "/Fe:lead_fallback.exe", *link)
        run("lead_fallback", out/"lead_fallback.exe", expect=3)
    if args.only in (None, "pool"):
        def verify_stage(*cmd):
            cm = out/"sites.cmake"
            data = cm.read_text(encoding="utf8")
            key = 'gt6_stage_upper188("bad249.c"'
            if data.count(key) != 1:
                raise ValueError("CMake stage contract changed")
            data = data.replace(key, 'if(NOT _lead201_ready OR NOT _prefix200_ready)\n'
                                '    message(FATAL_ERROR "missing lead gates")\nendif()\n' + key)
            data += '\nif(_lead201_ready)\n    message(FATAL_ERROR "bad image admitted")\nendif()\n'
            cm.write_text(data, encoding="utf8", newline="\n")
            run("stage", *cmd)
        stage(out, verify_stage)
        image = ROOT/"spu_jobs/jobmod_9039b3cc346b_e0030"
        run("syntax249", *cc, "/DSPU_CALL_FAST_PATH=1", "/I"+str(image), "/Zs", "img249.c")
        run("extract249", sys.executable, "-B", H/"prepare_split_pool_0200.py", out)
        names = ("gt6_work_scheduler", "gt6_vspu_executor", "gt6_wave2_0186",
                 "gt6_vehicle_hub", "gt6_vehicle_trace")
        run("host", *cpp, *staged, "/c", *(SRC / (n+".cpp") for n in names))
        oracle = (H/"test_split_pool_0200.c").read_text(encoding="utf8")
        for year in (200, 201):
            text = oracle
            switch = "GT6_JOB_PREFIX_0200"
            if year == 201:
                text = text.replace(switch, "GT6_JOB_LEAD_0201").replace("sm_prefix200_stats", "sm_lead201_stats")
                text = text.replace("PREFIX200", "LEAD201").replace("SPLIT_POOL_0200", "SPLIT_POOL_0201")
                switch = "GT6_JOB_LEAD_0201"
            text = text.replace('#include "../../src/gt6_img249_0194.h"', '#include "gt6_img249_0194.h"')
            name = f"pool{year}"
            (out/(name+".c")).write_text(text, encoding="utf8", newline="\n")
            run(name+"_link", *cc, *staged, name+".c", *(n+".obj" for n in names), "/Fe:"+name+".exe", *link)
            for mode in ("1", "2"):
                for body, unpack in (("1","1"), ("1","0"), ("0","0")):
                    run(name+"_"+mode+body+unpack, out/(name+".exe"), GT6_BODY_0192=body,
                        GT6_IMG249_UNPACK_0194=unpack, **{switch:mode})
        if text.count("int main(void)") != 1:
            raise ValueError("ambiguous pool entry")
        (out/"pool_cost.inc").write_text(text.replace("int main(void)", "int pool_fixture201(void)"),
                                         encoding="utf8", newline="\n")
        run("lead_cost_link", *cc, *staged, H/"test_lead_cost_0201.c", *(n+".obj" for n in names),
            "/Fe:lead_cost.exe", *link)
        run("lead_cost_check", out/"lead_cost.exe", "--check")
    if args.only in (None, "mix"):
        if args.only == "mix":
            run("extract_for_mix", sys.executable, "-B", H/"prepare_tri_0201.py", out)
        video_cc = [x for x in common if x != "/D_CRT_SECURE_NO_WARNINGS"]
        deps = ["rsx_" + k for k in ("dispatch", "vertex_compact", "vp_decompiler",
                                      "fp_decompiler", "texture_layout")]
        libs = ("d3d12 dxgi d3dcompiler dxguid uuid user32 ole32 synchronization "
                "advapi32 gdi32 shlwapi winmm psapi ws2_32 dbghelp").split()
        run("mix_paths", *video_cc, "/D_CRT_SECURE_NO_WARNINGS=", "/std:c11", "/TC",
            "/c", *(E/"libs/video"/(k+".c") for k in deps), T/"test_mix_paths_0201.c")
        run("mix_link", *cc, H/"test_mix_0201.c", "test_mix_paths_0201.obj",
            *(k+".obj" for k in deps), *(k+".lib" for k in libs), "/Fe:mix.exe", *link)
        run("mix_check", out/"mix.exe", "--check")
    (out/"checks.json").write_text(json.dumps(log), encoding="utf8")
    print("CHECKED201", len(log), "PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
