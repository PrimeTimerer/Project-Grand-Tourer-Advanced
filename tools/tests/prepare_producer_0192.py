"""Extract the exact img249 loop and splice the candidate in a fixture copy."""
import argparse
import hashlib
from pathlib import Path
import re

FUNCTION = "jobmod_9039b3cc346b_e0030_spu_func_00012F50"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lift", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    lift = args.lift.read_text(encoding="utf-8")
    match = re.search(rf"^void {FUNCTION}\(spu_context\* ctx\) \{{\n.*?^\}}",
                      lift, re.MULTILINE | re.DOTALL)
    if not match or "goto loc_00012F50;" not in match[0] or "SPU_RET(ctx);" not in match[0]:
        parser.error("img249 12F50 lifted loop not found")
    if hashlib.sha256(match[0].encode()).hexdigest() != "464609ad341242035337425c067e9b49c9998ebf432f2a5dbfbe596624495d34":
        parser.error("changed producer")
    original = match[0].replace("void " + FUNCTION, "static void producer_lifted", 1)
    staged = original.replace("producer_lifted", "producer_staged", 1)
    staged = staged.replace("{\n", "{\n    if (gt6_img249_producer_12f50(ctx)) {\n"
                            "        ++producer_admitted;\n        SPU_RET(ctx);\n    }\n", 1)
    with args.output.open("x", encoding="utf8", newline="\n") as fp:
        fp.write(original + "\n" + staged + "\n")


if __name__ == "__main__":
    main()
