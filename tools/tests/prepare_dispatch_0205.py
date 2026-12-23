"""Fuse isolated operand sequences, retaining every direct check and command."""
import hashlib
import re

PREFIX = "jobmod_9039b3cc346b_e0030_spu_func_"
# first instruction, real command PC; the 4298 GET already uses 0195.
SITES = ((0x41F0, 0x4214), (0x9938, 0x9960), (0x9AF0, 0x9B18),
         (0x1465C, 0x1467C), (0x15840, 0x1585C), (0x15AE8, 0x15B0C),
         (0x15DD0, 0x15DE4))
EXPECTED = "47c61ea5a38dcdf17f1d799fe6b1c71be1b766c2ca03607378e83b585a94ff0b"
PREAMBLE = """#include "gt6_img224_0195.h"
#ifdef SPU_DIRECT_TAILCALLS
static SPU_THREAD_LOCAL int gt6_dispatch205 = -1;
#endif
"""


def symbol(pc):
    return f"{PREFIX}{pc:08X}"


def entry(pc):
    return f"void {symbol(pc)}(spu_context* ctx) {{\n"


def chains(source):
    pieces = []
    digest = hashlib.sha256()
    for first, final in SITES:
        if source.count(entry(first)) != 1 or source.count(entry(final)) != 1:
            raise ValueError("missing or ambiguous producer entry")
        start = source.index(entry(first))
        end = source.index(entry(final), start)
        region = source[start:end]
        command = source[end + len(entry(final)):].splitlines()[0]
        digest.update((region + entry(final) + command + "\n").encode())
        if "spu_wrch(ctx, MFC_Cmd," not in command:
            raise ValueError("unexpected command")
        parts = []
        for pc in range(first, final, 4):
            target = symbol(pc + 4)
            jump = f"        {{ SPU_DIRECT(ctx, 0x{pc+4:X}, {target}); }}"
            pattern = re.escape(entry(pc)) + r"([\s\S]*?)" + re.escape(jump + "\n}")
            found = re.findall(pattern, region)
            if len(found) != 1 or "SPU_DIRECT" in found[0]:
                raise ValueError(f"unexpected branch at {pc:x}")
            parts.append(found[0])
            parts.append(jump + "\n" if pc + 4 == final else
                         f"        GT6_IMG224_NEXT0195(ctx, 0x{pc+4:X}, {target});\n")
        gate = ('#ifdef SPU_DIRECT_TAILCALLS\n'
                '    if (gt6_dma_args_0195_on(&gt6_dispatch205, "GT6_JOB_DISPATCH_0205")) {\n'
                + "".join(parts) + '    }\n#endif\n')
        pieces.append((first, final, region, command, gate))
    if digest.hexdigest() != EXPECTED:
        raise ValueError("producer operand block changed: " + digest.hexdigest())
    return pieces


def transform205(source):
    # Verify all sites before changing any. Keep the existing function entries
    # as branch targets, including the original command at the original PC.
    for first, _, _, _, gate in chains(source):
        # Only the final control PUTF won in every pair. The other six
        # candidates are retained in the offline comparison, never staged.
        if first != 0x15AE8:
            continue
        header = PREAMBLE
        source = source.replace(entry(first), header + entry(first) + gate)
    return source


def fixture205(source):
    body = [PREAMBLE]
    rows = []
    for first, final, region, command, gate in chains(source):
        for pc in range(first, final + 4, 4):
            body.append(f"void {symbol(pc)}(spu_context*);\n")
        body.extend([entry(final), command, "\n}\n", region])
        # Same operand block. The final direct target is the same for both arms.
        body.append(f"static void test_{first:x}(spu_context* ctx) {{\n" +
                    gate + f"    {symbol(first)}(ctx);\n}}\n")
        rows.append(f"    {{0x{first:x},0x{final:x},{symbol(first)},test_{first:x}}}")
    body.append("static const dispatch_site205 sites[] = {\n" + ",\n".join(rows) + "\n};\n")
    return "".join(body)
