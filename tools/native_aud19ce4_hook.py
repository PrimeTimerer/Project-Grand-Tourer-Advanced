#!/usr/bin/env python3
"""[GT6 0200] Put the call of the native distortion level loop (gt6_native_aud19ce4.c) right behind the loop label of the
socepdidist loop 0x19CE4 (SGX audio module gt6_socepdidist_18c00).

  native_aud19ce4_hook.py            apply (idempotent)
  native_aud19ce4_hook.py --check    read-only: the call is in place, once
  native_aud19ce4_hook.py --restore  take it out again

spu_audio/gt6_socepdidist_18c00/spu_recomp.c is generated (tools/lift_audio_module.py); after a new lift or an
--optimize-existing run this again. The call is at the top of EVERY iteration (behind loc_00019CE4): gt6_native_aud19ce4
returns 1 after doing the whole rest of the loop (then SPU_RET, as the lifted loop ends) and 0 when the lifted code is to run
the next iteration itself (nothing or only a prefix was done, r12 advanced past it). tools/tests/extract_aud_19ce4.py applies
the same text to its copy of the loop, so the offline test checks the hooked loop as it will be built.
"""
from __future__ import annotations

import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "spu_audio" / "gt6_socepdidist_18c00" / "spu_recomp.c"
HEAD = "void gt6_socepdidist_18c00_spu_func_00019CE4(spu_context* ctx) {\nloc_00019CE4:\n"
DECL = ("/* GT6_NATIVE_AUD19CE4 ([GT6 0200], gt6_native_aud19ce4.c, tools/native_aud19ce4_hook.py) */\n"
        "int gt6_native_aud19ce4(spu_context* ctx);\n")
CALL = "        if (gt6_native_aud19ce4(ctx)) { SPU_RET(ctx); }   /* GT6_NATIVE_AUD19CE4 */\n"


def main() -> int:
    text = SOURCE.read_text(newline="")
    nl = "\r\n" if "\r\n" in text else "\n"
    head, decl, call = (s.replace("\n", nl) for s in (HEAD, DECL, CALL))
    if text.count(head) != 1:
        print("the 0x19CE4 loop head not found once in", SOURCE)
        return 1
    applied = (decl + head + call) in text
    arg = sys.argv[1] if len(sys.argv) > 1 else ""
    if arg == "--check":
        ok = applied and text.count(call) == 1
        print("in place" if ok else "NOT in place")
        return 0 if ok else 1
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
