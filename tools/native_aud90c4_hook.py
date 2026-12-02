#!/usr/bin/env python3
"""[GT6 0222] Put the call of the native engine-sound resampler (gt6_native_aud90c4.c) at the top of the dispatcher of the
socisynth leaf 0x90C4 (SGX audio module gt6_socisynth_04c00).

  native_aud90c4_hook.py            apply (idempotent)
  native_aud90c4_hook.py --check    read-only: the call is in place, once
  native_aud90c4_hook.py --restore  take it out again
  an optional second argument (after the option, or alone) names another spu_recomp.c, for tests on a copy

spu_audio/gt6_socisynth_04c00/spu_recomp.c is generated (tools/lift_audio_module.py); after a new lift or an
--optimize-existing run this again. The lifted clones stay as they are behind the call: gt6_native_aud90c4 returns 0
whenever the lifted leaf is to run, 1 after doing the whole call and its tail (then the exit 0xA058), 2 likewise (then 0x9180).
"""
from __future__ import annotations

import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "spu_audio" / "gt6_socisynth_04c00" / "spu_recomp.c"
HEAD = "void gt6_socisynth_04c00_spu_func_000090C4(spu_context* ctx) {\n"
DECL = ("/* GT6_NATIVE_AUD90C4 ([GT6 0222], gt6_native_aud90c4.c, tools/native_aud90c4_hook.py) */\n"
        "int gt6_native_aud90c4(spu_context* ctx);\n")
CALL = ("    { const int a9 = gt6_native_aud90c4(ctx);"
        " if (a9 == 1) { SPU_DIRECT(ctx, 0xA058, gt6_socisynth_04c00_spu_func_0000A058); }"
        " if (a9 == 2) { SPU_DIRECT(ctx, 0x9180, gt6_socisynth_04c00_spu_func_00009180); } }"
        "   /* GT6_NATIVE_AUD90C4 */\n")


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    opt = next((a for a in sys.argv[1:] if a.startswith("--")), "")
    source = Path(args[0]) if args else SOURCE
    text = source.read_text(newline="")
    nl = "\r\n" if "\r\n" in text else "\n"
    head, decl, call = (s.replace("\n", nl) for s in (HEAD, DECL, CALL))
    if text.count(head) != 1:
        print("the 0x90C4 dispatcher not found once in", source)
        return 1
    applied = (decl + head + call) in text
    if opt == "--check":
        ok = applied and text.count(call) == 1
        print("in place" if ok else "NOT in place")
        return 0 if ok else 1
    if opt == "--restore":
        if applied:
            source.write_text(text.replace(decl + head + call, head), newline="")
        print("restored")
        return 0
    if not applied:
        if call in text or decl in text:
            print("a partial hook is there; --restore first")
            return 1
        source.write_text(text.replace(head, decl + head + call), newline="")
    print("applied")
    return 0


if __name__ == "__main__":
    sys.exit(main())
