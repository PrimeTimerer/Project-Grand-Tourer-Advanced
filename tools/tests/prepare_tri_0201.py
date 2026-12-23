"""Extract the two real img224 blocks from the immutable lift and its staged copy."""
from pathlib import Path
import re
import sys
sys.dont_write_bytecode = True
from prepare_img224_0195 import transform

PREFIX = "jobmod_a8dec1c06729_e0030_spu_func_0000"


def extract(source, name):
    chunks = []
    for pc in ("68A0", "6970"):
        decl = f"void {PREFIX}{pc}(spu_context* ctx) {{\n"
        if source.count(decl) != 1:
            raise ValueError("ambiguous block " + pc)
        a = source.index(decl)
        chunks.append("static " + source[a:source.index("\n}", a)+2])
    code = "\n".join(chunks)
    code = code.replace(PREFIX+"6978", "exit201").replace(PREFIX, name)
    if code.count("SPU_DIRECT(") != 4 or "SPU_DIRECT(ctx, 0x68A0," not in code:
        raise ValueError("unreviewed edge")
    return (f"static void {name}6970(spu_context* ctx);\n" +
            re.sub(r"(\(spu_context\* ctx\) \{\n)", r"\1        TRI_ENTER201();\n", code))


def main():
    root = Path(__file__).resolve().parents[2]
    lift = root/"spu_jobs/jobmod_a8dec1c06729_e0030/spu_recomp.c"
    raw = lift.read_text(encoding="utf-8")
    staged = transform(raw, True)
    token = "gt6_tri201_prefix(ctx)"
    if staged.count(token) != 1 or token in transform(raw + "\n", True):
        raise ValueError("unbound hook")
    target = Path(sys.argv[1])/"tri201.inc"
    with target.open("x", encoding="ascii", newline="\n") as stream:
        stream.write(extract(raw, "raw_") + "\n" + extract(staged, "fast_") + "\n")
    print("TRI_0201 RAW=2 STAGED=2 MUTATION_REFUSED=1")


if __name__ == "__main__":
    main()
