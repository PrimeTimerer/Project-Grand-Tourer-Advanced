#!/usr/bin/env python3
"""[GT6 0203] Put the call of the native equaliser block loop (gt6_native_audeq5670.c) right behind the loop label of the
socepdideq loop in both load variants: 0x5670 in gt6_socepdideq_04c00 and its twin 0x1CE70 in gt6_socepdideq_1c400.

  native_audeq5670_hook.py            apply (idempotent)
  native_audeq5670_hook.py --check    read-only: the call is in place, once, in both modules
  native_audeq5670_hook.py --restore  take it out again

The call is at the top of EVERY lifted iteration (behind the label): gt6_native_audeq5670 returns 1 after doing the whole
rest of the loop (the registers then are those of the lifted exit, and the hook branches to the lifted exit's continuation
0x57A0 / 0x1CFA0 with SPU_DIRECT, as the lifted code does) and 0 when the lifted code is to run the iteration itself.
spu_audio/*/spu_recomp.c is generated: after a new lift or an --optimize-existing run, apply this again.
Environment AUDEQ5670_SPU_AUDIO = another spu_audio directory (a copy, for testing the script).
tools/tests/extract_aud_eq5670.py applies the same text to its copy of the loop, so the offline test checks the hooked loop
as it will be built.
"""
from __future__ import annotations

import os
import sys
from pathlib import Path

SPU_AUDIO = Path(os.environ.get("AUDEQ5670_SPU_AUDIO") or (Path(__file__).resolve().parents[1] / "spu_audio"))
# module, loop address (hex digits as in the function names), continuation function suffix, continuation address
MODULES = [("gt6_socepdideq_04c00", "00005670", "000057A0", "0x57A0"),
           ("gt6_socepdideq_1c400", "0001CE70", "0001CFA0", "0x1CFA0")]
DECL = ("/* GT6_NATIVE_AUDEQ5670 ([GT6 0203], gt6_native_audeq5670.c, tools/native_audeq5670_hook.py) */\n"
        "int gt6_native_audeq5670(spu_context* ctx);\n")


def texts(mod: str, loop: str, cont: str, contaddr: str):
    head = "void %s_spu_func_%s(spu_context* ctx) {\nloc_%s:\n" % (mod, loop, loop)
    call = ("        if (gt6_native_audeq5670(ctx)) { SPU_DIRECT(ctx, %s, %s_spu_func_%s); }   /* GT6_NATIVE_AUDEQ5670 */\n"
            % (contaddr, mod, cont))
    return head, call


def call_text(mod=None):
    m = MODULES[0] if mod is None else next(x for x in MODULES if x[0] == mod)
    return texts(*m)[1]


def main() -> int:
    arg = sys.argv[1] if len(sys.argv) > 1 else ""
    rc = 0
    for mod, loop, cont, contaddr in MODULES:
        path = SPU_AUDIO / mod / "spu_recomp.c"
        text = path.read_text(newline="")
        nl = "\r\n" if "\r\n" in text else "\n"
        head, call = (s.replace("\n", nl) for s in texts(mod, loop, cont, contaddr))
        decl = DECL.replace("\n", nl)
        if text.count(head) != 1:
            print(mod, ": the loop head not found once in", path)
            rc = 1
            continue
        applied = (decl + head + call) in text
        if arg == "--check":
            ok = applied and text.count(call) == 1
            print(mod, "in place" if ok else "NOT in place")
            rc |= 0 if ok else 1
        elif arg == "--restore":
            if applied:
                path.write_text(text.replace(decl + head + call, head), newline="")
            print(mod, "restored")
        else:
            if not applied:
                if call in text or decl in text:
                    print(mod, ": a partial hook is there; --restore first")
                    rc = 1
                    continue
                path.write_text(text.replace(head, decl + head + call), newline="")
            print(mod, "applied")
    return rc


if __name__ == "__main__":
    sys.exit(main())
