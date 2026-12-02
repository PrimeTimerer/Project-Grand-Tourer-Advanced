#!/usr/bin/env python3
"""[GT6 0217] Put the call of the native distortion matrix-vector loop (gt6_native_auddist19598.c) at the top of the dispatcher of the
socepdidist leaf 0x19598 (SGX audio module gt6_socepdidist_18c00).

  native_auddist19598_hook.py            apply (idempotent)
  native_auddist19598_hook.py --check    read-only: the call is in place, once
  native_auddist19598_hook.py --restore  take it out again
  an optional second argument (after the option, or alone) names another spu_recomp.c, for tests on a copy

spu_audio/gt6_socepdidist_18c00/spu_recomp.c is generated (tools/lift_audio_module.py); after a new lift or an
--optimize-existing run this again. The lifted clones stay as they are behind the call: gt6_native_auddist19598 returns 0
whenever the lifted leaf is to run, 1 after doing the whole call (then the exit 0x195CC, as the lifted leaf ends).
"""
from __future__ import annotations

import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "spu_audio" / "gt6_socepdidist_18c00" / "spu_recomp.c"
HEAD = "void gt6_socepdidist_18c00_spu_func_00019598(spu_context* ctx) {\n"
DECL = ("/* GT6_NATIVE_AUDDIST ([GT6 0217], gt6_native_auddist19598.c, tools/native_auddist19598_hook.py) */\n"
        "int gt6_native_auddist19598(spu_context* ctx);\n")
CALL = ("    if (gt6_native_auddist19598(ctx)) { SPU_DIRECT(ctx, 0x195CC, gt6_socepdidist_18c00_spu_func_000195CC); }"
        "   /* GT6_NATIVE_AUDDIST */\n")


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    opt = next((a for a in sys.argv[1:] if a.startswith("--")), "")
    source = Path(args[0]) if args else SOURCE
    text = source.read_text(newline="")
    nl = "\r\n" if "\r\n" in text else "\n"
    head, decl, call = (s.replace("\n", nl) for s in (HEAD, DECL, CALL))
    if text.count(head) != 1:
        print("the 0x19598 dispatcher not found once in", source)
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
