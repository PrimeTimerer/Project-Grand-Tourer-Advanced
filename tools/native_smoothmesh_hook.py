#!/usr/bin/env python3
"""Install guarded SmoothMesh loops and interpolation entries, or restore the lift.
--fixture PATH emits the original bodies and an installed copy of the two new
pairs for differential and timing tests. Preserve all unrelated source bytes.
"""
import argparse
import hashlib
import sys
from pathlib import Path

MODULE = "jobmod_9039b3cc346b_e0030"
SOURCE = Path(__file__).resolve().parents[1] / "spu_jobs" / MODULE / "spu_recomp.c"
PREFIX = MODULE + "_spu_func_000"
PCS = "11010 11298 114C0 11548 11590 115C0 11628 11690 11698 116C0 11738 11750 117A8".split()
DIGEST = "0ef00c2ef349e73157317f7d4a0d6555c83ba50bb9b97acc4723165e35428c54"


def proto(pc):
    return f"void {PREFIX}{pc}(spu_context* ctx)"


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--source", type=Path, default=SOURCE)
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true")
    mode.add_argument("--restore", action="store_true")
    mode.add_argument("--fixture", type=Path, metavar="PATH")
    args = ap.parse_args()
    path = args.source
    raw = path.read_bytes()
    nl = "\r\n" if b"\r\n" in raw else "\n"
    text = raw.decode("utf-8")
    inserts = []
    original = text
    for pc in ("11590", "11698", "11298", "11548"):
        fn = "gt6_native_smoothmesh_" + pc
        head = proto(pc) + " {" + nl
        hook = (f"int {fn}(spu_context* ctx);{nl}" + head +
                f"        if ({fn}(ctx)) {{ SPU_RET(ctx); }}   /* GT6_NATIVE_SMOOTHMESH */{nl}")
        if text.count(head) != 1 or text.count(fn) != 2 * text.count(hook):
            raise ValueError(f"missing, duplicated or partial hook at {pc}")
        inserts.append((head, hook))
        original = original.replace(hook, head)
    if "GT6_NATIVE_SMOOTHMESH" in original or "gt6_native_smoothmesh_" in original:
        raise ValueError("unknown hook fragment")
    plain = original.replace("\r\n", "\n")
    start = plain.index(proto(PCS[0]) + " {")
    end = plain.index("\n}\n", plain.index(proto(PCS[-1]) + " {")) + 3
    body = plain[start:end]
    if hashlib.sha256(body.encode()).hexdigest() != DIGEST:
        raise ValueError("lift differs from audited bodies, refusing to edit")
    applied = original
    for head, hook in inserts:
        applied = applied.replace(head, hook)
    # Accept only the complete previous two-hook installation as an upgrade.
    prior = original
    for head, hook in inserts[:2]:
        prior = prior.replace(head, hook)
    if text not in (original, prior, applied):
        raise ValueError("incomplete installation, refusing mixed state")
    if args.fixture:
        with args.fixture.open("x", encoding="ascii", newline="\n") as out:
            out.write("".join(proto(pc) + ";\n" for pc in PCS) + body)
            pairs = "".join(proto(pc) + ";\n" for pc in PCS[:4])
            pairs += body[:body.index(proto("11590") + " {")]
            for head, hook in inserts[2:]:
                pairs = pairs.replace(head.replace(nl, "\n"), hook.replace(nl, "\n"))
            out.write(pairs.replace(PREFIX, "installed_"))
        print("fixture", DIGEST)
        return 0
    if args.check:
        print("four in place" if text == applied else "not installed")
        return int(text != applied)
    result = original if args.restore else applied
    if text != result:
        if path.read_bytes() != raw:
            raise ValueError("concurrent source change")
        path.write_bytes(result.encode("utf-8"))
    print("restored" if args.restore else "applied")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
