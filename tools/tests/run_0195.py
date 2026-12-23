"""Windows standalone 0195 verification. Does not run timing or game code.
Requires an x64 VS shell. Supply fresh 0185 and 0189 standalone fixture paths
for the live-draw checks. --only staging invokes CMake in script mode only.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from run_0190 import ROOT, SRC, H, E, T, replace_once, stage
from run_0191 import build_live
from run_0194 import warp_fixture
from prepare_img224_0195 import SITES, transform


def staged(out, run, flags):
    stage(out, run)
    spec = (ROOT / "CMakeLists.txt").read_text(encoding="utf8")
    script = spec.split("# BEGIN DMA195\n")[1].split("# END DMA195")[0]
    tool = H / "prepare_img224_0195.py"
    sources = {}
    for image, module, first, command, *_ in SITES:
        directory = ROOT / "spu_jobs" / f"jobmod_{module}_e0030"
        source = directory / "spu_recomp.c" if image == 224 else out / f"img{image}.c"
        if not source.is_file():
            raise RuntimeError(f"missing input {source}")
        sources[image] = (directory, source)
        script += (f'\ngt6_stage_dma195("{source.as_posix()}" "args{image}.c" '
                   f'"{tool.as_posix()}" ok{image})\n'
                   f'if(NOT ok{image})\n    message(FATAL_ERROR "stage {image}")\nendif()\n')
        body = source.read_text(encoding="utf8")
        for pc in (first, command):
            label = f"void jobmod_{module}_e0030_spu_func_{pc:08X}(spu_context* ctx) {{\n"
            changed = replace_once(body, label, label + "    (void)ctx;\n")
            try:
                transform(changed, True)
            except ValueError:
                continue
            raise RuntimeError("changed DMA block was accepted")
    (out / "dma.cmake").write_text(script, encoding="utf8", newline="\n")
    run(shutil.which("cmake"), "-DPython3_EXECUTABLE=" + Path(sys.executable).as_posix(),
        "-P", "dma.cmake")
    variants = [()]
    for image, (directory, source) in sources.items():
        path = out / f"args{image}.c"
        actual = path.read_text(encoding="utf8")
        if actual != transform(source.read_text(encoding="utf8"), True):
            raise RuntimeError("stage differs from the verified transform")
        for defines in variants:
            run(*flags, "/I" + str(directory), "/DSPU_USE_DISPATCH_MT", "/DSPU_CALL_FAST_PATH",
                "/DSPU_NO_LS_DIAG=1", "/DSPU_CTX_TRAMPOLINE=1", "/DSPU_WRCH_INLINE=1",
                "/GS-", *defines, "/Zs", path)
    checks = len(sources) * len(variants)
    print(f"STAGE195 SITES=3 MUTATIONS_REJECTED=6 SYNTAX={checks}/{checks}")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("out", type=Path)
    ap.add_argument("--fixtures", nargs=2, type=Path)
    ap.add_argument("--only", choices=("live", "spu", "staging"))
    args = ap.parse_args()
    out = args.out.resolve()
    cc = shutil.which("clang-cl")
    if not cc or out.exists() or (args.only in (None, "live") and not args.fixtures):
        ap.error("requires clang-cl, an unused directory and 0185/0189 fixtures for live")
    out.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("LD_", "SPU_", "GT6_", "GCM_", "RSX_", "PS3_", "VERIFY86", "LLVM_PROFILE", "MIX_"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1",
               LD_WW_SUB="3", LD_GPU_VERTEX_PULL="1", LD_VTX_SLAB="1", LD_NO_PSO_LIBRARY="1")

    def run(*cmd, expect=0, **extra):
        child = subprocess.run(cmd, cwd=out, env={**env, **extra}, timeout=120,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        log = child.stdout.decode("utf-8", errors="replace")
        if log:
            print(log.rstrip(), flush=True)
        if child.returncode != expect or ": warning " in log.lower() or ": error " in log.lower():
            raise RuntimeError(f"expected {expect}, got {child.returncode} at {cmd[0]}")
        return log

    inc = [SRC, ROOT, E / "libs/video", E / "runtime/spu", T, H, out]
    inc += [E / s for s in ("include", "runtime", "libs/input", ".", "runtime/ppu",
                            "libs/video/rsx", "libs/sys", "libs", "runtime/platform",
                            "libs/system", "runtime/syscalls", "libs/sync", "runtime/spu/tests",
                            "libs/misc", "runtime/memory")]
    c = [cc, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2", "/TC", "/std:c11",
         "/clang:-ffp-contract=off", *("/I" + str(p) for p in inc)]
    native = [*c, "/D_CRT_SECURE_NO_WARNINGS", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS",
              "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
    if args.only in ("live", None):
        warp_fixture(out)

        def prepare(*cmd):
            if "/Folive191.obj" in cmd:
                src = Path(cmd[cmd.index("/c") + 1])
                text = src.read_text(encoding="utf8")
                key = '#include "test_warp_0191.h"'
                text = replace_once(text, key, key + "".join(
                    f'\n#include "{name}.h"' for name in (
                        "test_pull_0192", "test_mix_0192", "test_plan_0193",
                        "test_pull_0194", "test_mix_0194", "warp194", "test_tex_0195",
                        "test_index_0195", "test_mirror_0195", "test_warp_0195", "test_mix_0195")))
                key = "    if(test183(argc,argv))return 0;"
                text = replace_once(text, key, "".join(
                    f'    if(!strcmp(argv[1],"{k}")) {{{k}();return 0;}}\n' for k in (
                        "pull192", "dirty192", "zeta192", "screen192", "mix192", "plan193",
                        "screen_plan193", "pull194", "pull_gate194", "pull_micro194", "mix194", "warp194",
                        "tex195", "tex_micro195", "index195", "index_micro195", "gate195", "mirror195",
                        "mirror_micro195", "warp195", "mix195")) + key)
                src.write_text(text, encoding="utf8", newline="\n")
            run(*cmd)

        build_live(out, *(p.resolve() for p in args.fixtures), cc, c, prepare)
        exe = out / "live191.exe"
        run(exe, "gate195", LD_INDEX16_0195="0", expect=3)
        run(exe, "gate195")
        for case in ("index195", "tex195", "mirror195"):
            run(exe, case)
        run(exe, "tex195", LD_TYPED_TEXTURES="0")
        run(exe, "mirror195", LD_MIRROR_INDEX_0195="0")
        for case in ("warp195", "warp194", "warp191", "data189"):
            log = run(exe, case)
            if ("WARP debug=ON errors=0 warnings=0 COM_FINAL_REFS=0" not in log or
                    "PIXEL_DIFFS=0" not in log):
                raise RuntimeError("WARP validation unavailable")
        for case in ("pull194", "plan193", "pull192", "dirty192", "zeta192", "tex191", "slab191"):
            run(exe, case)
    if args.only in ("spu", None):
        run(*native, T / "test_code_range_0195.c", "/Fe:mask.exe", *link)
        run(out / "mask.exe")
        run(out / "mask.exe", SPU_CODE_RANGE_0195="0")
        for image, module, *_ in SITES:
            source = ROOT / "spu_jobs" / f"jobmod_{module}_e0030" / "spu_recomp.c"
            wd = out / str(image)
            wd.mkdir()
            run(sys.executable, "-B", H / "prepare_img224_0195.py", source, wd / "img224_args_0195.inc")
            run(*native, "/I" + str(wd), H / "test_img224_0195.c", f"/Fe:dma{image}.exe", *link)
            for flag in ("0", "1"):
                run(out / f"dma{image}.exe", **{f"GT6_IMG{image}_ARGS_0195": flag})
        lift = ROOT / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c"
        run(sys.executable, "-B", H / "prepare_unpack_0195.py", lift, out)
        run(*native, out / "unpack_0195.c", SRC / "gt6_native_smoothmesh.c",
            H / "pdi_leaf_callbacks.c", "/Fe:lift195.exe", *link)
        for flag in ("0", "1"):
            run(out / "lift195.exe", GT6_SM_WINDOW_0195=flag)
        run(*native, H / "test_sm_window_0195.c", "/Fe:window.exe", *link)
        run(out / "window.exe")
    if args.only in ("staging", None):
        staged(out, run, native)
    print("CHECKED195", args.only or "all", "PASS TIMING_RUNS=0")


if __name__ == "__main__":
    main()
