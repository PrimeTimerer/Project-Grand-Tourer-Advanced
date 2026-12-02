#!/usr/bin/env python3
"""[GT6 0225] The SPU half of AlexHaust's "Disable Steering Wheel Rendering" in the lifted model job (job module 44ed3fe39dae,
loaded from 0x01380000 to LS 0x4000): the patch's word 0x40800003 (`il $3,0`) at 0x0139A6BC = LS 0x1E6BC replaces the
`brsl $0,0x20240` of 0x1E688. Writing that word into guest memory made the module's bytes differ from its lifted code: the
image was rejected at every load and the job branched into unlifted code and ended, so the race never finished loading
(live2 / live4, 2026-12-02). Here the lifted call reads the switch instead: on, r3 = 0 in all four words and the call and
its link register write are skipped, as the patched instruction does; off, the lifted call as generated.

  patch_wheel_spu_hook.py                apply (idempotent)
  patch_wheel_spu_hook.py --check        read-only: the switch is in place, once
  patch_wheel_spu_hook.py --restore      take it out again
  ... --file <spu_recomp.c>              work on another copy of the module source (a test copy outside spu_jobs/)

spu_jobs/jobmod_44ed3fe39dae_e0030/spu_recomp.c is generated (ps3recomp/tools/lift_jobmods.py); after a new lift run this
again. The switch is g_gt6p_hide_wheel of gt6_patch_caves.cpp (GT6_PATCH_HIDE_WHEEL=1, the F2 menu's Hide steering wheel).
"""
from __future__ import annotations

import sys
from pathlib import Path

DEFAULT = Path(__file__).resolve().parents[1] / "spu_jobs" / "jobmod_44ed3fe39dae_e0030" / "spu_recomp.c"
HEAD = "void jobmod_44ed3fe39dae_e0030_spu_func_0001E688(spu_context* ctx) {\n"
DECL = ("/* GT6_PATCH_HIDE_WHEEL ([GT6 0225], gt6_patch_caves.cpp, tools/patch_wheel_spu_hook.py) */\n"
        "extern int g_gt6p_hide_wheel;\n")
CALL = ("        ctx->gpr[0] = spu_link(0x1E6C0); { int32_t _si = (int32_t)ctx->image_id; ctx->host_depth++; "
        "jobmod_44ed3fe39dae_e0030_spu_func_00020240(ctx); spu_drain_call(ctx, 0x1E6C0); ctx->host_depth--; "
        "spu_img_restore(ctx, _si); }\n")
PRE = "        if (g_gt6p_hide_wheel) { ctx->gpr[3] = spu_il(0); } else {   /* GT6_PATCH_HIDE_WHEEL: the patch's il $3,0 at 0x1E6BC */\n"
POST = "        }\n"


def main() -> int:
    args = sys.argv[1:]
    source = DEFAULT
    if "--file" in args:
        i = args.index("--file")
        source = Path(args[i + 1])
        del args[i:i + 2]
    arg = args[0] if args else ""
    text = source.read_text(newline="")
    nl = "\r\n" if "\r\n" in text else "\n"
    head, decl, call, pre, post = (s.replace("\n", nl) for s in (HEAD, DECL, CALL, PRE, POST))
    if text.count(head) != 1:
        print("0x1E688 not found once in", source)
        return 1
    if text.count(call) != 1:
        print("the call of 0x20240 at 0x1E6BC not found once in", source)
        return 1
    applied = (decl + head) in text and (pre + call + post) in text
    if arg == "--check":
        ok = applied and text.count(pre) == 1 and text.count(decl) == 1
        print("in place" if ok else "NOT in place")
        return 0 if ok else 1
    if arg == "--restore":
        if applied:
            text = text.replace(decl + head, head).replace(pre + call + post, call)
            source.write_text(text, newline="")
        print("restored")
        return 0
    if not applied:
        if pre in text or decl in text:
            print("a partial hook is there; --restore first")
            return 1
        text = text.replace(head, decl + head).replace(call, pre + call + post)
        source.write_text(text, newline="")
    print("applied")
    return 0


if __name__ == "__main__":
    sys.exit(main())
