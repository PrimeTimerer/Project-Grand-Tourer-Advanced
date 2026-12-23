"""Stage the hash-checked img249 unpack paths or generate their fixture."""
import re

import prepare_body_0192 as body192


def unpack_block(body, address, registers, expected, fixture):
    # 0192 enumerates masks by register number; 13790 loads the high
    # control into r55 and the low control into r39 (the opposite order).
    high_low = {"13220": (63, 70), "13790": (55, 39)}[address]
    if sorted(registers) != sorted(high_low):
        raise ValueError(f"unexpected control registers at {address}")
    registers = high_low
    label = "loc_000" + address
    if body.count(label + ":") != 1 or body.count("goto " + label + ";") != 1:
        raise ValueError(f"invalid loop at {address}")
    tuned = body.replace(label, label + "_0194")
    for reg, half in zip(registers, ("high", "low")):
        if re.search(rf"ctx->gpr\[{reg}\]\s*=", body):
            raise ValueError(f"mask r{reg} is mutable at {address}")
        pattern = rf"spu_shufb\((ctx->gpr\[\d+\]), (ctx->gpr\[\d+\]), ctx->gpr\[{reg}\]\)"
        tuned, count = re.subn(pattern, rf"gt6_img249_unpack_0194_{half}(\1, \2)", tuned)
        if count != expected:
            raise ValueError(f"r{reg} at {address}: expected {expected} matches, got {count}")
    high, low = registers
    observed = "        ++unpack_admitted;\n" if fixture else ""
    return (
        "#if GT6_IMG249_BODY_0192_SIMD\n"
        f"    if (gt6_img249_unpack_0194_on(ctx, ctx->gpr[{high}], ctx->gpr[{low}])) {{\n"
        + observed + tuned + "    }\n#endif\n"
    )


def prefix_loop200(staged, address):
    """Split the existing countdown without changing a guest register.

    Both loops already write four records before their only back edge.
    A matching booking stops after 32 groups (16 for 0201). The hook takes
    a private snapshot and rejoins the same specialized loop.
    """
    reg, count = {"13220": (55, 3), "13790": (38, 2)}[address]
    entry = f"void {body192.PREFIX}{address}(spu_context* ctx) {{\n"
    if staged.count(entry) != 1:
        raise ValueError("ambiguous prefix entry")
    first = staged.index(entry) + len(entry)
    last = staged.index("\n}", first)
    code = staged[first:last]
    groups = f"ctx->gpr[{reg}]._u32[0]"
    init = ("#ifdef GT6_JOB_0189_H\n"
            f"    uint32_t stop200 = gt6_job_split_at({groups});\n"
            "#endif\n")
    back = (r"        if \(" + re.escape(groups) + r" != 0\) goto "
            + r"(loc_000" + address + r"(?:_019[24])?);")

    def split(match):
        label = match[1]
        return ("#ifdef GT6_JOB_0189_H\n"
                f"        if ({groups} != stop200) goto {label};\n"
                "        if (stop200) {\n"
                "            stop200 = 0;\n"
                f"            gt6_job200_ready(ctx, 0x{address}u);\n"
                f"            goto {label};\n"
                "        }\n"
                "#else\n" + match[0] + "\n#endif")
    code, actual = re.subn(back, split, code)
    if actual != count:
        raise ValueError(f"unexpected prefix edges at {address}: {actual}")
    return staged[:first] + init + code + staged[last:]


def transform(lift, stage):
    staged = body192.transform(lift, stage)
    fixtures = []
    for address, target, registers, expected, digest in body192.TRACKS:
        # 13790 lost two of four pairs including a sustained slow pair.
        # Keep its experiment reproducible, with no extra branch in the lift.
        if stage and address == "13790":
            continue
        match = body192.find_loop(lift, address, digest)
        body = match[1]
        if stage:
            entry = f"void {body192.PREFIX}{address}(spu_context* ctx) {{\n"
            if staged.count(entry) != 1:
                raise ValueError(f"missing or duplicate staged entry at {address}")
            staged = staged.replace(entry, entry + unpack_block(body, address, registers, expected, False))
        else:
            body = body.replace(body192.PREFIX + target, "body_finish_" + target)
            fixtures.append(
                f"static void body_unpack_{address}(spu_context* ctx) {{\n"
                + unpack_block(body, address, registers, expected, True)
                + body192.fast_block(body, address, registers, expected, True) + body + "}\n"
            )
    if stage:
        include = '#include "gt6_img249_body_0192.h"\n'
        if staged.count(include) != 1:
            raise ValueError("missing or duplicate 0192 header")
        for loop in ("13220", "13790"):
            staged = prefix_loop200(staged, loop)
        return staged.replace(include, '#include "gt6_img249_0194.h"\n')
    return "static unsigned unpack_admitted;\n" + staged + "\n" + "\n".join(fixtures)


if __name__ == "__main__":
    import argparse
    from pathlib import Path
    import sys

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", action="store_true")
    parser.add_argument("lift", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.lift.resolve() == args.output.resolve():
        parser.error("staging output must be distinct from the input")
    try:
        result = transform(args.lift.read_text(encoding="utf-8"), args.stage)
    except ValueError as error:
        parser.error(str(error))
    if str(args.output) == "-":
        sys.stdout.buffer.write(result.encode("utf-8"))
    else:
        with args.output.open("x", encoding="utf-8", newline="\n") as target:
            target.write(result)
