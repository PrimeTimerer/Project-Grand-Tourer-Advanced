#!/usr/bin/env python3
"""[GT6 0204] Put the call of the native engine-sound voice-decode output stage (gt6_native_aud6a80.c) at the top of the
dispatcher of the socisynth leaf 0x6A80 (SGX audio module gt6_socisynth_04c00).

  native_aud6a80_hook.py            apply (idempotent)
  native_aud6a80_hook.py --check    read-only: the call is in place, once
  native_aud6a80_hook.py --restore  take it out again
  an optional second argument (after the option, or alone) names another spu_recomp.c, for tests on a copy

spu_audio/gt6_socisynth_04c00/spu_recomp.c is generated (tools/lift_audio_module.py); after a new lift or an
--optimize-existing run this again. The lifted clones stay as they are behind the call: gt6_native_aud6a80 returns 0
whenever the lifted leaf is to run, 1 after doing the whole call when the lifted leaf would go on at 0x6500 (r67 != 0), 2 when
it would go on at 0x6BE0.
"""
from __future__ import annotations

import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "spu_audio" / "gt6_socisynth_04c00" / "spu_recomp.c"
HEAD = "void gt6_socisynth_04c00_spu_func_00006A80(spu_context* ctx) {\n"
DECL = ("/* GT6_NATIVE_AUD6A80 ([GT6 0204], gt6_native_aud6a80.c, tools/native_aud6a80_hook.py) */\n"
        "int gt6_native_aud6a80(spu_context* ctx);\n")
CALL = ("    { const int e6a80 = gt6_native_aud6a80(ctx);"
        " if (e6a80 == 1) { SPU_DIRECT(ctx, 0x6500, gt6_socisynth_04c00_spu_func_00006500); }"
        " if (e6a80 == 2) { SPU_DIRECT(ctx, 0x6BE0, gt6_socisynth_04c00_spu_func_00006BE0); } }"
        "   /* GT6_NATIVE_AUD6A80 */\n")


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    opt = next((a for a in sys.argv[1:] if a.startswith("--")), "")
    source = Path(args[0]) if args else SOURCE
    text = source.read_text(newline="")
    nl = "\r\n" if "\r\n" in text else "\n"
    head, decl, call = (s.replace("\n", nl) for s in (HEAD, DECL, CALL))
    if text.count(head) != 1:
        print("the 0x6A80 dispatcher not found once in", source)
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
