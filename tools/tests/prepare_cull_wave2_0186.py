#!/usr/bin/env python3
"""Generate the lifted cull oracle and synthetic LS bytes from the checkout."""
import argparse
import re
from pathlib import Path

from prepare_native_cull_fixture import FUNCS, PFX, ROOT, SOURCE


def lifted_oracle() -> str:
    text = SOURCE.read_text(encoding="utf-8")
    prelude = text[text.index("/* GT6_PDI_LEAVES2_PRELUDE_BEGIN */"):
                   text.index("/* GT6_PDI_LEAVES2_PRELUDE_END */")]
    body = text[text.index(f"void {PFX}13D20(spu_context* ctx) {{"):
                text.index("/* GT6_PDI_LEAF_00013E88_END */")]
    hook = "        if (gt6_native_cull_13d20(ctx)) { SPU_RET(ctx); }   /* GT6_NATIVE_CULL */\n"
    if body.count(hook) != 1:
        raise ValueError("expected a single native cull hook in the lifted chain")
    body = body.replace(hook, "")
    for suffix in FUNCS:
        body = re.sub(rf"\b{PFX}{suffix}\b", f"orig_{suffix}", body)
    if PFX in body or "gt6_native_cull" in body:
        raise ValueError("lifted oracle still references the original module or native cull")
    prototypes = "".join(f"void orig_{suffix}(spu_context* ctx);\n" for suffix in FUNCS)
    return prelude + prototypes + body


def synthetic_module() -> bytearray:
    native = (ROOT / "gt6_native_cull.c").read_text(encoding="utf-8")
    native = re.sub(r"/\*.*?\*/", "", native, flags=re.S)
    module = bytearray(77264)

    def store(ls_address: int, data: bytes) -> None:
        # The C harness copies the module starting at local-store 0x4000.
        offset = ls_address - 0x4000
        if offset < 0 or offset + len(data) > len(module):
            raise ValueError(f"LS address outside synthetic module: {ls_address:#x}")
        module[offset:offset + len(data)] = data

    for address, length in ((0x162E0, 16), (0x165A0, 32), (0x169E0, 48)):
        match = re.search(rf"\bk_{address:X}\[{length}\]\s*=\s*\{{([^}}]+)\}}", native)
        if match is None:
            raise ValueError(f"missing native constants k_{address:X}")
        data = bytes(int(word.strip(), 0) for word in match[1].split(",") if word.strip())
        if len(data) != length:
            raise ValueError(f"incorrect native constants length at {address:#x}")
        store(address, data)

    for mask in range(16):
        indices = bytearray()
        for triangle in range(4):
            if mask & (8 >> triangle):
                start = 4 * triangle
                indices.extend((start, start + 1, start + 2, start + 3, 16 + start, 17 + start))
        controls = b"\x80" * (32 - len(indices)) + indices
        store(0x165E0 + 16 * mask, controls[:16])
        store(0x166E0 + 16 * mask, controls[16:])
    return module


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output_dir", type=Path)
    out = parser.parse_args().output_dir
    oracle = lifted_oracle()
    module = synthetic_module()
    out.mkdir(parents=True, exist_ok=True)
    (out / "native_cull_cases.inc").write_text(oracle, encoding="utf-8")
    (out / "mod9039.bin").write_bytes(module)


if __name__ == "__main__":
    main()
