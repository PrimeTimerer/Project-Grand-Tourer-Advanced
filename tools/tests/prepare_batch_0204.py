"""Extract the existing pinned split oracle and adapt its owner fixture."""
import argparse
from pathlib import Path
import sys

sys.dont_write_bytecode = True
import prepare_split_pool_0200 as split
import prepare_pipeline_0204 as pipeline


def write_new(out, name, source):
    with (out / name).open("x", encoding="utf8", newline="\n") as file:
        file.write(source)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    opt = parser.parse_args()
    tests = Path(__file__).resolve().parent
    root = tests.parents[1]
    path = root / "spu_jobs/jobmod_9039b3cc346b_e0030/spu_recomp.c"
    raw = path.read_text(encoding="utf8")
    staged = split.producer.transform(raw, True)
    bodies = []
    for pc, tail, _, _, _ in split.body.TRACKS:
        if staged.count(f"gt6_job200_ready(ctx, 0x{pc}u);") != (3 if pc == "13220" else 2):
            raise ValueError("missing validated split hooks")
        bodies.extend((split.extract(raw, pc, tail, "raw_split"),
                       split.extract(staged, pc, tail, "staged_split")))
    write_new(opt.out, "prefix200.inc", "\n\n".join(bodies) + "\n")
    full = pipeline.transform(raw)
    start = full.index('#include "gt6_pipeline_0204.h"')
    end = full.index("void " + split.body.PREFIX + "13220(", start)
    new = [full[start:end]]
    for pc, tail, _, _, _ in split.body.TRACKS:
        new.append(split.extract(full, pc, tail, "pipe_split"))
    write_new(opt.out, "pipeline204.inc", "\n".join(new) + "\n")
    text = (tests / "test_split_pool_0200.c").read_text(encoding="utf8")
    text = text.replace("GT6_JOB_PREFIX_0200", "GT6_JOB_BATCH_0204").replace("sm_prefix200_stats", "sm_batch204_stats")
    text = text.replace('#include "../../src/gt6_img249_0194.h"', '#include "gt6_img249_0194.h"')
    text = text.replace("PREFIX200", "BATCH204").replace("SPLIT_POOL_0200", "BATCH_ORACLE_0204")
    if text.count("int main(void)") != 1:
        raise ValueError("split fixture entry changed")
    write_new(opt.out, "batch_oracle_0204.c", text)
    write_new(opt.out, "batch_source_0204.inc", text.replace("int main(void)", "int batch_oracle204(void)"))

    text, marker, _ = (tests / "test_upper_0202.c").read_text(encoding="utf8").partition("int main(void)")
    if not marker:
        raise ValueError("owner fixture entry changed")
    for old, new in {
        "(count >> 2) - 16u": "(count >> 2) - prefix204 / 4u",
        "UPPER188_IN + 64u * stride": "UPPER188_IN + prefix204 * stride",
        "fused ? 64u : 32u": "fused ? prefix204 : 32u",
        "i = 64u; i < count": "i = prefix204; i < count",
        "63u * stride": "(prefix204 - 1u) * stride",
    }.items():
        if old not in text:
            raise ValueError("owner fixture changed: " + old)
        text = text.replace(old, new)
    write_new(opt.out, "batch_owner_0204.inc", text)


if __name__ == "__main__":
    main()
