"""Hash-check and specialize two img249 loops, or emit a differential fixture."""
import argparse
import hashlib
from pathlib import Path
import re
import sys

PREFIX = "jobmod_9039b3cc346b_e0030_spu_func_000"
TRACKS = (
    ("13220", "13378", (63, 70), 8,
     "54d9b9e6113de2982ed9ac1092c28e2bc71cd308c3ade528b24b4363f05180d1"),
    ("13790", "13940", (39, 55), 16,
     "1ebb92ef5615f4dd252a1f5653f36ff27eeeefb525bbc416b7bc4bfe55b2e279"),
)


def find_loop(lift, address, digest):
    pattern = rf"^void {PREFIX}{address}\(spu_context\* ctx\) \{{\n(.*?)^\}}"
    matches = list(re.finditer(pattern, lift, re.MULTILINE | re.DOTALL))
    if len(matches) != 1 or hashlib.sha256(matches[0][0].encode()).hexdigest() != digest:
        raise ValueError(f"missing, duplicate, or changed img249 loop at {address}")
    return matches[0]


def fast_block(body, address, registers, expected, fixture):
    label = "loc_000" + address
    if body.count(label + ":") != 1 or body.count("goto " + label + ";") != 1:
        raise ValueError(f"invalid loop at {address}")
    tuned = body.replace(label, label + "_0192")
    preparations = []
    for reg in registers:
        if re.search(rf"ctx->gpr\[{reg}\]\s*=", body):
            raise ValueError(f"mask r{reg} is mutable at {address}")
        pattern = rf"spu_shufb\((ctx->gpr\[\d+\]), (ctx->gpr\[\d+\]), ctx->gpr\[{reg}\]\)"
        tuned, count = re.subn(pattern, rf"gt6_img249_body_shufb192(\1, \2, body_mask_{reg})", tuned)
        if count != expected:
            raise ValueError(f"r{reg} at {address}: expected {expected} matches, got {count}")
        preparations.append(f"        const gt6_img249_body_mask192 body_mask_{reg} = "
                            f"gt6_img249_body_prepare192(ctx->gpr[{reg}]);\n")
    observed = "        ++body_admitted;\n" if fixture else ""
    # Short 13220 loops do not amortize two dynamic selector decodes.
    bound = "ctx->gpr[55]._u32[0] >= 16u && " if address == "13220" else ""
    return ("#if GT6_IMG249_BODY_0192_SIMD\n"
            "    if (" + bound + "gt6_img249_body_0192_on(ctx)) {\n" + observed +
            "".join(preparations) + tuned + "    }\n#endif\n")


def transform(lift, stage):
    fixtures = []
    for address, target, registers, expected, digest in TRACKS:
        match = find_loop(lift, address, digest)
        body = match[1]
        if stage:
            insert_at = match.start(1)
            lift = lift[:insert_at] + fast_block(body, address, registers, expected, False) + lift[insert_at:]
        else:
            body = body.replace(PREFIX + target, "body_finish_" + target)
            fixtures.append(f"static void body_lifted_{address}(spu_context* ctx) {{\n{body}}}\n"
                            f"static void body_staged_{address}(spu_context* ctx) {{\n"
                            + fast_block(body, address, registers, expected, True) + body + "}\n")
    if stage:
        first = lift.index("void " + PREFIX + TRACKS[0][0] + "(spu_context* ctx) {")
        return lift[:first] + '#include "gt6_img249_body_0192.h"\n' + lift[first:]
    return "\n".join(fixtures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", action="store_true", help="write a full staged lift instead of a fixture")
    parser.add_argument("lift", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.lift.resolve() == args.output.resolve():
        parser.error("staging output must be distinct from the input")
    lift = args.lift.read_text(encoding="utf-8")
    try:
        result = transform(lift, args.stage)
    except ValueError as exc:
        parser.error(str(exc))
    if str(args.output) == "-":
        sys.stdout.buffer.write(result.encode("utf-8"))
    else:
        with args.output.open("x", encoding="utf8", newline="\n") as fp:
            fp.write(result)


if __name__ == "__main__":
    main()
