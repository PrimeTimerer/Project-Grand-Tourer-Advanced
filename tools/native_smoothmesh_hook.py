#!/usr/bin/env python3
"""Install guarded SmoothMesh loops and interpolation and pack entries, or restore the lift.
--fixture PATH emits the original bodies and an installed copy of the interpolation
pairs and byte packer for differential and timing tests. Preserve all unrelated source bytes.
"""
import argparse
import hashlib
import sys
from pathlib import Path

MODULE = "jobmod_9039b3cc346b_e0030"
SOURCE = Path(__file__).resolve().parents[1] / "spu_jobs" / MODULE / "spu_recomp.c"
PREFIX = MODULE + "_spu_func_000"
PCS = "11010 11298 114C0 11548 11590 115C0 11628 11690 11698 116C0 11738 11750 117A8".split()
DIGEST = "0ef00c2ef349e73157317f7d4a0d6555c83ba50bb9b97acc4723165e35428c54"


PACK_DIGEST = "6f3b41c059a88192f369bc51fdbb9cc23a51bd78ec46de16568dc87c922989b6"
BE38_DIGEST = "7d5398fdcb28bcf696f914007a43c6af0bf31d23a658b7120a925f6dd0d53ecd"
XFORM_DIGEST = "d5a81185ef34719cb814713ce5e4aa759153f5f28076d3803c2e7a654d887fb8"
BLEND_DIGEST = "22edfbcf6792ebd7d55f913d40c5662f292d681ad40fa6657b22be56d9decc0e"
UNPACK_DIGEST = "6e333c508e1d67cc2f241fe49e556e88178691725639877bffa181c345375188"


def proto(pc):
    return f"void {PREFIX}{pc}(spu_context* ctx)"


def extract_plain_fn(plain, pc, marker=None):
    head = proto(pc) + " {"
    start = plain.index(head)
    end = plain.index("\n}\n", start) + 3
    body = plain[start:end]
    if marker and marker in body:
        after = body.index(marker) + len(marker)
        body = head + "\n" + body[after:].lstrip("\n")
    return body


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--source", type=Path, default=SOURCE)
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--restore", action="store_true")
    mode.add_argument("--fixture", type=Path, metavar="PATH")
    args = ap.parse_args()
    path = args.source
    raw = path.read_bytes()
    nl = "\r\n" if b"\r\n" in raw else "\n"
    text = raw.decode("utf-8")
    inserts = []
    original = text
    for pc in ("11590", "11698", "11298", "11548", "11C38", "0BE38", "14480", "0C250", "11B30"):
        fn = "gt6_native_smoothmesh_" + pc
        head = proto(pc) + " {" + nl
        if pc == "0C250":
            hook = (f"int {fn}(spu_context* ctx);{nl}" + head +
                    f"        (void){fn}(ctx);   /* GT6_NATIVE_SMOOTHMESH */{nl}")
        else:
            transfer = (f"SPU_DIRECT(ctx, 0x11D10, {PREFIX}11D10);" if pc == "11C38"
                        else f"SPU_DIRECT(ctx, 0xC158, {PREFIX}0C158);" if pc == "0BE38"
                        else "SPU_RET(ctx);")
            hook = (f"int {fn}(spu_context* ctx);{nl}" + head +
                    f"        if ({fn}(ctx)) {{ {transfer} }}   /* GT6_NATIVE_SMOOTHMESH */{nl}")
        if text.count(head) != 1 or text.count(fn) != 2 * text.count(hook):
            raise ValueError(f"missing, duplicated or partial hook at {pc}")
        inserts.append((head, hook))
        original = original.replace(hook, head)
    if "GT6_NATIVE_SMOOTHMESH" in original or "gt6_native_smoothmesh_" in original:
        raise ValueError("unknown hook fragment")
    plain = original.replace("\r\n", "\n")
    start = plain.index(proto(PCS[0]) + " {")
    end = plain.index("\n}\n", plain.index(proto(PCS[-1]) + " {")) + 3
    body = plain[start:end]
    if hashlib.sha256(body.encode()).hexdigest() != DIGEST:
        raise ValueError("lift differs from audited bodies, refusing to edit")
    start = plain.index(proto("11C38") + " {")
    pack = plain[start:plain.index("\n}\n", start) + 3]
    if hashlib.sha256(pack.encode()).hexdigest() != PACK_DIGEST:
        raise ValueError("byte pack lift differs from audited body")
    start = plain.index(proto("0BE38") + " {")
    be38 = plain[start:plain.index("\n}\n", start) + 3]
    if hashlib.sha256(be38.encode()).hexdigest() != BE38_DIGEST:
        raise ValueError("0BE38 patch eval lift differs from audited body")
    xform = extract_plain_fn(plain, "14480")
    if hashlib.sha256(xform.encode()).hexdigest() != XFORM_DIGEST:
        raise ValueError("14480 xform lift differs from audited body")
    xform_loop = extract_plain_fn(plain, "14548", "/* GT6_NATIVE_PDI_14548_ORIGINAL_FALLBACK */")
    blend = extract_plain_fn(plain, "0C250")
    if hashlib.sha256(blend.encode()).hexdigest() != BLEND_DIGEST:
        raise ValueError("0C250 blend lift differs from audited body")
    blend_loop = extract_plain_fn(plain, "0C438", "/* GT6_PDI_LEAF_0000C438_ORIGINAL_FALLBACK */")
    unpack_11b30 = extract_plain_fn(plain, "11B30")
    unpack_11b58 = extract_plain_fn(plain, "11B58")
    unpack_11d10 = extract_plain_fn(plain, "11D10")
    unpack_11e18 = extract_plain_fn(plain, "11E18", "/* GT6_PDI_LEAF_00011E18_ORIGINAL_FALLBACK */")
    unpack_12050 = extract_plain_fn(plain, "12050")
    unpack_12088 = extract_plain_fn(plain, "12088")
    unpack_12118 = extract_plain_fn(plain, "12118")
    unpack_chain = (unpack_11b30 + unpack_11b58 + unpack_11d10 + unpack_11e18 +
                    unpack_12050 + unpack_12088 + unpack_12118)
    if hashlib.sha256(unpack_chain.encode()).hexdigest() != UNPACK_DIGEST:
        raise ValueError("11B30 unpack chain lift differs from audited body")
    applied = original
    for head, hook in inserts:
        applied = applied.replace(head, hook)
    # Accept complete earlier releases only. Missing newer hooks are
    # valid upgrade sources, but fail --check until installed.
    valid = [original, applied]
    prior = original
    for count, (head, hook) in enumerate(inserts[:-1], 1):
        prior = prior.replace(head, hook)
        if count in (2, 4, 5, 6, 8):
            valid.append(prior)
    if text not in valid:
        raise ValueError("incomplete installation, refusing mixed state")
    if args.fixture:
        unpack_pcs = ["11B30", "11B58", "11C38", "11D10", "11E18", "12050", "12088", "12118"]
        unpack_orig = ("".join(proto(pc) + ";\n" for pc in unpack_pcs) +
                       unpack_11b30 + unpack_11b58 + pack + unpack_11d10 +
                       unpack_11e18 + unpack_12050 + unpack_12088 + unpack_12118).replace(PREFIX, "unpack_")
        u_head, u_hook = inserts[-1]
        unpack_inst = (unpack_11b30
                       .replace(u_head.replace(nl, "\n"), u_hook.replace(nl, "\n"))
                       .replace(PREFIX + "11B30", "installed_unpack_11B30")
                       .replace(PREFIX, "unpack_"))
        with args.fixture.open("x", encoding="ascii", newline="\n") as out:
            out.write("".join(proto(pc) + ";\n" for pc in PCS + ["14548", "0C438"]) +
                      body + pack + be38 + xform_loop + xform + blend_loop + blend)
            pairs = "".join(proto(pc) + ";\n" for pc in PCS[:4] + ["14548", "0C438"])
            pairs += body[:body.index(proto("11590") + " {")] + pack + be38 + xform_loop + xform + blend_loop + blend
            for head, hook in inserts[2:-1]:
                pairs = pairs.replace(head.replace(nl, "\n"), hook.replace(nl, "\n"))
            out.write(pairs.replace(PREFIX, "installed_"))
            out.write(unpack_orig + unpack_inst)
        print("fixture", DIGEST, PACK_DIGEST, BE38_DIGEST, XFORM_DIGEST, BLEND_DIGEST, UNPACK_DIGEST)
        return 0
    if args.check:
        print("nine in place" if text == applied else "not installed")
        return int(text != applied)
    result = original if args.restore else applied
    if text != result:
        if path.read_bytes() != raw:
            raise ValueError("concurrent source change")
        path.write_bytes(result.encode("utf-8"))
    print("restored" if args.restore else "applied")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
