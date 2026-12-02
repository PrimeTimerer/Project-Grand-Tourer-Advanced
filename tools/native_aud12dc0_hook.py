#!/usr/bin/env python3
"""[GT6 0199] Put the call of the native sound-filter biquad (gt6_native_aud12dc0.c) at the top of the dispatcher of the
socefilter leaf 0x12DC0 (SGX audio module gt6_socefilter_12c00).

  native_aud12dc0_hook.py            apply (idempotent)
  native_aud12dc0_hook.py --check    read-only: the call is in place, once
  native_aud12dc0_hook.py --restore  take it out again

spu_audio/gt6_socefilter_12c00/spu_recomp.c is generated (tools/lift_audio_module.py); after a new lift or an
--optimize-existing run this again. The lifted clones stay as they are behind the call: gt6_native_aud12dc0 returns 0
whenever the lifted loop is to run, 1 / 2 after doing the whole leaf (then 0x12D40 / 0x12E60, as the lifted leaf ends).
"""
from __future__ import annotations

import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "spu_audio" / "gt6_socefilter_12c00" / "spu_recomp.c"
HEAD = "void gt6_socefilter_12c00_spu_func_00012DC0(spu_context* ctx) {\n"
DECL = ("/* GT6_NATIVE_AUD12DC0 ([GT6 0199], gt6_native_aud12dc0.c, tools/native_aud12dc0_hook.py) */\n"
        "int gt6_native_aud12dc0(spu_context* ctx);\n")
CALL = ("    { const int gt6_n = gt6_native_aud12dc0(ctx);"
        " if (gt6_n == 1) { SPU_DIRECT(ctx, 0x12D40, gt6_socefilter_12c00_spu_func_00012D40); }"
        " if (gt6_n == 2) { SPU_DIRECT(ctx, 0x12E60, gt6_socefilter_12c00_spu_func_00012E60); } }"
        "   /* GT6_NATIVE_AUD12DC0 */\n")


def main() -> int:
    text = SOURCE.read_text(newline="")
    nl = "\r\n" if "\r\n" in text else "\n"
    head, decl, call = (s.replace("\n", nl) for s in (HEAD, DECL, CALL))
    if text.count(head) != 1:
        print("the 0x12DC0 dispatcher not found once in", SOURCE)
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
