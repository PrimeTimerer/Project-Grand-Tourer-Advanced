"""Extract the production entry pair for a bounded, standalone fixture."""

import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from optimize_spu_div_0183 import SIGNATURE, SOURCE


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    source = SOURCE.read_text(encoding="utf-8")
    start = source.index("/* GT6_SPU_DIV_0183 BEGIN helper */")
    end = source.index(f"{SIGNATURE}00013268(", start)
    args.output.write_text(source[start:end], encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
