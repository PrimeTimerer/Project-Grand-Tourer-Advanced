#!/usr/bin/env python3
"""[GT6 0283] tools/spu_tour5_codegen.py — Reversible GT5/Tourline-5-inspired SPU codegen optimizer.

Inspired by Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5, MIT License,
scripts/spu_ib_direct.py and scripts/spu_w6_merge.py), adapted cleanly to GT6's lifted SPU job
modules (spu_jobs/*/spu_recomp.c) without modifying ps3recomp/ runtime internals:

  1. Pass 1 (ib-direct):
     Replaces intra-TU `spu_indirect_branch(ctx); spu_drain_call` calls with a TU-local
     `<mod>_ib_direct(ctx)` direct switch dispatcher backed by that module's own
     `spu_function_table`, guarded by exact overlay/IRQ/diagnostic invariants and an
     instant `SPU_IB_DIRECT=0` rollback switch (plus automatic fallback to `spu_indirect_branch`).

  2. Pass 2 (bb-merge):
     Inlines pure, strictly forward, acyclic, single-SPU_DIRECT-predecessor basic blocks
     at their sole `SPU_DIRECT` call site inside the same TU, eliminating LLVM `musttail`
     register-allocation barriers so `ctx->gpr[]` stays live in host XMM/YMM registers across
     multi-block chains. Preserves `PS3_SPU_DIRECT=0` and all SPU diagnostics via an `else`
     fallback to the original `SPU_DIRECT`, leaves all `spu_function_table` symbols intact,
     and skips every function touched by GT6 native hooks (`GT6_NATIVE_*` / `g_gt6p_*`).

Usage:
  py tools/spu_tour5_codegen.py --stats
  py tools/spu_tour5_codegen.py --apply
  py tools/spu_tour5_codegen.py --check
  py tools/spu_tour5_codegen.py --revert
"""
from __future__ import annotations

import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SPU_JOBS_DIR = ROOT / "spu_jobs"
JOBMODS_REG = SPU_JOBS_DIR / "jobmods_register.c"

IB_BEGIN = "/* [GT6 0283 TOUR5 IB-DIRECT BEGIN] */"
IB_END = "/* [GT6 0283 TOUR5 IB-DIRECT END] */"
IB_FWD_TAG = "/* [GT6 0283 TOUR5 IB-DIRECT FWD] */"
BB_BEGIN_RE = re.compile(r"/\* \[GT6 0283 BB-MERGE BEGIN (0x[0-9A-Fa-f]+) (\w+)\] \*/.*?/\* \[GT6 0283 BB-MERGE END\] \*/", re.S)

FUNC_DEF_RE = re.compile(
    r"^void (\w+_spu_func_([0-9A-Fa-f]+))\(spu_context\* ctx\) \{\r?\n(.*?)^\}\r?$",
    re.M | re.S,
)
SPU_DIRECT_RE = re.compile(r"\{ SPU_DIRECT\(ctx, (0x[0-9A-Fa-f]+), (\w+)\); \}")
DIRECT_CALL_RE = re.compile(r"(\w+_spu_func_[0-9A-Fa-f]+)\(ctx\); spu_drain_call")
TABLE_ENTRY_RE = re.compile(r"\{\s*(0x[0-9A-Fa-f]+)u,\s*(\w+_spu_func_[0-9A-Fa-f]+),")
IB_CALL_RE = re.compile(r"spu_indirect_branch\(ctx\); spu_drain_call")

FORBIDDEN_IN_PURE_BB = (
    "GT6_NATIVE",
    "gt6_native",
    "g_gt6p_",
    "g_spu_intsw",
    "int_enable",
    "spu_stop",
    "spu_halt",
    "spu_wrch",
    "spu_rdch",
    "spu_rchcnt",
    "spu_indirect_branch",
    "_ib_direct(",
    "spu_drain_call",
    "goto ",
    "loc_",
    "uint32_t _tg",
    "int32_t _si",
)

TERMINATOR_TAIL_RE = re.compile(
    r"(?:\{ SPU_DIRECT\(ctx, 0x[0-9A-Fa-f]+, \w+\); \}|SPU_RET\(ctx\);|SPU_RET_REG\(ctx, \d+\);)\s*$"
)


def load_image_ids() -> dict[str, int]:
    txt = JOBMODS_REG.read_text(encoding="utf-8", errors="replace")
    return {
        mod: int(img_id)
        for img_id, mod in re.findall(r"spu_begin_image\((\d+)\);\s*(\w+)_spu_recomp_register\(\);", txt)
    }


def revert_text(txt: str) -> str:
    # 1. Restore BB merges back to exact original `{ SPU_DIRECT(ctx, PC, FN); }`
    txt = BB_BEGIN_RE.sub(lambda m: f"{{ SPU_DIRECT(ctx, {m.group(1)}, {m.group(2)}); }}", txt)
    # 2. Restore IB direct calls back to `spu_indirect_branch(ctx); spu_drain_call`
    txt = re.sub(
        r"\w+_ib_direct\(ctx\); /\*GT6_0283_IB\*/ spu_drain_call",
        "spu_indirect_branch(ctx); spu_drain_call",
        txt,
    )
    # 3. Remove IB-direct helper block and forward decl
    txt = re.sub(re.escape(IB_BEGIN) + r".*?" + re.escape(IB_END) + r"\r?\n", "", txt, flags=re.S)
    txt = re.sub(r"^static void \w+_ib_direct\(spu_context\* ctx\); " + re.escape(IB_FWD_TAG) + r"\r?\n", "", txt, flags=re.M)
    return txt


def transform_module(mod: str, img_id: int, raw_txt: str, max_bb_lines: int = 36, max_chain_lines: int = 180) -> tuple[str, dict]:
    # Always start cleanly from un-transformed base so pass is 100% idempotent
    base = revert_text(raw_txt)
    eol = "\r\n" if "\r\n" in base else "\n"

    # Parse all functions & table entries
    funcs: dict[str, tuple[int, str, list[str]]] = {}
    for m in FUNC_DEF_RE.finditer(base):
        fn, hex_addr, body = m.group(1), m.group(2), m.group(3)
        addr = int(hex_addr, 16)
        lines = [ln.rstrip("\r") for ln in body.splitlines() if ln.strip()]
        funcs[fn] = (addr, body, lines)

    table_entries = TABLE_ENTRY_RE.findall(base)

    # Count incoming SPU_DIRECT edges and direct brsl calls
    inc_direct: dict[str, int] = {}
    for m in SPU_DIRECT_RE.finditer(base):
        fn = m.group(2)
        inc_direct[fn] = inc_direct.get(fn, 0) + 1
    direct_calls: dict[str, int] = {}
    for m in DIRECT_CALL_RE.finditer(base):
        fn = m.group(1)
        direct_calls[fn] = direct_calls.get(fn, 0) + 1

    # Identify pure mergeable basic blocks
    pure_bb: set[str] = set()
    for fn, (addr, body, lines) in funcs.items():
        if inc_direct.get(fn, 0) != 1 or direct_calls.get(fn, 0) != 0:
            continue
        if addr <= 0x4030 or len(lines) == 0 or len(lines) > max_bb_lines:
            continue
        if any(tok in body for tok in FORBIDDEN_IN_PURE_BB):
            continue
        if not TERMINATOR_TAIL_RE.search(lines[-1]):
            continue
        pure_bb.add(fn)

    # Pass 2: Merge pure forward acyclic SPU_DIRECT blocks into their sole caller
    merges_done = 0

    def inline_body(caller_addr: int, target_pc: str, target_fn: str, depth: int, budget: list[int], seen: set[str]) -> str | None:
        nonlocal merges_done
        if target_fn not in pure_bb or target_fn in seen or depth > 6:
            return None
        t_addr, _, t_lines = funcs[target_fn]
        if t_addr <= caller_addr:
            return None  # strictly forward only -> acyclic guarantee
        if budget[0] + len(t_lines) > max_chain_lines:
            return None
        budget[0] += len(t_lines)
        seen.add(target_fn)
        merges_done += 1

        out_lines: list[str] = []
        for ln in t_lines:
            def _sub(mm: re.Match) -> str:
                sub_pc, sub_fn = mm.group(1), mm.group(2)
                rep = inline_body(t_addr, sub_pc, sub_fn, depth + 1, budget, seen)
                return rep if rep is not None else mm.group(0)
            out_lines.append(SPU_DIRECT_RE.sub(_sub, ln))

        inner = f"{eol}".join(out_lines)
        guard = (
            f"if (__builtin_expect(g_spu_direct > 0 && (ctx)->steps && "
            f"!g_spu_stack_reset_hint[(({target_pc}u) >> 2) & 1023u] && "
            f"!((ctx)->int_enable && ((ctx)->event_status & (ctx)->event_mask)), 1))"
        )
        body_block = f"{{ {guard} {{ {inner} }} else {{ SPU_DIRECT(ctx, {target_pc}, {target_fn}); }} }}"
        if depth == 1:
            return (
                f"/* [GT6 0283 BB-MERGE BEGIN {target_pc} {target_fn}] */ "
                f"{body_block} "
                f"/* [GT6 0283 BB-MERGE END] */"
            )
        return body_block

    def rewrite_func(m: re.Match) -> str:
        fn, hex_addr, body = m.group(1), m.group(2), m.group(3)
        if fn in pure_bb:
            return m.group(0)  # already merged into its sole forward chain head; keep fallback stub compact
        if any(tok in body for tok in ("GT6_NATIVE", "gt6_native", "g_gt6p_")):
            return m.group(0)
        caller_addr = int(hex_addr, 16)
        caller_lines = [ln for ln in body.splitlines() if ln.strip()]
        budget = [len(caller_lines)]
        seen = {fn}

        def _repl_line(line: str) -> str:
            if "g_spu_intsw" in line or "int_enable" in line:
                return line
            def _repl(mm: re.Match) -> str:
                t_pc, t_fn = mm.group(1), mm.group(2)
                rep = inline_body(caller_addr, t_pc, t_fn, 1, budget, seen)
                return rep if rep is not None else mm.group(0)
            return SPU_DIRECT_RE.sub(_repl, line)

        new_body = "".join(_repl_line(ln) for ln in body.splitlines(keepends=True))
        if new_body == body:
            return m.group(0)
        return f"void {fn}(spu_context* ctx) {{{eol}{new_body}}}"

    out = FUNC_DEF_RE.sub(rewrite_func, base)

    # Pass 1: In-TU IB-direct dispatcher (only when TU actually contains indirect calls)
    ib_sites = len(IB_CALL_RE.findall(out))
    if ib_sites > 0 and table_entries:
        fwd = f"static void {mod}_ib_direct(spu_context* ctx); {IB_FWD_TAG}{eol}"
        inc_anchor = '#include "../../runtime/spu/spu_helpers.h"'
        idx = out.find(inc_anchor)
        if idx >= 0:
            nl = out.find("\n", idx)
            if nl >= 0:
                out = out[:nl + 1] + fwd + out[nl + 1:]

        out = IB_CALL_RE.sub(f"{mod}_ib_direct(ctx); /*GT6_0283_IB*/ spu_drain_call", out)

        cases = []
        seen_addr: set[int] = set()
        for hex_a, fn in table_entries:
            a = int(hex_a, 16)
            if a < 0x4000 or a in (0x3FEC0, 0x3FF00) or a in seen_addr:
                continue
            seen_addr.add(a)
            cases.append(f"        case 0x{a:08X}u: SPU_TAILCALL({fn}(ctx));")
        helper = (
            f"{IB_BEGIN}{eol}"
            f"/* [GT6 0283] In-TU direct indirect-branch dispatch (SPU_IB_DIRECT=0 rollback).{eol}"
            f" * Inspired by Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5, MIT License). */{eol}"
            f"extern int g_spu_native_capture_state;{eol}"
            f"#if defined(__clang__){eol}"
            f"#pragma clang diagnostic push{eol}"
            f"#pragma clang diagnostic ignored \"-Wpedantic\"{eol}"
            f"#endif{eol}"
            f"static void {mod}_ib_direct(spu_context* ctx) {{{eol}"
            f"    static int s_on = -1;{eol}"
            f"    if (__builtin_expect(s_on < 0, 0)) {{{eol}"
            f"        const char* e = getenv(\"SPU_IB_DIRECT\");{eol}"
            f"        int on = !(e && e[0] == '0' && !e[1]);{eol}"
            f"        if (getenv(\"SPU_IBCOV\") || getenv(\"SPU_POLLTRACE\") || getenv(\"YDKJ_POLTRACE\") ||{eol}"
            f"            getenv(\"SPU_JOBTRACE\") || getenv(\"LBP_HLE_JOBDONE\") || getenv(\"SPU_JOBEXEC\") ||{eol}"
            f"            getenv(\"SPU_IRQTRACE\") || getenv(\"SPU_FAST_DISPATCH\")) on = 0;{eol}"
            f"        s_on = on;{eol}"
            f"    }}{eol}"
            f"    const uint32_t pc = ctx->pc & SPU_LS_MASK;{eol}"
            f"    if (__builtin_expect(s_on > 0 && g_spu_direct > 0 && ctx->image_id == {img_id} &&{eol}"
            f"                         !ctx->resident_ovl && !ctx->resident_task && !ctx->resident_code_overflow &&{eol}"
            f"                         !ctx->policy_mode && !ctx->irq_saved &&{eol}"
            f"                         !__atomic_load_n(&g_spu_native_capture_state, __ATOMIC_RELAXED) &&{eol}"
            f"                         !((ctx->int_enable) && (ctx->event_status & ctx->event_mask)) &&{eol}"
            f"                         pc >= 0x4000u && pc != 0x3FEC0u && pc != 0x3FF00u, 1)) {{{eol}"
            f"        ctx->pc = pc;{eol}"
            f"        switch (pc) {{{eol}"
            + f"{eol}".join(cases)
            + f"{eol}        default: break;{eol}"
            f"        }}{eol}"
            f"    }}{eol}"
            f"    spu_indirect_branch(ctx);{eol}"
            f"}}{eol}"
            f"#if defined(__clang__){eol}"
            f"#pragma clang diagnostic pop{eol}"
            f"#endif{eol}"
            f"{IB_END}{eol}"
        )
        # Insert helper right before `<mod>_spu_recomp_register`
        reg_anchor = f"void {mod}_spu_recomp_register("
        ridx = out.find(reg_anchor)
        if ridx >= 0:
            out = out[:ridx] + helper + out[ridx:]
        else:
            out = out + helper

    stats = {
        "funcs": len(funcs),
        "pure_bb": len(pure_bb),
        "merges": merges_done,
        "ib_sites": ib_sites,
        "ib_cases": len(table_entries) if ib_sites > 0 else 0,
    }
    return out, stats


def main() -> int:
    ap = argparse.ArgumentParser()
    grp = ap.add_mutually_exclusive_group(required=True)
    grp.add_argument("--stats", action="store_true")
    grp.add_argument("--apply", action="store_true")
    grp.add_argument("--check", action="store_true")
    grp.add_argument("--revert", action="store_true")
    args = ap.parse_args()

    img_ids = load_image_ids()
    if len(img_ids) != 56:
        print(f"ERROR: expected 56 jobmods in jobmods_register.c, got {len(img_ids)}", file=sys.stderr)
        return 1

    tot_files = tot_funcs = tot_pure = tot_merges = tot_ib = tot_changed = 0
    bad_check = 0
    for mod, img_id in sorted(img_ids.items()):
        p = SPU_JOBS_DIR / mod / "spu_recomp.c"
        if not p.exists():
            print(f"ERROR: missing {p}", file=sys.stderr)
            return 1
        raw = p.read_text(encoding="utf-8", errors="replace")
        tot_files += 1
        if args.revert:
            rev = revert_text(raw)
            if rev != raw:
                p.write_text(rev, encoding="utf-8", newline="")
                tot_changed += 1
            continue

        new_txt, st = transform_module(mod, img_id, raw)
        tot_funcs += st["funcs"]
        tot_pure += st["pure_bb"]
        tot_merges += st["merges"]
        tot_ib += st["ib_sites"]

        if args.apply:
            # Self-verify exact roundtrip before writing!
            if revert_text(new_txt) != revert_text(raw):
                print(f"ERROR: roundtrip mismatch on {mod}!", file=sys.stderr)
                return 2
            if new_txt != raw:
                p.write_text(new_txt, encoding="utf-8", newline="")
                tot_changed += 1
        elif args.check:
            if new_txt != raw:
                print(f"OUT-OF-DATE: {p.relative_to(ROOT)}", file=sys.stderr)
                bad_check += 1

    if args.revert:
        print(f"[spu_tour5_codegen] reverted {tot_changed}/{tot_files} spu_jobs modules")
        return 0
    print(
        f"[spu_tour5_codegen] modules={tot_files} funcs={tot_funcs} pure_bb={tot_pure} "
        f"bb_merges={tot_merges} ib_direct_sites={tot_ib} changed={tot_changed}"
    )
    if args.check and bad_check:
        print(f"CHECK FAILED: {bad_check} files out of date", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
