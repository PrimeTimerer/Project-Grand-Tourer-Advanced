"""Stage the earlier img249 immutable-input publication before 61D8 setup."""
import argparse
from pathlib import Path
import sys

sys.dont_write_bytecode = True
import prepare_producer_0209 as prior

MACROS = "#define GT6_PIPE210_GENERATED 1\n#define GT6_PIPE208_GENERATED 1\n"
OLD = "#define GT6_PIPE208_GENERATED 1\n"
DESCRIPTOR = "        ctx->gpr[58] = spu_ls_read128(ctx, ctx->gpr[91]._u32[0] + 0x20);\n"
SETUP = """        ctx->gpr[3] = spu_ori(ctx->gpr[83], 0);
        ctx->gpr[4] = spu_shlqbyi(ctx->gpr[80], 0);
        ctx->gpr[5] = spu_ori(ctx->gpr[92], 0);
        ctx->gpr[6] = spu_shlqbyi(ctx->gpr[16], 0);
        ctx->gpr[7] = spu_ori(ctx->gpr[93], 0);
        ctx->gpr[9] = spu_fsmbi(0x0);
        ctx->gpr[68] = spu_rotqbyi(ctx->gpr[58], 14);
        ctx->gpr[67] = spu_and(ctx->gpr[68], ctx->gpr[69]);
        ctx->gpr[66] = spu_rotmi(ctx->gpr[67], -5);
        /* nop */;
        ctx->gpr[8] = spu_andi(ctx->gpr[66], 1);
"""


def transform(raw):
    staged = prior.transform(raw)
    block = prior.lifted(staged, "099D0")
    setup = DESCRIPTOR + SETUP
    if block.count(setup) != 1 or block.count("gt6_pipe208_offer(ctx);") != 1:
        raise ValueError("changed 99D0 producer preparation")
    merged = prior.prior.once(block, setup, DESCRIPTOR +
                              "#if GT6_PIPE204_ACTIVE\n"
                              "        gt6_pipe210_offer(ctx);\n"
                              "#endif\n" + SETUP)
    swapped = prior.prior.once(staged, block, merged)
    return prior.prior.once(swapped, OLD, MACROS)


def fixture(raw):
    # Keep the original 0209 direct entries and both lifted producer tails.
    source = prior.prior.once(prior.fixture(raw), OLD, MACROS)
    return source + "\nstatic void pipe_test_setup210(spu_context* ctx) {\n" + SETUP + "}\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", action="store_true", required=True)
    parser.add_argument("lift", type=Path)
    parser.add_argument("out")
    args = parser.parse_args()
    if args.out != "-" and Path(args.out).resolve() == args.lift.resolve():
        parser.error("output must not be the original lift")
    try:
        result = transform(args.lift.read_text(encoding="utf8"))
    except ValueError as exc:
        parser.error(str(exc))
    if args.out == "-":
        sys.stdout.buffer.write(result.encode("utf8"))
    else:
        with Path(args.out).open("x", encoding="utf8", newline="\n") as out:
            out.write(result)


if __name__ == "__main__":
    main()
