"""Build only the audited 11B30 lift/native differential fixture."""
import argparse
import hashlib
from pathlib import Path
import re

PREFIX = "jobmod_9039b3cc346b_e0030_spu_func_000"
PCS = ("11B30", "11B58", "11C38", "11D10", "11E18", "12050", "12088", "12118")
PACK_DIGEST = "6f3b41c059a88192f369bc51fdbb9cc23a51bd78ec46de16568dc87c922989b6"
UNPACK_DIGEST = "6e333c508e1d67cc2f241fe49e556e88178691725639877bffa181c345375188"
HARNESS_DIGEST = "402db2c0cf8ac8324daacf1b50fe37f863a0701e2951a18c3b3eca7fe0155ceb"
TEST = Path(__file__).with_name("test_native_smoothmesh.c")
FALLBACK = "/* GT6_PDI_LEAF_00011E18_ORIGINAL_FALLBACK */"
HOOKS = {
    "11B30": "        if (gt6_native_smoothmesh_11B30(ctx)) { SPU_RET(ctx); }   /* GT6_NATIVE_SMOOTHMESH */\n",
    "11C38": "        if (gt6_native_smoothmesh_11C38(ctx)) { "
             f"SPU_DIRECT(ctx, 0x11D10, {PREFIX}11D10); }}   /* GT6_NATIVE_SMOOTHMESH */\n",
}


def digest(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def proto(pc):
    return f"void {PREFIX}{pc}(spu_context* ctx)"


def original(lift, pc):
    head = proto(pc) + " {\n"
    if lift.count(head) != 1:
        raise ValueError(f"11B30 fixture missing or duplicate original at {pc}")
    start = lift.index(head)
    end = lift.index("\n}\n", start) + 3
    body = lift[start + len(head):end]
    hook = HOOKS.get(pc)
    if hook and body.startswith(hook):
        body = body[len(hook):]
    if pc == "11E18" and FALLBACK in body:
        if body.count(FALLBACK) != 1:
            raise ValueError("11E18 duplicate lifted fallback")
        body = body.split(FALLBACK, 1)[1].lstrip("\n")
    return head + body


def section(source, start, end):
    if source.count(start) != 1 or source.count(end) != 1:
        raise ValueError("11B30 fixture harness boundary changed")
    a = source.index(start)
    return source[a:source.index(end, a)]


def generate(lift, test):
    bodies = {pc: original(lift, pc) for pc in PCS}
    if digest("".join(bodies[pc] for pc in PCS if pc != "11C38")) != UNPACK_DIGEST:
        raise ValueError("11B30 lift differs from audited chain")
    if digest(bodies["11C38"]) != PACK_DIGEST:
        raise ValueError("11C38 lift differs from audited pack body")
    references = set(re.findall(re.escape(PREFIX) + r"([0-9A-F]{5})", "".join(bodies.values())))
    if references != set(PCS):
        raise ValueError("11B30 fixture has unexpected call graph")
    header = section(test, "#include <windows.h>", "static volatile unsigned continuation158;")
    helpers = section(test, "#define VERIFY", "static const uint32_t edge[]")
    cases = section(test, "static const uint8_t k_16500[96]", "static void unpack_11b30_bench(")
    if digest(header + helpers + cases) != HARNESS_DIGEST:
        raise ValueError("11B30 fixture harness differs from the reviewed 5000-case test")

    lift_test = ("".join(proto(pc) + ";\n" for pc in PCS) +
                 "".join(bodies.values())).replace(PREFIX, "unpack_")
    installed = (bodies["11B30"]
                 .replace(proto("11B30") + " {\n", proto("11B30") + " {\n" + HOOKS["11B30"], 1)
                 .replace(PREFIX + "11B30", "installed_unpack_11B30")
                 .replace(PREFIX, "unpack_"))
    setup = """int gt6_native_smoothmesh_11B30(spu_context*);
static spu_context state, a, b;
static unsigned trial, rng = 0x91233u;
static int disabled;
"""
    main = """
int main(int argc, char** argv)
{
    if (argc != 1 && (argc != 2 || strcmp(argv[1], "--11b30"))) return 2;
    const unsigned init = _mm_getcsr();
    const char* mode = getenv("GT6_NATIVE_SMOOTHMESH");
    disabled = mode && !strcmp(mode, "0");
    state.ls = state.ls_store;
    for (unsigned i = 0; i < SPU_LS_SIZE; ++i) state.ls[i] = (unsigned char)rnd();
    unpack_11b30_cases(1);
    _mm_setcsr(init);
    return 0;
}
"""
    return ("/* Isolated original vs installed 11B30 differential fixture. */\n"
            + header + setup + lift_test + installed + helpers + cases + main)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("lift", type=Path)
    parser.add_argument("outdir", type=Path)
    args = parser.parse_args()
    try:
        result = generate(args.lift.read_text(encoding="utf-8"), TEST.read_text(encoding="utf-8"))
        args.outdir.mkdir(parents=True, exist_ok=True)
        with (args.outdir / "unpack_0195.c").open("x", encoding="ascii", newline="\n") as target:
            target.write(result)
    except (OSError, ValueError) as error:
        parser.error(str(error))
