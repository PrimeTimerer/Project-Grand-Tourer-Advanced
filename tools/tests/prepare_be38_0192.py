"""Extract the audited relocated BE38 lift and its actual installed hook."""

import argparse
import hashlib
from pathlib import Path


PREFIX = "jobmod_9039b3cc346b_e0030_spu_func_000"
NAME = PREFIX + "0BE38"
HEAD = f"void {NAME}(spu_context* ctx) {{\n"
DECL = "int gt6_native_smoothmesh_0BE38(spu_context* ctx);\n"
HOOK = ("        if (gt6_native_smoothmesh_0BE38(ctx)) { SPU_DIRECT(ctx, 0xC158, "
        f"{PREFIX}0C158); }}   /* GT6_NATIVE_SMOOTHMESH */\n")
DIGEST = "7d5398fdcb28bcf696f914007a43c6af0bf31d23a658b7120a925f6dd0d53ecd"


def prepare(source, outdir):
    text = source.read_text(encoding="utf-8")
    start = text.index(HEAD)
    end = text.index("\n}\n", start) + 3
    installed = text[start:end]
    if (text.count(HEAD) != 1 or text[start - len(DECL):start] != DECL or
            not installed.startswith(HEAD + HOOK) or installed.count(HOOK) != 1):
        raise ValueError("missing, duplicated or modified BE38 hook")
    original = HEAD + installed[len(HEAD + HOOK):]
    actual = hashlib.sha256(original.encode("ascii")).hexdigest()
    if actual != DIGEST:
        raise ValueError(f"BE38 lift differs from audited body: {actual}")
    fixture = original + DECL + installed.replace(NAME, "installed_0BE38", 1)
    with (outdir / "be38_0192.inc").open("x", encoding="ascii", newline="\n") as stream:
        stream.write(fixture)
    print(f"BE38 fixture SHA256={actual}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("outdir", type=Path)
    args = parser.parse_args()
    try:
        prepare(args.source, args.outdir)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
