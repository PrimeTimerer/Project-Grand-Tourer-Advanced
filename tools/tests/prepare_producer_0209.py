"""Fuse exact img249 startup and local owner loops behind the existing guards."""
import argparse
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
import prepare_lead_0208 as prior

PIPE = prior.pipeline
PREFIX = prior.PREFIX
BLOCKS = (
    (("13080",), "13220", "13378", "134D8", "13590", 55, 63, 70),
    (("13598", "13670"), "13790", "13940", "13AA8", "13B88", 38, 55, 39),
)
PROBE = "gt6_producer_probe209"


def direct(pc):
    return f"SPU_DIRECT(ctx, 0x{pc}, {PREFIX}{pc});"


def lifted(raw, pc):
    anchor = prior.anchor(pc)
    if raw.count(anchor) != 1:
        raise ValueError("ambiguous img249 function " + pc)
    start = raw.index(anchor)
    return raw[start:raw.index("\n}", start)+2]


def local_regs(code):
    return set(map(int,re.findall(r"\br(\d+)\b",code)))


def prelude(raw, startup, loop, tail, ctr):
    parts = []
    pure = prior.INTEGER | PIPE.PURE | {"spu_andi"}
    for i, pc in enumerate(startup):
        target = startup[i+1] if i+1 < len(startup) else loop
        code = lifted(raw,pc).removeprefix(prior.anchor(pc)).removesuffix("\n}")
        lines = list(map(str.strip,code.splitlines()))
        if not lines or lines.pop() != "{ " + direct(target) + " }":
            raise ValueError("unexpected producer startup successor " + pc)
        branch = f"if (ctx->gpr[{ctr}]._u32[0] == 0) {{ {direct(tail)} }}"
        if lines.count(branch) != (i==0):
            raise ValueError("changed startup emptiness branch " + pc)
        assigns = []
        for line in lines:
            if line in ("", branch, "/* nop */;", "/* branch hint (ignored) */;"):
                continue
            m = PIPE.ASSIGN.fullmatch(line)
            if not m or m[2] not in pure:
                raise ValueError("unverified producer startup: " + line)
            assigns.append((int(m[1]),set(map(int,PIPE.GPR.findall(m[3]))),
                            PIPE.GPR.sub(lambda g:"r"+g[1],line)))
        parts.append((target,assigns))
    return parts


def commit(regs, indent):
    return [f"{indent}g[{r}]=r{r};" for r in sorted(regs)]


def fuse(raw, track, block, pair, fixture=False):
    startup, loop, tail, _, _, ctr, hi, lo = block
    entry = startup[0]
    loop_section = PIPE.prior.body192.find_loop(raw,loop,track[-1])[1]
    generated = PIPE.generate(loop_section,loop)
    live = set(map(int,re.findall(r"memcmp\(a\+(\d+),b\+",generated)))
    local = generated.split("static void pipe204_packet_",1)[0]
    for_line = "    for (uint32_t i=0; i<n; ++i) {"
    body = local.split(for_line+"\n",1)[1].split("\n    }",1)[0]
    writes = set(map(int,re.findall(r"g\[(\d+)\]=r\d+;",local)))
    parts = prelude(raw,startup,loop,tail,ctr)
    defs, need = set(), set()
    for _, assigns in parts:
        for dst, reads, _ in assigns:
            need |= reads - defs
            defs.add(dst)
    need |= live - defs
    if not {ctr,hi,lo} <= defs or not writes or not live or max(defs|writes|need)>=80:
        raise ValueError("changed fused register graph")
    declarations = defs | need | local_regs(body)
    name = f"gt6_producer_fuse_{entry}"
    text = [f"static inline int {name}(spu_context* ctx) {{",
            f"    const unsigned n=gt6_producer_groups209(ctx,{pair}u,0x{entry}u);",
            "    if (!n) return PRODUCER209_ORIGINAL;",
            "    u128* const g=ctx->gpr;"]
    text.extend(f"    u128 r{r}"+(f"=g[{r}];" if r in need else ";") for r in sorted(declarations))
    prepared = set()
    for target, assigns in parts:
        text.extend("    "+statement for _,_,statement in assigns)
        prepared.update(dst for dst,_,_ in assigns)
        reason = "PRODUCER209_TRAMP_LOOP" if target == loop else "PRODUCER209_TRAMP_MID"
        text.append(f"    if (!gt6_producer_direct209(ctx,0x{target}u)) {{")
        text.extend(commit(prepared,"        "))
        text.extend((f"        return {reason};","    }"))
    # Reuse 0204's exact unpack controls and diagnostic eligibility at the
    # loop boundary. If eligibility changed, flush into the original entry.
    text.extend((f"    if (!gt6_img249_body_0192_on(ctx) || !gt6_img249_unpack_0194_on(ctx,r{hi},r{lo}) ||",
                 "        (_mm_getcsr() & ~63u)!=SPU_MXCSR_RZFZ ||",
                 f"        pipe204_code(ctx,g[3]._u32[0],(4u*n-1u)*g[4]._u32[0]+{16*(1+pair)}u)) {{"))
    text.extend(commit(defs,"        "))
    text.extend(("        return PRODUCER209_DIRECT_LOOP;", "    }", for_line,body,"    }"))
    text.extend(commit(defs|writes,"    "))
    if fixture:
        text.append(f"    {PROBE}(n,{pair}u);")
    text.extend(("    return PRODUCER209_TAIL;", "}"))
    handler = [f"    switch ({name}(ctx)) {{",
               f"    case PRODUCER209_TAIL: {direct(tail)}",
               f"    case PRODUCER209_TRAMP_LOOP: SPU__TRAMP(ctx)={PREFIX}{loop}; return;",
               f"    case PRODUCER209_DIRECT_LOOP: __attribute__((musttail)) return {PREFIX}{loop}(ctx);"]
    if len(startup)>1:
        handler.append(f"    case PRODUCER209_TRAMP_MID: SPU__TRAMP(ctx)={PREFIX}{startup[1]}; return;")
    handler += ["    default: break;", "    }"]
    return "\n".join(text)+"\n", "\n".join(handler)+"\n"


def make_entry(raw, previous, track, block, pair, fixture=False):
    first = block[0][0]
    helper, dispatch = fuse(raw,track,block,pair,fixture)
    anchor = prior.anchor(first)
    guard = "#if GT6_PIPE204_ACTIVE && defined(SPU_DIRECT_TAILCALLS)\n"
    return prior.once(previous,anchor,guard+helper+"#endif\n"+anchor+guard+dispatch+"#endif\n")


def transform(raw):
    staged = prior.transform(raw)
    header = prior.anchor(BLOCKS[0][0][0])
    staged = prior.once(staged,header,'#include "gt6_producer_0209.h"\n'+header)
    for i,(track, block) in enumerate(zip(PIPE.prior.body192.TRACKS,BLOCKS)):
        staged = make_entry(raw,staged,track,block,i)
    return staged


def fixture(raw):
    staged = prior.transform(raw)
    marker = '#include "gt6_pipeline_0204.h"\n#if GT6_PIPE204_ACTIVE\n'
    helpers = staged.split(marker)[-1].split(prior.anchor("13220"))[0]
    if "pipe204_ops_13790" not in helpers or not helpers.endswith("#endif\n"):
        raise ValueError("missing 0208 producer helpers in fixture")
    pcs = [pc for startup,loop,tail,remainder,ret,*_ in BLOCKS
           for pc in (*startup,loop,tail,remainder,ret)]
    preamble = ('#define GT6_PIPE208_GENERATED 1\n#include "gt6_producer_0209.h"\n'
                f"static void {PROBE}(unsigned n,unsigned pair);\n")
    declarations = "\n".join(f"static void {PREFIX}{pc}(spu_context*);" for pc in pcs)+"\n"
    # Include the pinned tail's actual conversion and diagnostics helpers.
    start = raw.index("/* GT6_PDI_LEAVES2_PRELUDE_BEGIN */")
    end = raw.index("/* GT6_PDI_LEAVES2_PRELUDE_END */", start)
    leaf = raw[start:end]
    leaf = leaf[:leaf.index("static int gt6_pdi_8ef8_fast")] + leaf[leaf.index("static inline uint32_t gt6_pdi_u32"):]
    preamble += leaf[:leaf.index("SPU__XE_INLINE u128 gt6_pdi_cuflt_rz")] + "#endif\n"
    pieces = []
    entries = {block[0][0]:(pair,track,block)
               for pair,(track,block) in enumerate(zip(PIPE.prior.body192.TRACKS,BLOCKS))}
    for pc in pcs:
        code = lifted(staged,pc)+"\n"
        if pc in entries:
            pair, track, block = entries[pc]
            code = make_entry(raw,code,track,block,pair,True)
        pieces.append(code.replace("\nvoid "+PREFIX,"\nstatic void "+PREFIX)
                      if not code.startswith("void ") else "static "+code)
    return preamble+declarations+"#if GT6_PIPE204_ACTIVE\n"+helpers+"\n".join(pieces)


def main():
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("--stage", action="store_true", required=True)
    args.add_argument("lift", type=Path)
    args.add_argument("out")
    opt = args.parse_args()
    if opt.out != "-" and opt.lift.resolve() == Path(opt.out).resolve():
        args.error("output must not be the original lift")
    try:
        result = transform(opt.lift.read_text(encoding="utf8"))
    except ValueError as exc:
        args.error(str(exc))
    if opt.out=="-":
        sys.stdout.buffer.write(result.encode("utf8"))
    else:
        with Path(opt.out).open("x",encoding="utf8",newline="\n") as out:
            out.write(result)


if __name__=="__main__":
    main()
