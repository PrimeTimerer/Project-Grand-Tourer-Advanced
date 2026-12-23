#!/usr/bin/env python3
"""Extract the saved pre-0185 lifted chain and the local fixture into out."""
import hashlib
import sys
from pathlib import Path

from prepare_native_cull_fixture import FUNCS, PFX, ROOT


def main():
    source, out = map(Path, sys.argv[1:])
    text = source.read_text()
    prelude = text[text.index("/* GT6_PDI_LEAVES2_PRELUDE_BEGIN */"):
                   text.index("/* GT6_PDI_LEAVES2_PRELUDE_END */")]
    body = text[text.index(f"void {PFX}13D20(spu_context* ctx) {{"):
                text.index("/* GT6_PDI_LEAF_00013E88_END */")]
    body = body.replace("        if (gt6_native_cull_13d20(ctx)) { SPU_RET(ctx); }   /* GT6_NATIVE_CULL */\n", "")
    assert "gt6_native_cull" not in body
    for suffix in FUNCS:
        body = body.replace(PFX + suffix, "orig_" + suffix)
    assert PFX not in body
    protos = "".join(f"void orig_{suffix}(spu_context* ctx);\n" for suffix in FUNCS)
    (out / "native_cull_cases.inc").write_text(prelude + protos + body)
    sys.path[:0] = [str(ROOT / "ps3recomp" / "tools"), str(ROOT / "tools")]
    from lift_jobmods import find_engine_modules
    from game_paths import GAME
    elf = (GAME / "EMAIN.ELF").read_bytes()
    fixture = next(raw for _, raw in find_engine_modules(elf, True)
                   if hashlib.sha1(raw).hexdigest()[:12] == "9039b3cc346b")
    (out / "mod9039.bin").write_bytes(fixture)


if __name__ == "__main__":
    main()
