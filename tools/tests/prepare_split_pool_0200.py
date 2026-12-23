"""Extract raw and staged rewrite loops into a disposable fixture."""
import argparse
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
import prepare_body_0192 as body
import prepare_spuprod_0194 as producer


def extract(source, address, tail, name):
    symbol = body.PREFIX + address
    pattern = rf"^void {symbol}\(spu_context\* ctx\) (\{{\n.*?^\}})"
    matches = list(re.finditer(pattern, source, re.MULTILINE | re.DOTALL))
    if len(matches) != 1 or body.PREFIX + tail not in matches[0][1]:
        raise ValueError(f"unexpected loop or continuation at {address}")
    code = matches[0][1].replace(body.PREFIX + tail, f"finish_split_{tail}")
    return f"static void {name}_{address}(spu_context* ctx) {code}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output_directory", type=Path)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    lift = root / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c"
    raw = lift.read_text(encoding="utf-8")
    staged = producer.transform(raw, True)
    segments = []
    for address, tail, _, _, _ in body.TRACKS:
        segments.append(extract(raw, address, tail, "raw_split"))
        staged_loop = extract(staged, address, tail, "staged_split")
        if f"gt6_job200_ready(ctx, 0x{address}u);" not in staged_loop:
            raise ValueError(f"required prefix hook absent at {address}")
        segments.append(staged_loop)
    with (args.output_directory / "prefix200.inc").open("x", encoding="utf-8", newline="\n") as out:
        out.write("\n\n".join(segments) + "\n")


if __name__ == "__main__":
    main()
