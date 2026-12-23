"""Build only. Use a fresh output and the verified head, publish and WARP fixtures."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess

QUEUE = r'''
#include "test_head_0208.cpp"
extern "C" __declspec(dllexport) unsigned queue_work208(unsigned arm,unsigned depth,unsigned calls)
{
    REQUIRE203(arm<=1u && depth<=127u && calls==256u && gt6_head_mode208==1u);
    const Run203 run=arm ? func_00B32998 : new204;
    actual_head203=head203;
    put32(head203,rows203);
    for (unsigned i=0;i<depth;++i) put64(rows203+8u*i,i+7u);
    auto ctx=seed203(0,0x12345678u,0x8eb19cu);
    current203=&ctx;
    trace203={};
    unsigned n=0;
    for (unsigned i=0;i<calls;++i) {
        put64(rows203+8u*depth,0);
        ctx.gpr[3]=head203;
        ctx.gpr[5]=0;
        run(&ctx);
        n+=(unsigned)ctx.gpr[3];
    }
    current203=nullptr;
    REQUIRE203(trace203.cas==calls && read64(rows203+8u*depth)==0x12345678u);
    return n;
}
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    for name in ("head","publish","warp","out"):
        ap.add_argument(name,type=Path)
    a = ap.parse_args()
    here = Path(__file__).resolve().parent
    root = here.parents[1]
    src = root if (root/"gt6_head_0208.h").exists() else root/"src"
    engine = root/"ps3recomp"
    w = a.warp.resolve(strict=True)
    out = a.out.resolve()
    cc = shutil.which("clang-cl")
    if not cc or out.exists():
        ap.error("fresh directory and an x64 VS environment required")
    out.mkdir()
    env = {k:v for k,v in os.environ.items() if not k.startswith(("GT6_","LD_","LLVM_PROFILE"))}
    env.update(TMP=str(out),TEMP=str(out),TMPDIR=str(out))
    command = [cc,"/nologo","/O2","/W4","/WX","/Gy","/Gw","/D_CRT_SECURE_NO_WARNINGS="]
    link = ["/link","/WX","/opt:ref","/incremental:no"]

    def build(name,flags,includes):
        q = subprocess.run(command+["/I"+str(f) for f in includes]+flags+link, cwd=out,env=env,
                           timeout=90,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        (out/(name+".log")).write_bytes(q.stdout)
        if q.returncode or re.search(rb"(?im): (?:fatal )?(?:error|warning)\b",q.stdout):
            raise RuntimeError(q.stdout.decode("utf8","replace")[-1400:])
        print(name,"PASS",flush=True)

    (out/"queue.cpp").write_text(QUEUE,encoding="ascii")
    build("queue",["/LD","/TP","/std:c++17","/EHsc","/DNOMINMAX","queue.cpp","/Fe:queue208.dll"],
          [here,src,root/"recompiled",a.head.resolve(strict=True),a.publish.resolve(strict=True)])
    source = (w/"pull201_driver.c").read_text(encoding="ascii")
    original = (engine/"tests/test_pull_wide_0208.h").read_text(encoding="ascii")
    if original.count("if (measure) cost208(pso);") != 1 or source.count('#include "test_pull_wide_0208.h"') != 1:
        raise ValueError("fixture moved")
    original = original.replace("static int test_pull_wide_0208(int measure)",
        '#include "test_pair_0208.h"\nstatic int test_pull_wide_0208(int measure)')
    original = original.replace("if (measure) cost208(pso);","if (measure) coupled208(pso);\n    (void)&cost208;")
    source = source.replace('#include "test_pull_wide_0208.h"',original).replace('"cost208"','"coupled208"')
    (out/"coupled.c").write_text(source,encoding="ascii")
    inc = [here,engine/"tests"]+[engine/x for x in ("libs/video","runtime/spu","include","runtime",
        "libs/input",".","runtime/ppu","libs/video/rsx","libs/sys","libs","runtime/platform","libs/system",
        "runtime/syscalls","libs/sync","runtime/spu/tests","libs/misc","runtime/memory")]
    dependencies = [w/("rsx_"+k+".obj") for k in
                    ("dispatch","vertex_compact","vp_decompiler","fp_decompiler","texture_layout")]
    libs = "d3d12 dxgi d3dcompiler dxguid uuid user32 ole32 synchronization advapi32 gdi32 shlwapi winmm psapi ws2_32 dbghelp"
    build("pair",["/TC","/std:c11","/arch:AVX2","/clang:-ffp-contract=off","coupled.c",
                  "queue208.lib",*dependencies,*(k+".lib" for k in libs.split()),"/Fe:pair208.exe"],inc)
    print("BUILT208 TIMING_RUNS=0. Optional single run in OUT with LD_GPU_VERTEX_PULL=1 LD_NO_PSO_LIBRARY=1: pair208.exe coupled208")


if __name__ == "__main__":
    main()
