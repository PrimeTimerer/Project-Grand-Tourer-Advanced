"""Derive the word-aligned final 25A00 iteration from a reviewed lifted image."""
import argparse
import hashlib
from pathlib import Path
import re
import sys

LABEL = "pdi_rz_loc_00025A00:"
BACK = "        if (gt6_pdi_u32(gpr_51) == 0) goto pdi_rz_loc_00025A00;"
SYM = "jobmod_44ed3fe39dae_e0030_spu_func_00025"
PREFIX = "        gt6_img236_prefix190(ctx, &gpr_52, &gpr_53, &gpr_55, gpr_56, gpr_57);\n"
DIGEST = "795b41f31747007b7113487bff63e97e7de4db7119235bacee637ca5d4b143f6"


def derive(body, dst, src):
    bias = {"d": dst, "s": src}
    # A tuple with four entries is the exact sequence of preferred-order
    # words. Addresses carry their original, possibly non-splat GPR.
    state = {"gpr_52": ("d", 0), "gpr_53": ("s", 0), "gpr_55": ("i", 0),
             "gpr_57": (("h", 0), None, None, None)}
    written = {}
    touched = set()
    original = {"d": "dst", "s": "src", "i": "index"}

    def val(name):
        return state[name]

    def numeric(operand):
        match = re.fullmatch(r"gt6_pdi_u32\((gpr_\d+)\)", operand)
        if match:
            kind, value = val(match[1])
            assert kind == "const"
            return value
        return int(operand, 0)

    def vector_at(address):
        match = re.fullmatch(r"gt6_pdi_u32\((gpr_\d+)\) \+ (.*)", address)
        assert match, address
        base, delta = val(match[1])
        quad = (delta + bias[base] + numeric(match[2])) & ~15
        assert base in ("s", "d") and 0 <= quad <= 128
        return (base, quad)

    def load(base, quad):
        return tuple((base, quad - bias[base] + word) for word in range(0, 16, 4))

    for line in body.splitlines():
        line = line.strip()
        if line.startswith("/*") or not line:
            continue
        store = re.fullmatch(r"spu_ls_write128_ls\(ctx, _ls, (.*), (gpr_\d+|ctx->gpr\[\d+\])\);", line)
        if store:
            base, quad = vector_at(store[1])
            assert base == "d"
            written[quad] = val(store[2])
            continue
        assign = re.fullmatch(r"(gpr_\d+|ctx->gpr\[\d+\]) = spu_(\w+)\((.*)\);", line)
        assert assign, line
        reg, op, args = assign.groups()
        args = args.split(", ")
        if op == "il":
            value = ("const", int(args[0], 0))
        elif op == "ai":
            base, off = val(args[0])
            assert base in original
            value = (base, off + int(args[1], 0))
        elif op == "cwd":
            assert val(args[0]) == ("d", 0)
            value = ("cwd", (int(args[1], 0) + dst) & 15)
        elif op == "ls_read128_ls":
            assert args[:2] == ["ctx", "_ls"]
            base, quad = vector_at(args[2])
            value = written.get(quad, load(base, quad)) if base == "d" else load(base, quad)
        elif op == "rotqby":
            items = val(args[0])
            assert len(items) == 4 and val(args[1])[0] == "s"
            shift = (val(args[1])[1] + src) % 16 // 4
            value = items[shift:] + items[:shift]
        elif op == "shufb":
            control, offset = val(args[2])
            assert control == "cwd" and offset in (0, 4, 8, 12)
            words = list(val(args[1]))
            assert len(words) == 4 and len(val(args[0])) == 4
            words[offset // 4] = val(args[0])[0]
            value = tuple(words)
        elif op == "ceq":
            assert args == ["gpr_56", "gpr_55"] and val(args[1]) == ("i", 1)
            value = ("exit", 0)
        else:
            raise ValueError(op)
        state[reg] = value
        touched.add(reg)

    actual = [word for quad in sorted(written) for word in written[quad]]
    expected = [("d", off) for off in range(-dst, 0, 4)] + [("h", 0)] + [("s", off) for off in range(0, 128, 4)] + [
        ("d", off) for off in range(132, 144 - dst, 4)]
    if actual != expected:
        raise ValueError(f"non-copy iteration at residues {dst}/{src}")

    pointers = {"d": "img236_final_dst_ls", "s": "img236_final_src_ls"}

    def word(slot):
        kind, off = slot
        if kind == "h":
            return "gpr_57._u32[0]"
        op = "+" if off >= 0 else "-"
        return f"gt6_img236_last_0194_word({pointers[kind]} {op} {abs(off)}u)"

    def expression(value):
        if len(value) == 4:
            kind, off = value[0]
            if kind in pointers:
                start = min(pos for _, pos in value)
                base = tuple((kind, start + i) for i in range(0, 16, 4))
                shift = (off - start) // 4
                if value == base[shift:] + base[:shift]:
                    op = "+" if start >= 0 else "-"
                    expr = f"spu_ls_read128_ls(ctx, {pointers[kind]} {op} {abs(start)}u, 0u)"
                    return f"spu_rotqbyi({expr}, {4 * shift})" if shift else expr
            return "(u128){._u32 = {" + ", ".join(map(word, value)) + "}}"
        kind, arg = value
        if kind == "const":
            return f"spu_il({arg})"
        if kind == "cwd":
            return f"spu_cwd_pos({arg})"
        if kind == "exit":
            return "spu_ceq(gpr_56, spu_ai(img236_final_index, 1))"
        return f"spu_ai(img236_final_{original[kind]}, {arg})"

    return {reg: expression(state[reg]) for reg in sorted(touched)}


def materialize_final(body):
    # Prove all 16 source/destination word alignments. Hoist identical live
    # register expressions to avoid cloning the whole loop for each case.
    paths = {(d, s): derive(body, d, s) for d in range(0, 16, 4) for s in range(0, 16, 4)}
    groups = [[], [], [], []]
    for reg in paths[0, 0]:
        dep = (1 if any(row[reg] != paths[0, s][reg] for (d, s), row in paths.items()) else 0)
        dep |= 2 if any(row[reg] != paths[d, 0][reg] for (d, s), row in paths.items()) else 0
        groups[dep].append(reg)
    out = []
    for dep, regs in enumerate(groups):
        if not regs:
            continue
        if dep:
            sel = ["", "img236_final_dst", "img236_final_src", ""][dep]
            expr = f"{sel}._u32[0] & 12u" if sel else (
                "(img236_final_dst._u32[0] & 12u) | ((img236_final_src._u32[0] & 12u) >> 2)")
            out.append(f"            switch ({expr}) {{")
        for (d, s), row in paths.items():
            if (d and not dep & 1) or (s and not dep & 2):
                continue
            if dep:
                index = d | (s >> 2) if dep == 3 else d | s
                out.append(f"            case {index}:")
            for reg in regs:
                out.append(f"                {reg} = {row[reg]};")
            if dep:
                out.append("                break;")
        if dep:
            out.append("            }")
    return "\n".join(out) + "\n"


def transform(source, stage):
    if not __debug__:
        raise ValueError("symbolic checks require Python assertions")
    if hashlib.sha256(source.encode()).hexdigest() != DIGEST:
        raise ValueError("img236 lift changed")
    begin = source.index(LABEL) + len(LABEL)
    end = source.index(BACK, begin)
    materialize = materialize_final(source[begin:end])
    before = """        if (gt6_img236_last_0194_on(ctx, gpr_52._u32[0], gpr_53._u32[0],
                                 gpr_55._u32[0], gpr_56._u32[0])) {
            const u128 img236_final_dst = gpr_52, img236_final_src = gpr_53;
            const u128 img236_final_index = gpr_55;
            uint8_t* const img236_final_dst_ls = _ls + gpr_52._u32[0];
            const uint8_t* const img236_final_src_ls = _ls + gpr_53._u32[0];
            const uint32_t be_header = SPU_BSWAP32(gpr_57._u32[0]);
"""
    if not stage:
        before += "            ++img236_last_admitted;\n"
    before += materialize + """            memcpy(img236_final_dst_ls, &be_header, 4u);
            memcpy(img236_final_dst_ls + 4u, img236_final_src_ls, 128u);
            goto img236_last_0194_done;
        }
"""
    source = source[:end + len(BACK)] + "\nimg236_last_0194_done:" + source[end + len(BACK):]
    source = source.replace(LABEL, PREFIX + before + LABEL)
    anchor = f"void {SYM}A00(spu_context* ctx) {{"
    header = '#include "gt6_img236_0194.h"\n'
    if stage:
        return source.replace(anchor, header + anchor)
    start = source.index(anchor)
    helpers = source.split("/* GT6_SPU_IMG236_FAST BEGIN helpers */")[1].split(
        "/* GT6_SPU_IMG236_FAST END helpers */")[0]
    return (header + "static unsigned img236_last_admitted;\n" + helpers
            + f"static void {SYM}DA4(spu_context* ctx) {{ (void)ctx; }}\n"
            + source[start:source.index("\n}", start) + 2]
            + f'\nstatic const struct entry entries[] = {{{{"00025A00", {SYM}A00, 0x25A00u}}}};\n')


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", action="store_true")
    parser.add_argument("lift", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    output = transform(args.lift.read_text(encoding="utf-8"), args.stage)
    if str(args.output) == "-":
        sys.stdout.buffer.write(output.encode("utf-8"))
    else:
        with args.output.open("x", encoding="utf-8", newline="\n") as target:
            target.write(output)
