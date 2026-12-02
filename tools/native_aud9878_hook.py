#!/usr/bin/env python3
"""[GT6 0202] Put the call of the native engine-sound second biquad (gt6_native_aud9878.c) at the top of the dispatcher of the
socisynth leaf 0x9878 (SGX audio module gt6_socisynth_04c00).

  native_aud9878_hook.py            apply (idempotent)
  native_aud9878_hook.py --check    read-only: the call is in place, once
  native_aud9878_hook.py --restore  take it out again

spu_audio/gt6_socisynth_04c00/spu_recomp.c is generated (tools/lift_audio_module.py); after a new lift or an
--optimize-existing run this again. The lifted clones stay as they are behind the call: gt6_native_aud9878 returns 0
whenever the lifted loop is to run, 1 after doing the whole loop (then the exit 0x9918, as the lifted loop ends).
"""
from __future__ import annotations

import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "spu_audio" / "gt6_socisynth_04c00" / "spu_recomp.c"
HEAD = "void gt6_socisynth_04c00_spu_func_00009878(spu_context* ctx) {\n"
DECL = ("/* GT6_NATIVE_AUD9878 ([GT6 0202], gt6_native_aud9878.c, tools/native_aud9878_hook.py) */\n"
        "int gt6_native_aud9878(spu_context* ctx);\n")
CALL = ("    if (gt6_native_aud9878(ctx)) { SPU_DIRECT(ctx, 0x9918, gt6_socisynth_04c00_spu_func_00009918); }"
        "   /* GT6_NATIVE_AUD9878 */\n")


def main() -> int:
    text = SOURCE.read_text(newline="")
    nl = "\r\n" if "\r\n" in text else "\n"
    head, decl, call = (s.replace("\n", nl) for s in (HEAD, DECL, CALL))
    if text.count(head) != 1:
        print("the 0x9878 dispatcher not found once in", SOURCE)
        return 1
    applied = (decl + head + call) in text
    arg = sys.argv[1] if len(sys.argv) > 1 else ""
    if arg == "--check":
        print("in place" if applied and text.count(call) == 1 else "NOT in place")
        return 0 if applied and text.count(call) == 1 else 1
    if arg == "--restore":
        if applied:
            SOURCE.write_text(text.replace(decl + head + call, head), newline="")
        print("restored")
        return 0
    if not applied:
        if call in text or decl in text:
            print("a partial hook is there; --restore first")
            return 1
        SOURCE.write_text(text.replace(head, decl + head + call), newline="")
    print("applied")
    return 0


if __name__ == "__main__":
    sys.exit(main())
