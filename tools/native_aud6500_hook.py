#!/usr/bin/env python3
"""[GT6 0205] Put the call of the native engine-sound voice decode (gt6_native_aud6500.c) at the top of the dispatcher of the
socisynth leaf 0x6500 (SGX audio module gt6_socisynth_04c00).

  native_aud6500_hook.py            apply (idempotent)
  native_aud6500_hook.py --check    read-only: the call is in place, once
  native_aud6500_hook.py --restore  take it out again
  an optional second argument (after the option, or alone) names another spu_recomp.c, for tests on a copy

spu_audio/gt6_socisynth_04c00/spu_recomp.c is generated (tools/lift_audio_module.py); after a new lift or an
--optimize-existing run this again. The lifted clones stay as they are behind the call: gt6_native_aud6500 returns 0
whenever the lifted leaf is to run, 1 after doing the whole call (then the exit 0x6A80, as the lifted leaf ends).
"""
from __future__ import annotations

import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "spu_audio" / "gt6_socisynth_04c00" / "spu_recomp.c"
HEAD = "void gt6_socisynth_04c00_spu_func_00006500(spu_context* ctx) {\n"
DECL = ("/* GT6_NATIVE_AUD6500 ([GT6 0205], gt6_native_aud6500.c, tools/native_aud6500_hook.py) */\n"
        "int gt6_native_aud6500(spu_context* ctx);\n")
CALL = ("    if (gt6_native_aud6500(ctx)) { SPU_DIRECT(ctx, 0x6A80, gt6_socisynth_04c00_spu_func_00006A80); }"
        "   /* GT6_NATIVE_AUD6500 */\n")


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    opt = next((a for a in sys.argv[1:] if a.startswith("--")), "")
    source = Path(args[0]) if args else SOURCE
    text = source.read_text(newline="")
    nl = "\r\n" if "\r\n" in text else "\n"
    head, decl, call = (s.replace("\n", nl) for s in (HEAD, DECL, CALL))
    if text.count(head) != 1:
        print("the 0x6500 dispatcher not found once in", source)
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
