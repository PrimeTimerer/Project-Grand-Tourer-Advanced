"""Extract original and staged img224 tag blocks into a fresh tag200.inc."""
import argparse
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
from prepare_img224_0195 import transform


PREFIX = "jobmod_a8dec1c06729_e0030_spu_func_"
PCS = (0x7624, 0x7628, 0x762C, 0x7630, 0x7634)


def extract(lift, name):
    functions = []
    symbols = {PREFIX + f"{pc:08X}": f"{name}_{pc:04x}" for pc in PCS}
    for pc in PCS[:-1]:
        symbol = PREFIX + f"{pc:08X}"
        entry = f"void {symbol}(spu_context* ctx) {{\n"
        if lift.count(entry) != 1:
            raise ValueError(f"{name}: missing or duplicate function at {pc:X}")
        start = lift.index(entry)
        end = lift.index("\n}", start) + 2
        body = lift[start:end]
        body = entry + f"        tag_entry200({pc:#x}u);\n" + body[len(entry):]
        body = re.sub(r"\b" + PREFIX + r"[0-9A-F]{8}\b",
                      lambda match: symbols[match[0]], body)
        functions.append("static " + body + "\n")
    continuation = symbols[PREFIX + "00007634"]
    functions.append(
        f"static void {continuation}(spu_context* ctx) {{\n"
        "    tag_entry200(0x7634u);\n"
        "    ctx->int_enable = 1;\n"
        "    if (!ctx->host_depth) abort();\n"
        "    ctx->pc = ctx->gpr[0]._u32[0];\n}\n"
    )
    declarations = [f"static void {symbol}(spu_context* ctx);\n" for symbol in symbols.values()]
    return "".join(declarations + functions)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lift", type=Path)
    parser.add_argument("out", type=Path, help="existing isolated output directory")
    args = parser.parse_args()
    try:
        raw = args.lift.read_text(encoding="utf-8")
        staged = transform(raw, True)
        candidate = extract(staged, "tag_staged200")
        for token in ("GT6_IMG224_TAG_0200", "gt6_img224_issue200",
                      "gt6_img224_sent200", "gt6_img224_observed200"):
            if token not in candidate:
                raise ValueError(f"staged tag contract missing {token}")
        text = extract(raw, "tag_raw200") + candidate
        with (args.out / "tag200.inc").open("x", encoding="ascii", newline="\n") as output:
            output.write(text)
    except (KeyError, OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
