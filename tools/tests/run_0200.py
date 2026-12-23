"""Standalone correctness checks. No game binary and no timed runs."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_0190 import ROOT, SRC, H, E, T, stage


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("out", type=Path)
    ap.add_argument("--only", choices=("bounds", "prefix", "pool", "tag", "halt", "mix"))
    args = ap.parse_args()
    out = args.out.resolve()
    cc = shutil.which("clang-cl")
    if not cc or out.exists():
        ap.error("use a VS x64 shell and an unused directory")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("LD_", "SPU_", "GCM_", "GT6_", "PS3_", "RSX_", "LLVM_PROFILE", "VERIFY86", "MIX_"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")
    inc = [SRC, ROOT, E / "libs/video", E / "runtime/spu", T, H, out] + [E / s for s in (
        "include", "runtime", "libs/input", ".", "runtime/ppu", "libs/video/rsx", "libs/sys",
        "libs", "runtime/platform", "libs/system", "runtime/syscalls", "libs/sync",
        "runtime/spu/tests", "libs/misc", "runtime/memory")]
    common = [cc, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
              "/clang:-ffp-contract=off", "/D_CRT_SECURE_NO_WARNINGS", *("/I" + str(p) for p in inc)]
    cpp = [*common, "/std:c++17", "/TP", "/EHsc"]
    native = [*common, "/std:c11", "/TC", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS",
              "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    staged = "/DGT6_PREFIX_0200_STAGED=1"
    steps = []

    def run(name, *cmd, expect=0, **settings):
        result = subprocess.run(cmd, cwd=out, env={**env, **settings}, timeout=90,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (out / (name + ".log")).write_bytes(result.stdout)
        log = result.stdout.decode("utf-8", "replace")
        if result.returncode != expect or re.search(r"(?i): (?:fatal )?(?:error|warning)\b", log):
            raise RuntimeError(f"{name}: wanted {expect} got {result.returncode}\n{log[:2700]}")
        steps.append(dict(step=name, expected=expect, exit=result.returncode))
        print(name, "PASS", flush=True)
        return log

    if args.only in (None, "mix"):
        video_cc = [x for x in common if x != "/D_CRT_SECURE_NO_WARNINGS"]
        deps = ["rsx_" + k for k in ("dispatch", "vertex_compact", "vp_decompiler",
                                      "fp_decompiler", "texture_layout")]
        libs = ("d3d12 dxgi d3dcompiler dxguid uuid user32 ole32 synchronization "
                "advapi32 gdi32 shlwapi winmm psapi ws2_32 dbghelp").split()
        run("mixed_deps", *video_cc, "/D_CRT_SECURE_NO_WARNINGS=", "/std:c11", "/TC",
            "/c", *(E/"libs/video"/(k+".c") for k in deps))
        run("mixed_paths", *video_cc, "/D_CRT_SECURE_NO_WARNINGS=", "/std:c11", "/TC",
            "/c", T/"test_mix_paths_0200.c")
        run("mixed_link", *native, H/"test_mix_0200.c", "test_mix_paths_0200.obj",
            *(k+".obj" for k in deps), *(k+".lib" for k in libs), "/Fe:mix.exe", *link)
        run("mixed_check", out/"mix.exe", "--check")
    if args.only in (None, "halt"):
        # Only the runtime producer and checked exports survive from the
        # old VM harness. No host executable, original guest or PGO inputs.
        run("writer_ir", *native, "/clang:-S", "/clang:-emit-llvm", H/"test_img224_scope_0200.c",
            "/clang:-o", "/clang:writer.ll")
        ir = (out / "writer.ll").read_bytes()
        keep = rb"(?:init_put199|send_put199|send_scoped200)"
        ir = re.sub(rb"(?m)^define dso_local (?![^\n]*@" + keep + rb"\()", b"define internal ", ir)
        ir = re.sub(rb"(?m)^(@[^ \n]+ = )dso_local (?!dllexport)", rb"\1internal ", ir)
        ir = re.sub(rb"(?m)^(define internal [^\n]+?) comdat(?:\(\$[^)]+\))?", rb"\1", ir)
        ir = re.sub(rb"(?m)^(@[\w.$]+ = internal [^\n]+?), comdat(?:\(\$[^)]+\))?", rb"\1", ir)
        (out/"isolated.ll").write_bytes(ir)
        run("writer_coff", Path(cc).with_name("clang.exe"), "-Werror", "-O2", "-c",
            "isolated.ll", "-o", "writer.obj")
        run("owners", *cpp, "/DOWNER_JOB200", "/DOWNER_BRIDGE199", "/c",
            H/"test_owner_0199.cpp", SRC/"gt6_lod_0190.cpp")
        run("stage_link", *common, "/TC", "/std:c11", "/DSTAGES_BRIDGE200",
            T/"test_halt_stages_0200.c", "writer.obj", "test_owner_0199.obj", "gt6_lod_0190.obj",
            "synchronization.lib", "user32.lib", "advapi32.lib", "/Fe:live.exe", *link)
        analyze = [sys.executable, "-B", T/"analyze_halt_0200.py"]
        run("analyzer", *analyze, "--self-test")
        for label, arg, status, scope in (("off", "scope", "0", "1"),
                                          ("unscoped", "scope", "1", "0"),
                                          ("scoped", "scope", "1", "1"),
                                          ("packet", "weak", "1", "1"),
                                          ("clipped", None, "1", "1")):
            run(label, out/"live.exe", *([arg] if arg else []),
                expect=3 if label in ("off", "unscoped") else 0, GCM_HALT_CHAIN_0199="1",
                GCM_HALT_STAGES_0200=status, GCM_IMG224_SCOPE_0200=scope)
            data = json.loads(run("report_" + label, *analyze, "--log", out/(label+".log")))
            if label == "off":
                good = data["status"] == "unavailable"
            elif label == "clipped":
                good = (data["closed"] == 4104 and data["unresolved"]["qpc_ticks"] == 17 and
                        data["stages"]["kernel"]["qpc_ticks"] == 4097*30)
            else:
                good = (data["groups"]["owner"]["count"] == 0 and data["matched"] == 1 and
                        data["tries"] == 121 and data["scoped224"] == (label == "scoped") and
                        data["gets_in_complete_histories"] == (338 if label == "scoped" else 0) and
                        data["groups"]["job"]["count"] == (label != "unscoped"))
            if not good:
                raise RuntimeError("bad stage accounting " + label)

    if args.only in (None, "tag"):
        lift = ROOT / "spu_jobs/jobmod_a8dec1c06729_e0030/spu_recomp.c"
        run("tag_extract", sys.executable, "-B", H/"prepare_tag_0200.py", lift, out)
        run("tag_compile", *native, H/"test_tag_0200.c", "/Fe:tag.exe", *link)
        run("tag", out/"tag.exe")
        run("tag_screen_build", *native, "/DGT6_TAG_SCREEN200", H/"test_tag_0200.c",
            "/Fe:tag_screen.exe", *link)
    if args.only in (None, "bounds"):
        file = H / "test_xform_bounds_0200.c"
        run("bound_compile", *native, "/DGT6_TEST_BOUNDS200", file, "/Fe:counts.exe", *link)
        run("bound_old", out/"counts.exe", GT6_SM_BOUNDS_0200="0", expect=3)
        run("bound_new", out/"counts.exe", GT6_SM_BOUNDS_0200="1")
        run("production_compile", *native, file, "/Fe:bounds.exe", *link)
        run("bound_default", out/"bounds.exe")

    if args.only in (None, "prefix"):
        file = H / "test_prefix_job_0200.c"
        run("fallback_compile", *native, file, "/Fe:nosplit.exe", *link)
        run("no_split", out/"nosplit.exe", GT6_JOB_PREFIX_0200="1", expect=3)
        run("prefix_compile", *native, staged, file, "/Fe:prefix.exe", *link)
        run("prefix_off", out/"prefix.exe", GT6_JOB_PREFIX_0200="0", expect=3)
        for mode in ("1", "2"):
            run("prefix_" + mode, out/"prefix.exe", GT6_JOB_PREFIX_0200=mode)

    if args.only in (None, "pool"):
        stage(out, lambda *cmd: run("stage", *cmd))
        code = (out / "img249.c").read_text(encoding="utf-8")
        for address, count in (("13220", 3), ("13790", 2)):
            if code.count(f"gt6_job200_ready(ctx, 0x{address}u);") != count:
                raise ValueError("incomplete staging")
        run("extract", sys.executable, "-B", H/"prepare_split_pool_0200.py", out)
        names = ("gt6_work_scheduler", "gt6_vspu_executor", "gt6_wave2_0186",
                 "gt6_vehicle_hub", "gt6_vehicle_trace")
        run("host", *cpp, staged, "/c", *(SRC / (n+".cpp") for n in names))
        run("pool_compile", *native, staged, H/"test_split_pool_0200.c", *(n+".obj" for n in names),
            "/Fe:pool.exe", *link)
        for mode in ("1", "2"):
            for body, unpack in (("1","1"), ("1","0"), ("0","0")):
                run("pool_" + mode + body + unpack, out/"pool.exe", GT6_JOB_PREFIX_0200=mode,
                    GT6_BODY_0192=body, GT6_IMG249_UNPACK_0194=unpack)
    (out/"steps.json").write_text(json.dumps(steps, indent=2), encoding="utf-8")
    print("CHECKED200", len(steps), "PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
