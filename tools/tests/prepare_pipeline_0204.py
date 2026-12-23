"""Specialize the two existing, hash-pinned rewrite loops in the build directory.

Keep arithmetic lifted helpers intact. Compute the transitive live-in set
backwards through the straight-line body, stopping only when every dependency
is invariant, a linear induction variable, or one of the sealed input rows.
"""
import argparse
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
import prepare_spuprod_0194 as prior

GPR = re.compile(r"ctx->gpr\[(\d+)\]")
ASSIGN = re.compile(r"ctx->gpr\[(\d+)\] = (spu_\w+)\((.*)\);")
STORE = re.compile(r"spu_ls_write128\(ctx, (.*), ctx->gpr\[(\d+)\]\);")
PURE = {"spu_a", "spu_ai", "spu_cflts", "spu_csflt", "spu_fi", "spu_fm",
        "spu_fma", "spu_fnms", "spu_frsqest", "spu_rotmi", "spu_rotqbii",
        "spu_selb", "spu_shli", "spu_shufb", "spu_ls_read128"}


def generate(body, pc):
    pair = int(pc == "13790")
    src, dst, ctr, step, hi, lo, span = (
        (37, 2, 38, 56, 55, 39, 2) if pair else (68, 6, 55, 66, 63, 70, 3))
    rows = ["0x0", 4, 54 if pair else 65, 51 if pair else 64]
    if pair:
        rows = ["0x0", "0x10", 4, 53, 54, 52, 51, 47]
    fields = len(rows)
    suffix = lambda n: n if isinstance(n, str) else f"ctx->gpr[{n}]._u32[0]"
    offsets = [suffix(n) for n in rows]

    def index(expr, base):
        head = f"ctx->gpr[{base}]._u32[0] + "
        if not expr.startswith(head):
            raise ValueError("non-linear LS")
        return offsets.index(expr[len(head):])

    def reg(expr):
        return GPR.sub(lambda m: "r"+m[1], expr)

    def refs(expr):
        return set(map(int, GPR.findall(expr)))

    lines = body.split(f"loc_000{pc}:\n")[1].split(f"if (ctx->gpr[{ctr}]._u32[0] != 0) goto")[0]
    defs, live, loads, stores = set(), set(), set(), []
    ops = []
    for s in map(str.strip, lines.splitlines()):
        if not s or s in ("/* nop */;", "/* branch hint (ignored) */;"):
            continue
        store = STORE.fullmatch(s)
        if store:
            pos = index(store[1], dst)
            if len(loads) != fields or dst in defs:
                raise ValueError("unexpected load/store ordering")
            live |= refs(s) - defs
            stores.append(pos)
            ops.append((None, set(), reg(s), f"write[i*{fields}u+{pos}u]=r{store[2]};"))
            continue
        m = ASSIGN.fullmatch(s)
        if not m or m[2] not in PURE:
            raise ValueError(f"unexpected opcode: {s}")
        d, name, args = int(m[1]), m[2], m[3]
        if d in (ctr, src, dst) and (d in defs or
                s != (f"ctx->gpr[{d}] = spu_ai(ctx->gpr[{d}], -1);" if d == ctr else
                      f"ctx->gpr[{d}] = spu_a(ctx->gpr[{d}], ctx->gpr[{step}]);")):
            raise ValueError("unverified induction")
        reads = refs(args)
        live |= reads - defs
        defs.add(d)
        local = packed = reg(s)
        if name == "spu_ls_read128":
            if src in defs or not args.startswith("ctx, "):
                raise ValueError("unexpected source advance")
            pos = index(args[5:], src)
            loads.add(pos)
            packed = f"r{d}=read[i*{fields}u+{pos}u];"
        elif name == "spu_shufb":
            x, y, control = reg(args).split(", ")
            half = {f"r{hi}":"high", f"r{lo}":"low"}[control]
            local = packed = f"r{d}=gt6_img249_unpack_0194_{half}({x},{y});"
        ops.append((d, reads, local, packed))
    linear = {ctr, src, dst}
    if (not linear <= defs or max(live | defs) >= 80 or
            defs & (refs(", ".join(offsets)) | {hi,lo,step}) or
            sorted(stores) != list(range(fields)) or loads != set(stores)):
        raise ValueError("unverified live registers or row layout")

    # The worker must recreate the inputs of its first group, not execute
    # an arbitrary approximate warm-up. Omit all unrelated stores and ops.
    required = live & defs
    warm = []
    for k in reversed(range(span)):
        selected = []
        for d, reads, _, packed in reversed(ops):
            if d is not None and d in required:
                required.remove(d)
                required |= reads
                selected.append(packed.replace("read[i*", f"read[{k}u*"))
        warm[0:0] = reversed(selected)
    if required & defs != linear:
        raise ValueError(f"tail depends on earlier dynamic state at {pc}: {required & defs}")

    out = []
    for private in (False, True):
        name = "packet" if private else "owner"
        arg = "u128* g, const u128* read, u128* write" if private else "spu_context* ctx"
        out.append(f"static void pipe204_{name}_{pc}({arg}, uint32_t n) {{")
        if not private:
            out.append("    u128* g=ctx->gpr;")
        used = set(map(int, re.findall(r"\br(\d+)", "\n".join(op[3 if private else 2] for op in ops))))
        for j in sorted(used):
            out.append(f"    u128 r{j}" + (f"=g[{j}];" if j in live else ";"))
        out.append("    for (uint32_t i=0; i<n; ++i) {")
        out.extend("        "+op[3 if private else 2] for op in ops)
        out.append("    }")
        out.extend(f"    g[{j}]=r{j};" for j in sorted(defs))
        out.append("}")

    out.append(f"static void pipe204_seed_{pc}(u128* g, const u128* read, uint32_t advance) {{")
    warm_text = "\n".join(warm)
    needed = set(map(int,re.findall(r"\br(\d+)",warm_text)))
    for j in sorted(needed):
        out.append(f"    u128 r{j}=g[{j}];")
    for j in (src, dst):
        out.append(f"    r{j}=pipe204_advance(r{j},g[{step}],advance);")
    out.append(f"    r{ctr}=spu_ai(r{ctr},-(int32_t)advance);")
    out.extend("    "+line for line in warm)
    out.extend(f"    g[{j}]=r{j};" for j in sorted(live & defs))
    out.append("}")
    out.append(f"static int pipe204_entry_{pc}(const u128* a,const u128* b) {{")
    out.append("    return " + " &&\n        ".join(
        f"!memcmp(a+{j},b+{j},16u)" for j in sorted(live)) + ";\n}")
    out.append(f"static const gt6_pipe_ops204 pipe204_ops_{pc}={{")
    out.append(f"    {pair},{src},{dst},{ctr},{step},{hi},{lo},{span},")
    out.append("    {" + ", ".join(map(str,stores))+"},")
    out.append(f"    pipe204_seed_{pc},pipe204_packet_{pc},pipe204_owner_{pc},pipe204_entry_{pc}" + "};")
    return "\n".join(out)


def transform(raw):
    staged = prior.transform(raw, True)
    body = prior.body192
    definitions = []
    for pc, tail, _, _, digest in body.TRACKS:
        section = body.find_loop(raw, pc, digest)[1]
        definitions.append(generate(section,pc))
        start = f"void {body.PREFIX}{pc}(spu_context* ctx) {{\n"
        if staged.count(start)!=1:
            raise ValueError("wrong staged loop count")
        hook = (f"    if (gt6_pipe204(ctx,&pipe204_ops_{pc})) {{ "
                f"SPU_DIRECT(ctx, 0x{tail}, {body.PREFIX}{tail}); " + "}\n")
        staged = staged.replace(start, start + "#if GT6_PIPE204_ACTIVE\n"+hook+"#endif\n")
    marker = '#include "gt6_img249_0194.h"\n'
    if staged.count(marker) != 1:
        raise ValueError("missing previous header")
    helpers = ('#include "gt6_pipeline_0204.h"\n#if GT6_PIPE204_ACTIVE\n' +
               "\n".join(definitions) + "\n#endif\n")
    return staged.replace(marker,marker+helpers)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--stage", required=True, action="store_true")
    ap.add_argument("input", type=Path)
    ap.add_argument("out")
    args=ap.parse_args()
    result=transform(args.input.read_text(encoding="utf8"))
    if args.out=="-":
        sys.stdout.buffer.write(result.encode("utf8"))
    else:
        with Path(args.out).open("x",encoding="utf8",newline="\n") as file:
            file.write(result)
