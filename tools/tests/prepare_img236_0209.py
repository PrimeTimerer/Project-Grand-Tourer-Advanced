"""Stage the img236 copy body and prove the short suffix at all word residues."""
import argparse
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
import prepare_img236_0194 as prior

ENTRY = f"void {prior.SYM}DE8(spu_context* ctx) {{\n"
LABEL = "loc_00025DE8:\n"
BACK = "        if (ctx->gpr[21]._u32[0] == 0) goto loc_00025DE8;"
REG = r"ctx->gpr\[(\d+)\]"
ASSIGN = re.compile(REG + r" = spu_(\w+)\((.*)\);")
STORE = re.compile(r"spu_ls_write128\(ctx, (.*), " + REG + r"\);")
ADDRESS = re.compile(REG + r"\._u32\[0\] \+ (.*)")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def once(text, before, after):
    require(text.count(before) == 1, "changed img236 suffix anchor: " + before)
    return text.replace(before, after)


def function(text, target):
    anchor = f"void {prior.SYM}{target}(spu_context* ctx) {{\n"
    require(text.count(anchor) == 1, "missing img236 function " + target)
    start = text.index(anchor)
    return text[start:text.index("\n}", start) + 2] + "\n"


def prove_suffix(body, dst, src):
    residue = {"d": dst, "s": src}
    reg = {15: ("s", 0), 17: ("d", 0), 16: ("i", 0), 18: ("n", 0)}
    written = {}
    reads = stores = 0

    def value(operand):
        if match := re.fullmatch(REG, operand):
            return reg[int(match[1])]
        return int(operand, 0)

    def quad(address):
        match = ADDRESS.fullmatch(address)
        require(match is not None, "nonlinear suffix address")
        base, offset = reg[int(match[1])]
        disp = match[2]
        if disp.endswith("._u32[0]"):
            disp = disp.removesuffix("._u32[0]")
        at = (residue[base] + offset + value(disp)) & ~15
        return base, at

    def load(base, at):
        if base == "d" and at in written:
            return written[at]
        return tuple((base, at + i - residue[base]) for i in range(0, 16, 4))

    for line in map(str.strip, body.splitlines()):
        if not line or line == "/* nop */;":
            continue
        if match := STORE.fullmatch(line):
            base, at = quad(match[1])
            require(base == "d", "unexpected suffix store base")
            written[at] = reg[int(match[2])]
            stores += 1
            continue
        match = ASSIGN.fullmatch(line)
        require(match is not None, "unexpected suffix operation: " + line)
        target, op, operands = int(match[1]), match[2], match[3].split(", ")
        if op == "ls_read128":
            require(operands[0] == "ctx", "changed suffix read context")
            result = load(*quad(operands[1]))
            reads += 1
        else:
            args = [value(part) for part in operands]
            if op == "il":
                result = args[0]
            elif op == "ai":
                base, offset = args[0]
                result = (base, offset + args[1])
            elif op == "cwd":
                require(args[0] == ("d", 0), "unexpected suffix insert base")
                result = ("c", (residue["d"] + args[1]) % 16 // 4)
            elif op == "rotqby":
                base, offset = args[1]
                require(base == "s", "unexpected suffix rotate")
                shift = (residue["s"] + offset) % 16 // 4
                result = args[0][shift:] + args[0][:shift]
            elif op == "shufb":
                require(args[2][0] == "c", "unexpected suffix shuffle")
                result = list(args[1])
                result[args[2][1]] = args[0][0]
                result = tuple(result)
            elif op == "ceq":
                require(args == [("n", 0), ("i", 1)], "changed suffix limit comparison")
                result = ("exit", 0)
            else:
                raise ValueError("unverified suffix operation " + op)
        reg[target] = result

    expected = [("d", i) for i in range(-dst, 0, 4)]
    expected += [("s", i) for i in range(0, 16, 4)]
    if dst:
        expected += [("d", i) for i in range(16, 32 - dst, 4)]
    require([w for at in sorted(written) for w in written[at]] == expected,
            f"suffix is not a 16-byte copy at residues {src}/{dst}")
    require((reads, stores) == (8, 4), "changed suffix LS operation counts")
    require([reg[i] for i in (15, 17, 16, 18, 21)] ==
            [("s", 16), ("d", 16), ("i", 1), ("n", 0), ("exit", 0)],
            "changed suffix induction or exit")


def transform(raw, stage):
    previous = prior.transform(raw, stage)
    suffix = function(raw, "DE8")
    require(suffix.count(ENTRY + LABEL) == 1 and suffix.count(BACK) == 1,
            "unverified 25DE8 entry or back edge")
    loop = suffix.split(ENTRY + LABEL, 1)[1].split(BACK, 1)[0]
    for dst in range(0, 16, 4):
        for src in range(0, 16, 4):
            prove_suffix(loop, dst, src)
    header = '#include "gt6_img236_0209.h"\n'
    hook = "(void)gt6_img236_suffix0209(ctx);" if stage else (
        "img236_copied0209 += gt6_img236_suffix0209(ctx);")
    patched = once(suffix, ENTRY + LABEL,
                   ENTRY + "#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS)\n"
                   + "        " + hook + "\n#endif\n" + LABEL)
    if stage:
        return once(previous, suffix, header + patched)

    # The regression fixture runs the actual shared 25DA4 header path and
    # descriptor/return code, including when entered from 25A00.
    stub = f"static void {prior.SYM}DA4(spu_context* ctx) {{ (void)ctx; }}"
    source = once(previous, stub, f"static void {prior.SYM}DA4(spu_context* ctx);")
    return (header + "static unsigned img236_copied0209;\n" + source
            + "static " + function(raw, "E8C")
            + "static " + patched
            + "static " + function(raw, "DA4"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", action="store_true")
    parser.add_argument("lift", type=Path)
    parser.add_argument("output")
    args = parser.parse_args()
    if args.output != "-" and Path(args.output).resolve() == args.lift.resolve():
        parser.error("the output must be distinct from the lift")
    try:
        result = transform(args.lift.read_text(encoding="utf8"), args.stage)
    except (ValueError, KeyError) as exc:
        parser.error(str(exc))
    if args.output == "-":
        sys.stdout.buffer.write(result.encode("utf8"))
    else:
        with Path(args.output).open("x", encoding="utf8", newline="\n") as out:
            out.write(result)


if __name__ == "__main__":
    main()
