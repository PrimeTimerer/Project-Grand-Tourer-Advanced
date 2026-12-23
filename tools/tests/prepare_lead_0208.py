"""Stage the pinned img249 producer handoff and extract its integer startup slice."""
import argparse
from hashlib import sha256
from pathlib import Path
import re
import sys

sys.dont_write_bytecode = True
import prepare_pipeline_0204 as pipeline

IMAGE = "2aa6811d5703c0394138372ab9a6c708cbbf5fcf328f8753c6b4b8a99d04fd83"
PREFIX = pipeline.prior.body192.PREFIX
TRACKS = (("13080",), ("13598", "13670"))
INTEGER = {"spu_ai", "spu_a", "spu_sf", "spu_rotmi", "spu_shli",
           "spu_il", "spu_ila", "spu_ilhu", "spu_iohl", "spu_shufb"}
SNAPSHOTS = {"ctx->gpr[6]._u32[0] + " + addr: 7+i
             for i, addr in enumerate(("0x0", "0x10", "0x20", "0x30"))}
SNAPSHOTS.update({"0x165A0": 11, "0x165B0": 12})


def anchor(pc):
    return f"void {PREFIX}{pc}(spu_context* ctx) {{\n"


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError("missing or ambiguous img249 0208 anchor: " + old)
    return text.replace(old, new)


def prelude(raw, track):
    return [line.strip() for pc in track
            for line in raw.split(anchor(pc))[1].split("\n}")[0].splitlines()]


def startup(raw, generated, pc, track):
    owner = generated.split("static void pipe204_packet_", 1)[0]
    written = set(map(int, re.findall(r"g\[(\d+)\]=r\d+;", owner)))
    live = set(map(int, re.findall(r"memcmp\(a\+(\d+),b\+", generated)))
    cursors = {6, 55, 68} if pc == "13220" else {2, 37, 38}
    if not cursors <= live & written or max(live | written) >= 80:
        raise ValueError("changed loop storage or induction set")
    required = live - written | cursors
    selected = []
    for line in reversed(prelude(raw, track)):
        match = pipeline.ASSIGN.fullmatch(line)
        if not match:
            if line.startswith(("/* ", "{ SPU_DIRECT(", "if (ctx->gpr[")):
                continue
            raise ValueError("unverified startup statement: " + line)
        dst, op, args = int(match[1]), match[2], match[3]
        if dst not in required:
            continue
        required.remove(dst)
        if op == "spu_ls_read128":
            if not args.startswith("ctx, ") or args[5:] not in SNAPSHOTS:
                raise ValueError("unsealed startup read: " + line)
            value = f"input[{SNAPSHOTS[args[5:]]}]"
        else:
            if op not in INTEGER:
                raise ValueError("non-integer startup dependency: " + line)
            required.update(map(int, pipeline.GPR.findall(args)))
            value = f"{op}({args.replace('ctx->gpr', 'g')})"
        selected.append(f"    g[{dst}]={value};")
    if required != {3, 4, 5} or len(selected) != (35 if pc == "13220" else 37):
        raise ValueError(f"changed startup slice for {pc}: {required}, {len(selected)}")
    code = [f"static void pipe208_startup_{pc}(u128* g,const u128* input) {{",
            "    memcpy(g+3,input+3,3u*sizeof(u128));",
            *reversed(selected), "}",
            f"static int pipe208_finish_{pc}(u128* dst,const u128* src,int verify) {{"]
    ranges = []
    for reg in sorted(written):
        if ranges and reg == ranges[-1][1]:
            ranges[-1][1] += 1
        else:
            ranges.append([reg, reg + 1])
    ranges = [(start, (end-start)*16) for start, end in ranges]
    code += ["    if (verify) return " + " &&\n        ".join(
        f"!memcmp(dst+{start},src+{start},{size}u)" for start, size in ranges) + ";"]
    code += [f"    memcpy(dst+{start},src+{start},{size}u);" for start, size in ranges]
    return "\n".join(code + ["    return 1;", "}", ""])


def augment(raw, staged):
    if sha256(raw.encode("utf8")).hexdigest() != IMAGE:
        raise ValueError("unverified img249 image for 0208")
    for (pc, _, _, _, digest), track in zip(pipeline.prior.body192.TRACKS, TRACKS):
        loop = pipeline.prior.body192.find_loop(raw, pc, digest)[1]
        generated = pipeline.generate(loop, pc)
        marker = f"static const gt6_pipe_ops204 pipe204_ops_{pc}={{"
        staged = once(staged, marker, startup(raw, generated, pc, track) + marker)
        member = f"pipe204_packet_{pc},pipe204_owner_{pc},pipe204_entry_{pc}"
        staged = once(staged, member, member + f",\n    pipe208_startup_{pc},pipe208_finish_{pc}")
    return staged


def transform(raw):
    staged = augment(raw, pipeline.transform(raw))
    entry = anchor("099D0")
    staged = once(staged, entry, '#define GT6_PIPE208_GENERATED 1\n'
                  '#include "gt6_pipeline_0204.h"\n' + entry)
    call = "        ctx->gpr[0] = spu_link(0x9A38);"
    return once(staged, call,
                "#if GT6_PIPE204_ACTIVE\n        gt6_pipe208_offer(ctx);\n#endif\n" + call)


def fixture(raw, previous):
    staged = augment(raw, previous)
    staged = "#define GT6_PIPE208_GENERATED 1\n" + staged
    for (pc, _, _, _, _), track in zip(pipeline.prior.body192.TRACKS, TRACKS):
        code = []
        for line in prelude(raw, track):
            if pipeline.ASSIGN.fullmatch(line):
                code.append(line)
        # The synthetic owners always have a nonzero vector count, so they
        # exercise the exact taken integer and FP startup instructions.
        staged += f"\nstatic void test_pipe_startup_{pc}(spu_context* ctx) {{\n    "
        staged += "\n    ".join(code) + "\n}\n"
    return staged


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", action="store_true", required=True)
    parser.add_argument("lift", type=Path)
    parser.add_argument("out")
    args = parser.parse_args()
    if args.out != "-" and Path(args.out).resolve() == args.lift.resolve():
        parser.error("the staged output must be distinct from the lift")
    try:
        staged = transform(args.lift.read_text(encoding="utf8"))
    except ValueError as exc:
        parser.error(str(exc))
    if args.out == "-":
        sys.stdout.buffer.write(staged.encode("utf8"))
    else:
        with Path(args.out).open("x", encoding="utf8", newline="\n") as file:
            file.write(staged)


if __name__ == "__main__":
    main()
