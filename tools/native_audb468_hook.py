#!/usr/bin/env python3
"""[GT6 0201] Put the call of the native engine-sound voice-record packer (gt6_native_audb468.c) at the end of the dispatcher
0xB3E0 of the socisynth module (SGX audio module gt6_socisynth_04c00), the only way into the loop 0xB468 / 0xB4D0.

  native_audb468_hook.py            apply (idempotent)
  native_audb468_hook.py --check    read-only: the call is in place, once
  native_audb468_hook.py --restore  take it out again

spu_audio/gt6_socisynth_04c00/spu_recomp.c is generated (tools/lift_audio_module.py); after a new lift this again. The lifted
loop stays as it is behind the call: gt6_native_audb468 returns 0 whenever the lifted loop is to run, 1 after doing the whole
loop (then the exit 0xB530, as the lifted loop ends).
"""
from __future__ import annotations

import sys
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "spu_audio" / "gt6_socisynth_04c00" / "spu_recomp.c"
HEAD = "void gt6_socisynth_04c00_spu_func_0000B3E0(spu_context* ctx) {\n"
LAST = ("        { SPU_DIRECT(ctx, 0xB468, gt6_socisynth_04c00_spu_func_0000B468); }\n"
        "}\n")
DECL = ("/* GT6_NATIVE_AUDB468 ([GT6 0201], gt6_native_audb468.c, tools/native_audb468_hook.py) */\n"
        "int gt6_native_audb468(spu_context* ctx);\n")
CALL = ("        if (gt6_native_audb468(ctx)) { SPU_DIRECT(ctx, 0xB530, gt6_socisynth_04c00_spu_func_0000B530); }"
        "   /* GT6_NATIVE_AUDB468 */\n")


def main() -> int:
    text = SOURCE.read_text(newline="")
    nl = "\r\n" if "\r\n" in text else "\n"
    head, last, decl, call = (s.replace("\n", nl) for s in (HEAD, LAST, DECL, CALL))
    start = text.find(head)
    if text.count(head) != 1:
        print("the 0xB3E0 dispatcher not found once in", SOURCE)
        return 1
    end = text.find(nl + "}" + nl, start)           # the end of the B3E0 function
    body = text[start:end + len(nl) + 1 + len(nl)]
    applied = (decl + head) in text and (call + last) in body
    arg = sys.argv[1] if len(sys.argv) > 1 else ""
    if arg == "--check":
        ok = applied and text.count(call) == 1
        print("in place" if ok else "NOT in place")
        return 0 if ok else 1
    if arg == "--restore":
        if applied:
            text = text.replace(decl + head, head, 1).replace(call + last, last, 1)
            SOURCE.write_text(text, newline="")
        print("restored")
        return 0
    if not applied:
        if call in text or decl in text or not body.endswith(last):
            print("a partial hook is there or B3E0 changed; --restore first")
            return 1
        newbody = decl + body[:-len(last)] + call + last
        SOURCE.write_text(text[:start] + newbody + text[start + len(body):], newline="")
    print("applied")
    return 0


if __name__ == "__main__":
    sys.exit(main())
