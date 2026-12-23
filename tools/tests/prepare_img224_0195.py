"""Inline reviewed img224/img236/img249 DMA arguments, or create a lift fixture."""
import argparse
import hashlib
from pathlib import Path
import re
import sys

SITES = (
    (224, "a8dec1c06729", 0x7604, 0x7624, 7,
     "c45a6f161a0cfc030211827192c5a0fba83705a7effa1555523701349d5ec207",
     "6820478df27b670d0dcade0dd9ca455fe4fb0b87eadc0c1e329990c3517346dd"),
    (236, "44ed3fe39dae", 0x253FC, 0x2541C, 7,
     "364d0da3e50bcc06d7cae7794dcfead247b3d8e2f0f3d0be457daa76ae7fa549",
     "b485fc555bf7ab95c352056995f7d93588d850abb037c18ae7350e9957955929"),
    (249, "9039b3cc346b", 0x4298, 0x42B8, 3,
     "942f378f7848007c6d2090e9ad3f3800d96798f1667fb312db102665348641e4",
     "626e820ce94004697f8a46331aa85d94d37ab32a8af4e8aeecf79e28bbce9eb3"),
)


def scope224_0200(source, entry, symbol, lift_sha):
    if lift_sha != "0901b6df55439a7fecbffeb54b67b23d644bf5c0451c4ea0bf7b73845140767d":
        return source  # Keep 0195 if only an upstream caller changed.

    def replace(a, b):
        nonlocal source
        if source.count(a) != 1:
            raise ValueError("ambiguous img224 hook: " + a[:60])
        source = source.replace(a, b)

    replace(entry(0x4030), '#include "gt6_img224_scope_0200.h"\n' + entry(0x4030) +
            '        gt6_img224_begin200(ctx);\n')
    anchor = '        ctx->gpr[7] = spu_ls_read128(ctx, ctx->gpr[2]._u32[0] + 0x10);\n'
    replace(anchor, anchor + '        gt6_img224_args200(ctx);\n')
    for ret in (0x6488, 0x69C8):
        anchor = f"        ctx->gpr[0] = spu_link(0x{ret:X});"
        replace(anchor, f'        gt6_img224_request200(ctx, 0x{ret:X}u);\n' + anchor)
    replace(entry(0x40F4), entry(0x40F4) + '        gt6_img224_end200(ctx);\n')
    # This exact image uses BE triples and an outcode table at r85.
    # Keep the raw body as the tail and every possible fallback.
    replace(entry(0x68A0), '#include "gt6_img224_tri_0201.h"\n' + entry(0x68A0) +
            '#ifdef SPU_DIRECT_TAILCALLS\n'
            '        (void)gt6_tri201_prefix(ctx);\n'
            '#endif\n')
    # Keep each original channel call, including when a trampoline enters
    # the middle of the sequence. Only three direct dispatches can disappear.
    bodies = []
    for pc in range(0x7624, 0x7634, 4):
        start = source.index(entry(pc)) + len(entry(pc))
        end = source.index("\n}", start)
        before = source[start:end]
        target = symbol(pc + 4)
        jump = f"        {{ SPU_DIRECT(ctx, 0x{pc+4:X}, {target}); }}"
        if not before.endswith(jump):
            raise ValueError("img224 tag transfer changed")
        ops = before[:-len(jump)]
        if pc == 0x7624:
            ops = '        gt6_img224_issue200(ctx);\n' + ops + '        gt6_img224_sent200(ctx);\n'
        elif pc == 0x7630:
            ops += '        gt6_img224_observed200(ctx);\n'
        source = source[:start] + ops + jump + source[end:]
        bodies.append(ops + (jump if pc == 0x7630 else
                      f"        GT6_IMG224_NEXT0195(ctx, 0x{pc+4:X}, {target});"))
    mode = 'gt6_img224_tag_0200_mode'
    replace(entry(0x7624),
            f"#ifdef SPU_DIRECT_TAILCALLS\nstatic SPU_THREAD_LOCAL int {mode} = -1;\n#endif\n"
            + entry(0x7624) + '#ifdef SPU_DIRECT_TAILCALLS\n'
            + f'    if (gt6_img224_tag_on200(&{mode}, "GT6_IMG224_TAG_0200")) {{\n'
            + '\n'.join(bodies) + '\n    }\n#endif\n')
    return source


def transform(lift, stage):
    sites = [site for site in SITES if f"jobmod_{site[1]}_e0030_spu_func_" in lift]
    if len(sites) != 1:
        raise ValueError("cannot uniquely identify a supported DMA argument lift")
    image, module, first, command, cmd_reg, digest, cmd_digest = sites[0]
    prefix = f"jobmod_{module}_e0030_spu_func_"

    def symbol(pc):
        return f"{prefix}{pc:08X}"

    def entry(pc):
        return f"void {symbol(pc)}(spu_context* ctx) {{\n"

    if lift.count(entry(first)) != 1 or lift.count(entry(command)) != 1:
        raise ValueError(f"img{image} missing or duplicate DMA entry")
    start = lift.index(entry(first))
    end = lift.index(entry(command), start)
    cmd_end = lift.index("\n}", end) + 2
    region = lift[start:end]
    if (hashlib.sha256(region.encode()).hexdigest() != digest or
            hashlib.sha256(lift[end:cmd_end].encode()).hexdigest() != cmd_digest):
        raise ValueError(f"img{image} {first:05X}..{command:05X} lift changed")

    block = []
    for pc in range(first, command, 4):
        target = symbol(pc + 4)
        transfer = f"        {{ SPU_DIRECT(ctx, 0x{pc + 4:X}, {target}); }}"
        pattern = re.escape(entry(pc)) + r"([\s\S]*?)" + re.escape(transfer + "\n}")
        matches = re.findall(pattern, region)
        if len(matches) != 1 or "SPU_DIRECT" in matches[0]:
            raise ValueError(f"img{image} {pc:05X} does not have one final transfer")
        block.append(matches[0])
        if pc + 4 == command:
            block.append(transfer + "\n")
        else:
            block.append(f"        GT6_IMG224_NEXT0195(ctx, 0x{pc + 4:X}, {target});\n")

    header = '#include "gt6_img224_0195.h"\n'
    mode = f"gt6_img{image}_args_0195_mode"
    declaration = ("#ifdef SPU_DIRECT_TAILCALLS\n"
                   f"static SPU_THREAD_LOCAL int {mode} = -1;\n"
                   "#endif\n")
    gate = ("#ifdef SPU_DIRECT_TAILCALLS\n"
            f'    if (gt6_dma_args_0195_on(&{mode}, "GT6_IMG{image}_ARGS_0195")) {{\n')
    tail = "    }\n#endif\n"
    code = "".join(block)
    if stage:
        insertion = start + len(entry(first))
        output = lift[:start] + header + declaration + entry(first) + gate + code + tail + lift[insertion:]
        if image == 249:
            from prepare_dispatch_0205 import transform205
            output = transform205(output)
        return scope224_0200(output, entry, symbol, hashlib.sha256(lift.encode()).hexdigest()) if image == 224 else output

    declarations = "".join(f"void {symbol(pc)}(spu_context* ctx);\n"
                           for pc in range(first, command + 4, 4))
    candidate = "static void dma_candidate_0195(spu_context* ctx) {\n"
    candidate += gate + code + tail
    candidate += f"    {symbol(first)}(ctx);\n}}\n"
    # The command checkpoint observes the original target PC. Leave runtime
    # DMA to the harness callback so tests need no guest VM or device.
    mock = f"void {symbol(command)}(spu_context* ctx) {{\n"
    mock += f"    spu_wrch(ctx, MFC_Cmd, ctx->gpr[{cmd_reg}]);\n}}\n"
    test = (f"#define DMA_TEST_IMAGE {image}u\n#define DMA_TEST_FIRST 0x{first:X}u\n"
            f"#define DMA_TEST_CMD 0x{command:X}u\n#define DMA_TEST_CMD_REG {cmd_reg}\n"
            f"#define DMA_TEST_FOLDS {(command - first) // 4 - 1}u\n"
            f"#define DMA_TEST_ORIGINAL {symbol(first)}\n#define DMA_TEST_MODE {mode}\n")
    return header + declaration + declarations + mock + region + candidate + test


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", action="store_true")
    parser.add_argument("lift", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        result = transform(args.lift.read_text(encoding="utf-8"), args.stage)
    except ValueError as error:
        parser.error(str(error))
    if str(args.output) == "-":
        sys.stdout.buffer.write(result.encode("utf-8"))
    else:
        with args.output.open("x", encoding="utf-8", newline="\n") as target:
            target.write(result)
