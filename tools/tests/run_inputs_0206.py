"""Build the four-owner img249 input batching fixture with read-only 0204 runner inputs."""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
import run_0201 as base
import prepare_lead_0208 as lead


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("batch_0204_out", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--links", type=Path, help="optional retained owner links for identity replay")
    parser.add_argument("--lead208", action="store_true", help="also verify early producer startup")
    parser.add_argument("--graph210", action="store_true", help="replay all sixteen owners in one producer plan")
    args = parser.parse_args()
    if args.graph210 and not (args.lead208 and args.links):
        parser.error("--graph210 needs --lead208 and retained --links")
    prior = args.batch_0204_out.resolve()
    out = args.out.resolve()
    compiler = shutil.which("clang-cl")
    if not compiler or out.exists() or out.is_relative_to(prior):
        parser.error("use an x64 VS shell and a new output directory outside the prior output")
    for name in ("batch_source_0204.inc", "pipeline204.inc", "prefix200.inc"):
        if not (prior / name).is_file():
            parser.error(f"missing 0204 generated input {prior / name}")
    source = (prior / "batch_source_0204.inc").read_text(encoding="utf8")
    for decl in ("unsigned continuations0200;", "uint32_t split_rng0200;"):
        old = "static " + decl
        if source.count(old) != 1:
            parser.error(f"0204 fixture declaration changed: {old}")
        source = source.replace(old, "static SPU_THREAD_LOCAL " + decl)
    out.mkdir()
    (out / "input_source_0206.inc").write_text(source, encoding="utf8", newline="\n")

    root, src, engine, tests = base.ROOT, base.SRC, base.E, base.H
    if args.lead208:
        raw_path = root / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c"
        raw = raw_path.read_text(encoding="utf8")
        previous = (prior / "pipeline204.inc").read_text(encoding="utf8")
        body = lead.fixture(raw, previous)
        if args.graph210:
            body = "#define GT6_PIPE210_GENERATED 1\n" + body
        (out / "pipeline204.inc").write_text(body, encoding="utf8", newline="\n")
        try:
            lead.transform(raw.replace("spu_link(0x61F0)", "spu_link(0x61F4)", 1))
        except ValueError as exc:
            if str(exc) != "unverified img249 image for 0208":
                raise
        else:
            raise ValueError("changed 61D8 image passed 0208 staging")
    inc = [out, prior, src, root, engine / "libs/video", engine / "runtime/spu", base.T, tests]
    inc += [engine / s for s in (
        "include", "runtime", "libs/input", ".", "runtime/ppu", "libs/video/rsx", "libs/sys",
        "libs", "runtime/platform", "runtime/syscalls", "libs/system", "libs/misc", "runtime/memory")]
    common = [compiler, "/nologo", "/O2", "/W4", "/WX", "/Gy", "/Gw", "/arch:AVX2",
              "/clang:-ffp-contract=off", "/D_CRT_SECURE_NO_WARNINGS", *('/I' + str(p) for p in inc),
              "/DGT6_PREFIX_0200_STAGED=1", "/DGT6_LEAD_0201_STAGED=1", "/DGT6_FUSE_0202_STAGED=1",
              "/DGT6_BATCH_0204_STAGED=1"]
    cc = [*common, "/std:c11", "/TC", "/DNDEBUG", "/DSPU_DIRECT_TAILCALLS", "/DGT6_PIPE_0204_STAGED=1",
          "-fno-strict-aliasing", "/clang:-fwrapv", "-msse4.1", "-mavx2", "-mfma", "/DSPU_ASSUME_RZ=1"]
    cpp = [*common, "/std:c++17", "/TP", "/EHsc"]
    env = {k: v for k, v in os.environ.items() if not k.startswith(
        ("GT6_", "GCM_", "SPU_", "RSX_", "LD_", "PS3_", "LLVM_PROFILE", "VERIFY86"))}
    env.update(TEMP=str(out), TMP=str(out), TMPDIR=str(out), PYTHONDONTWRITEBYTECODE="1")

    def run(label, *cmd):
        res = subprocess.run(cmd, cwd=out, env=env, stdout=subprocess.PIPE,
                             stderr=subprocess.STDOUT, timeout=120)
        (out / (label + ".log")).write_bytes(res.stdout)
        msg = res.stdout.decode("utf8", "replace")
        if res.returncode or re.search(r"(?i): (?:fatal )?(?:error|warning)\b", msg):
            raise RuntimeError(f"{label} rc={res.returncode}\n{msg[-4000:]}")
        print(label, "PASS", flush=True)
        return msg

    if args.lead208:
        base.stage(out, lambda *cmd: run("stage208", *cmd))
        staged = (out / "img249.c").read_text(encoding="utf8")
        if staged.count("gt6_pipe208_offer(ctx);") != 1:
            raise ValueError("0208 production site missing")
        run("stage208_syntax", *cc, "/DSPU_CALL_FAST_PATH=1",
            "/I"+str(raw_path.parent), "/Zs", "img249.c")
    names = ("gt6_work_scheduler", "gt6_vspu_executor", "gt6_vehicle_hub", "gt6_vehicle_trace")
    run("owner", *cc, "/c", tests / "test_inputs_0206.c", "/Fo:owner206.obj")
    host = "test_graph_0210" if args.graph210 else "test_inputs_0206"
    run("host", *cpp, "/c", *(src / (n + ".cpp") for n in names), tests / (host + ".cpp"))
    run("link", compiler, "/nologo", "/WX", "owner206.obj", host + ".obj",
        *(n + ".obj" for n in names), "/Fe:inputs_0206.exe", "/link", "/WX", "/opt:ref", "/incremental:no")
    modes=["check", "shadow", "rollback", "check207", "shadow207"]
    if args.lead208:
        modes.extend(("check208", "shadow208", "rollback208"))
    if args.links:
        bins={}
        with args.links.open(encoding="utf-8-sig") as srcfile:
            for line in srcfile:
                r=json.loads(line)
                if not (r["matched"] and r["owner_verified"] and r["producer"]=="spu_img236"):
                    continue
                key=(r["run_id"],r["race_gen"],r["view_gen"],r["present"])
                seq,gen,dma,owner,owner_gen=(r[k] for k in ("submit_seq","j_gen","dma_seq","owner_id","owner_gen"))
                ea=int(r["j_ea"],16)
                if not all((*key,seq,gen,dma,owner,owner_gen,ea)):
                    continue
                batch=bins.setdefault(key,{})
                batch.setdefault(owner,(key[0],seq,gen,dma,*key[1:],owner,owner_gen,ea))
                if len(batch)==16:
                    break
            else:
                raise ValueError("no retained 16-owner bin")
        (out/"keys206.txt").write_text("".join(" ".join(map(str,row))+"\n" for row in batch.values()),
                                       encoding="ascii")
        modes.extend(("keys", "keys207"))
        if args.lead208:
            modes.append("keys208")
    if args.graph210:
        link = ["/link", "/WX", "/opt:ref", "/incremental:no"]
        run("lod_build", *cpp, tests/"test_lod_0210.cpp", src/"gt6_lod_0190.cpp", "/Fe:lod.exe", *link)
        for level in "012":
            env["GT6_ADAPTIVE_LOD_0190"] = level
            run("lod" + level, out/"lod.exe")
        del env["GT6_ADAPTIVE_LOD_0190"]
        run("bridge_build", *cpp, tests/"test_owner_0199.cpp", src/"gt6_lod_0190.cpp",
            "synchronization.lib", "user32.lib", "advapi32.lib", "/Fe:proof.exe", *link)
        env.update(GT6_VH_GRAPH_0210="1", GT6_JOB_PIPE_0204="2", GT6_JOB_COHORT_0207="1",
                   GT6_JOB_INPUT_0206="1", GT6_VH_WORKERS="1")
        proof = run("bridge_proof", out/"proof.exe")
        if "DIRECT=1 FORWARDED=1 NESTED=1 REJECTED=12 LOD=0 TRACE=0 CHAIN=0" not in proof:
            raise RuntimeError("unverified provenance with LOD off")
        if "NO_POOL=1 PROVENANCE=0" not in run("nopool", out / "inputs_0206.exe", "--nopool"):
            raise RuntimeError("no-pool provenance guard missing")
        for name in ("graph", "shadow", "off", "wake"):
            msg = run(name, out / "inputs_0206.exe", "--" + name)
            if "OWNERS=16" not in msg or "DIFF=0" not in msg or "TIMING=0" not in msg:
                raise RuntimeError("incomplete vehicle graph checks")
            print(msg.strip())
        env["GT6_VH_PREBOOK_0210"] = "0"
        late = run("late", out / "inputs_0206.exe", "--graph")
        if "BOOK_0210 PREPARED=0 TRANSFER=0 ABANDON=0" not in late or "DIFF=0" not in late:
            raise RuntimeError("late booking fallback not exercised")
        print(late.strip())
        return
    for name in modes:
        msg = run(name, out / "inputs_0206.exe", "--" + name)
        if name=="keys":
            if "IDENTITY206 KEYS=16 PLANS=4 SYNTHETIC_LS=1 TIMING=0" not in msg:
                raise RuntimeError("identity bridge not reached")
            print("IDENTITY206 KEYS=16 PLANS=4 SYNTHETIC_LS=1 TIMING=0")
        if name.endswith(("207", "208")) and "REJECT207 MISSING=1 STALE_SCOPE=1 NO_PLAN=1 SEAL_CALLS=0" not in msg:
            raise RuntimeError("wide admission guard not reached")
        if name=="keys207" and "IDENTITY207 KEYS=16 PLANS=2 SYNTHETIC_LS=1" not in msg:
            raise RuntimeError("wide retained identity fixture missing")
        if name=="keys208" and "IDENTITY208 KEYS=16 PLANS=2 SYNTHETIC_LS=1" not in msg:
            raise RuntimeError("early retained identity fixture missing")
        expected = 4 if name=="keys" else 6 if name in ("keys207","keys208") else 3 if name.endswith(("207", "208")) else 1
        if msg.count("DIFF=0") != expected:
            raise RuntimeError(f"missing verified comparison in {name}")
        for line in msg.splitlines():
            if line.startswith(("PAIR=", "ARMS207 ", "ARMS208 ", "STARTUP208 ")):
                print(line)
    print(f'Optional measurement: "{out / "inputs_0206.exe"}" --bench-input206')
    print(f'Optional three-way measurement: "{out / "inputs_0206.exe"}" --bench-input207')
    if args.lead208:
        print(f'Optional early lead measurement: "{out / "inputs_0206.exe"}" --bench-input208')
        if args.links:
            print(f'Optional five-owner measurement from OUT: "{out / "inputs_0206.exe"}" --bench-keys208')


if __name__ == "__main__":
    main()
