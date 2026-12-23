"""Isolated 0190 source staging and deterministic, non-game checks (VS x64 shell)."""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

sys.dont_write_bytecode = True
from run_0189 import ROOT, T, H, E, prepare189, replace_once


SRC = ROOT / "src" if (ROOT / "src/gt6_lod_0190.cpp").is_file() else ROOT


def stage(out, run):
    spec = (ROOT / "CMakeLists.txt").read_text(encoding="utf8")
    script = spec.split("# BEGIN UPPER188\n")[1].split("# END COPY190")[0]
    for number, ident, stage_name in (
        (249, "9039b3cc346b", "gt6_stage_upper188"),
        (236, "44ed3fe39dae", "gt6_stage_img236_0190"),
    ):
        path = ROOT / "spu_jobs" / f"jobmod_{ident}_e0030" / "spu_recomp.c"
        body = path.read_text(encoding="utf8")
        changed = body.replace("spu_link(0x9B7C);", "spu_link(0x9B78);") if number == 249 else body + "\n"
        if body == changed:
            raise ValueError("guard fixture not distinct")
        (out / f"bad{number}.c").write_text(changed, encoding="utf8", newline="\n")
        script += f"""
{stage_name}("{path.as_posix()}" "img{number}.c" good)
{stage_name}("bad{number}.c" "rejected{number}.c" bad)
if(NOT good OR bad OR EXISTS "rejected{number}.c")
    message(FATAL_ERROR "stage {number} guard failed")
endif()
"""
    (out / "sites.cmake").write_text(script, encoding="utf8", newline="\n")
    run(shutil.which("cmake") or Path(os.environ["ProgramFiles"]) /
        "Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe",
        "-P", "sites.cmake")
    s = (out / "img249.c").read_text(encoding="utf8")
    for hook in ("gt6_lod_link190(ctx);", "gt6_img249_fill_prefix(ctx);",
                 "gt6_job189_enter(ctx);", "gt6_job189_leave(ctx);", "gt6_job189_select(ctx);",
                 "gt6_native_smoothmesh_upper_0188(ctx);"):
        if s.count(hook) != 1:
            raise ValueError(hook)
    start = "jobmod_9039b3cc346b_e0030_spu_func_0000"
    a = s.index("void " + start + "6688(")
    fill = s[a:s.index("\n}", a)+2].replace(start + "6688", "run_fill190")
    fill = fill.replace(start + "66B8", "finish_fill190")
    (out / "img249_fill_0190.inc").write_text(fill + "\n", encoding="utf8")
    s = (out / "img236.c").read_text(encoding="utf8")
    if s.count("gt6_img236_prefix190(ctx,") != 1:
        raise ValueError("copy hook")
    sym = "jobmod_44ed3fe39dae_e0030_spu_func_00025"
    a = s.index("void " + sym + "A00(")
    helpers = s.split("/* GT6_SPU_IMG236_FAST BEGIN helpers */")[1].split("/* GT6_SPU_IMG236_FAST END helpers */")[0]
    code = helpers + f"static void {sym}DA4(spu_context* ctx) {{(void)ctx;}}\n"
    if "gt6_img236_last_0194_on(" in s:
        code = '#include "gt6_img236_0194.h"\n' + code
    code += s[a:s.index("\n}", a)+2] + "\n"
    code += 'static const struct entry entries[]={{"00025A00",' + sym + 'A00,0x25A00u}};\n'
    (out / "img236_0185.inc").write_text(code, encoding="utf8")
    timing = (SRC / "gt6_frame_timing.h").read_text(encoding="utf8")
    start = timing.index('extern "C" void gt6_smooth_lod_clamp(uint32_t ea, int kind)\n{')
    end = timing.index('\nextern "C" void gt6_render_wait_target', start)
    (out / "scene_0190.inc").write_text(timing[start:end], encoding="utf8")
    print("STAGE190 SITES=7 MUTATIONS_REJECTED=2")


def live_source(fix, out):
    src = prepare189(fix, out).read_text(encoding="utf8")
    key = '#include "test_warp_0189.h"'
    src = replace_once(src, key, key + '\n#include "test_pull_0190.h"\n#include "test_state_0190.h"')
    key = "    if(test183(argc,argv))return 0;"
    code = "".join(f'    if(!strcmp(argv[1],"{k}")) {{{k}();return 0;}}\n'
                   for k in ("state190", "sequence190", "warp190", "lodwarp190", "screen190", "admission190", "mix190"))
    src = replace_once(src, key, code + key)
    path = out / "live190.c"
    path.write_text(src, encoding="utf8", newline="\n")
    return path


def build_live(out, fix, previous, cc, flags, run):
    src = live_source(fix, out)
    run(*flags, "/D_CRT_SECURE_NO_WARNINGS=", "/DWAVE2_COUPLED_FIXTURE", "/DLD_189_FIXTURE",
        "/I" + str(fix / "fixtures/fixtures"), "/c", src, "/Folive190.obj")
    objects = [previous / (name + ".obj") for name in (
        "cpu86", "gt6_vehicle_hub", "gt6_work_scheduler", "gt6_vspu_executor",
        "gt6_vehicle_trace", "gt6_wave2_0186", "rsx_vertex_compact189")]
    objects += [fix / ("rsx_" + k + ".obj") for k in
                ("dispatch", "vp_decompiler", "fp_decompiler", "texture_layout")]
    objects += [fix / "fixtures" / x for x in ("idle.obj", "fixtures/put.obj", "fixtures/sample.obj")]
    libs = [x + ".lib" for x in ("d3d12", "dxgi", "d3dcompiler", "dxguid", "uuid", "user32",
                                 "ole32", "synchronization", "advapi32", "gdi32", "shlwapi",
                                 "winmm", "psapi", "ws2_32", "dbghelp")]
    run(cc, "/nologo", "live190.obj", *objects, *libs, "/Fe:live190.exe", "/link",
        "/WX", "/opt:ref", "/incremental:no")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("empty_output", type=Path)
    parser.add_argument("fixtures_0185", type=Path)
    parser.add_argument("fixtures_0189", type=Path)
    args = parser.parse_args()
    out = args.empty_output.resolve()
    out.mkdir(exist_ok=True)
    cc = shutil.which("clang-cl")
    if not cc or any(out.iterdir()):
        parser.error("Use a VS x64 shell and an empty, isolated directory")
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("SPU_", "GT6_", "LD_", "RSX_", "GCM_", "LLVM_PROFILE", "VERIFY86"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1",
               LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1", LD_NO_PSO_LIBRARY="1")

    def run(*cmd, **extra):
        subprocess.run(cmd, cwd=out, env={**env, **extra}, check=True, timeout=100)

    inc = [SRC, ROOT, E / "libs/video", E / "runtime/spu", T, out]
    inc += [E / s for s in ("include", "runtime", "libs/input", ".", "runtime/ppu",
                            "libs/video/rsx", "libs/sys", "libs", "runtime/platform",
                            "libs/system", "runtime/syscalls", "libs/sync", "runtime/spu/tests",
                            "libs/misc", "runtime/memory")]
    flags = [cc, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
             "/clang:-ffp-contract=off", *("/I" + str(p) for p in inc)]
    c = [*flags, "/TC", "/std:c11"]
    native = [*c, "/D_CRT_SECURE_NO_WARNINGS", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS",
              "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma",
              "/DSPU_ASSUME_RZ=1"]
    prod = ["/DSPU_USE_DISPATCH_MT", "/DSPU_CALL_FAST_PATH", "/DSPU_NO_LS_DIAG=1",
            "/DSPU_CTX_TRAMPOLINE=1", "/DSPU_WRCH_INLINE=1", "/GS-"]
    stage(out, run)
    for k, ident in ((249, "9039b3cc346b"), (236, "44ed3fe39dae")):
        run(*native, *prod, "/I" + str(ROOT / "spu_jobs" / f"jobmod_{ident}_e0030"),
            "/Zs", f"img{k}.c")
    for key in ("fill", "img236"):
        run(*native, *(prod if key == "img236" else []), H / f"test_{key}_0190.c",
            f"/Fe:{key}.exe", "/link", "/WX", "/opt:ref")
        run(out / (key + ".exe"))
    run(*flags, "/D_CRT_SECURE_NO_WARNINGS", "/TP", "/std:c++17", "/EHsc",
        SRC / "gt6_lod_0190.cpp", H / "test_lod_0190.cpp", "/Fe:lod190.exe", "/link", "/WX")
    for flag in "012":
        run(out / "lod190.exe", flag, GT6_ADAPTIVE_LOD_0190=flag)
    build_live(out, args.fixtures_0185.resolve(), args.fixtures_0189.resolve(), cc, c, run)
    for key in ("state190", "sequence190", "warp190", "lodwarp190", "data189"):
        run(out / "live190.exe", key)
    run(out / "live190.exe", "warp190", LD_PULL_FAST_0190="0", LD_INDEX_PACK_0190="0",
        LD_SLAB_PREP_0190="0", LD_TEX_BIND_0190="0", LD_VPLAN_CACHE_0187="1")
    print("CORRECTNESS_0190=PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
