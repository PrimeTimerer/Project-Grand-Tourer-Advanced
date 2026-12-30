#!/usr/bin/env python3
"""[GT6 0234] tools/gt6_spu_inline_lift.py - Whole-job SPU CFG fusion,
local-register promotion, and direct-LS lifting.

Inspired by SamiEnazi/infamous2-port (natives/spu/gen/inline_lift.py),
adapted to GT6's lifted spu_jobs/*/spu_recomp.c syntax.

Reverts [GT6 0283 BB-MERGE] wrappers in-memory so it always sees clean atomic
basic blocks, discovers self-contained hot CFG regions (loop SCCs and
multi-block DAGs reachable via intra-module SPU_DIRECT edges), and inside
each promoted region:
  1. Converts intra-region SPU_DIRECT edges into `goto loc_ADDR;`.
  2. Promotes all referenced `ctx->gpr[K]` into `u128 rK = ctx->gpr[K];`
     locals, flushing modified registers on exit paths and reloading around
     external calls (`brsl` / `bisl`).
  3. Replaces `spu_ls_read128`/`spu_ls_write128` with fast `NLQ_0234`/
     `NSQ_0234` direct-LS helpers over `uint8_t* ls = ctx->ls;` with
     identical `& 0x3FFF0u` masking and big-endian <-> little-endian order.
  4. Wraps region entry with `gt6_spu_promote_0234_on()` (`GT6_SPU_PROMOTE_0234`,
     default ON `1`, `=0` runs the original basic block fallback).

Usage:
  py tools/gt6_spu_inline_lift.py --stats
  py tools/gt6_spu_inline_lift.py --emit-staged <src_spu_recomp.c> --out <dst_spu_recomp.c>
  py tools/gt6_spu_inline_lift.py --verify-unit <src_spu_recomp.c> --out-dir <tmp_dir>
"""
from __future__ import annotations

import argparse
from collections import defaultdict, deque
import hashlib
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
SPU_JOBS_DIR = ROOT / "spu_jobs"

BB_MERGE_RE = re.compile(
    r"/\* \[GT6 0283 BB-MERGE BEGIN (0x[0-9A-Fa-f]+) (\w+)\] \*/.*?/\* \[GT6 0283 BB-MERGE END\] \*/",
    re.S,
)
FUNC_DEF_RE = re.compile(
    r"^void (\w+_spu_func_([0-9A-Fa-f]+))\(spu_context\* ctx\) \{\r?\n(.*?)^\}\r?$",
    re.M | re.S,
)
SPU_DIRECT_RE = re.compile(r"\{ SPU_DIRECT\(ctx, (0x[0-9A-Fa-f]+), (\w+)\); \}")
GPR_RE = re.compile(r"ctx->gpr\[(\d+)\]")
GPR_WRITE_RE = re.compile(r"ctx->gpr\[(\d+)\]\s*=")
LOCAL_GPR_RE = re.compile(r"(?<![A-Za-z0-9_])(r\d+)\._u(32|16)\[0\]")
FP_MODE_RE = re.compile(
    r"(?<![A-Za-z0-9_])(spu_(?:fa|fs|fm|fma|fms|fnms|csflt|cuflt)\()([^;]*?)\);"
)
LOCAL_VAR_RE = re.compile(r"r\d+")

FORBIDDEN_TOKENS = (
    "GT6_NATIVE",
    "gt6_native",
    "g_gt6p_",
    "gt6_ck_",
    "gt6_w2_",
    "gt6_job189",
    "gt6_",
    "pdi_",
    "PDI_",
    "#if",
    "#else",
    "#endif",
    "#define",
    "#include",
    "spu_stop",
    "spu_halt",
    "g_spu_intsw",
    "int_enable",
    "srr0",
    "spu_unsupported",
    "TODO",
    "spu_rdch",
    "spu_wrch",
    "spu_rchcnt",
    "spu_arch_fence",
)
FORBIDDEN_ID_RE = re.compile(r"\b(gpr_\d+|_ls|ls|r\d+)\b")

RE_COMMENT = re.compile(r"^/\*.*?\*/;?$")
RE_LABEL = re.compile(r"^loc_([0-9A-Fa-f]+):$")
RE_ASSIGN = re.compile(r"^ctx->gpr\[(\d+)\] = (?!.*spu_link\()([^;]+);$")
RE_LS_WRITE = re.compile(r"^spu_ls_write128\(ctx, ([^;]+), ctx->gpr\[(\d+)\]\);$")
RE_GOTO = re.compile(
    r"^(?:if \(ctx->gpr\[(\d+)\]\._u(32|16)\[0\] ([!=]=) 0\) )?goto loc_([0-9A-Fa-f]+);$"
)
RE_DIRECT = re.compile(
    r"^(?:ctx->gpr\[(\d+)\] = spu_link\((0x[0-9A-Fa-f]+)\); )?"
    r"(?:if \(ctx->gpr\[(\d+)\]\._u(32|16)\[0\] ([!=]=) 0\) )?"
    r"\{ SPU_DIRECT\(ctx, (0x[0-9A-Fa-f]+), (\w+)\); \}$"
)
RE_RET = re.compile(
    r"^(?:if \(ctx->gpr\[(\d+)\]\._u(32|16)\[0\] ([!=]=) 0\) )?"
    r"(?:\{ )?(SPU_RET\(ctx\)|SPU_RET_REG\(ctx, (\d+)\));(?: \})?$"
)
RE_IB_TAIL = re.compile(
    r"^(?:if \(ctx->gpr\[(\d+)\]\._u(32|16)\[0\] ([!=]=) 0\) \{ )?"
    r"ctx->pc = (ctx->gpr\[(\d+)\]\._u32\[0\]|0x[0-9A-Fa-f]+u?); "
    r"g_spu_trampoline_fn = spu_indirect_branch; return;(?: \})?$"
)
RE_CALL_DIRECT = re.compile(
    r"^ctx->gpr\[(\d+)\] = spu_link\((0x[0-9A-Fa-f]+)\); "
    r"\{ int32_t _si = \(int32_t\)ctx->image_id; ctx->host_depth\+\+; "
    r"(\w+)\(ctx\); spu_drain_call\(ctx, \2\); ctx->host_depth--; spu_img_restore\(ctx, _si\); \}$"
)
RE_CALL_IB = re.compile(
    r"^\{ uint32_t _tg = ctx->gpr\[(\d+)\]\._u32\[0\]; "
    r"ctx->gpr\[(\d+)\] = spu_link\((0x[0-9A-Fa-f]+)\); "
    r"int32_t _si = \(int32_t\)ctx->image_id; ctx->pc = _tg; ctx->host_depth\+\+; "
    r"(\w+)\(ctx\);(?: /\*GT6_0283_IB\*/)? spu_drain_call\(ctx, \3\); "
    r"ctx->host_depth--; spu_img_restore\(ctx, _si\); \}$"
)

ALL_STMT_RES = (
    RE_COMMENT,
    RE_LABEL,
    RE_ASSIGN,
    RE_LS_WRITE,
    RE_GOTO,
    RE_DIRECT,
    RE_RET,
    RE_IB_TAIL,
    RE_CALL_DIRECT,
    RE_CALL_IB,
)

UNCOND_TAIL_RE = re.compile(
    r"^(?:\{ SPU_DIRECT\(|SPU_RET\(ctx\);|SPU_RET_REG\(|goto loc_|"
    r"ctx->pc = .*spu_indirect_branch; return;|"
    r"ctx->gpr\[\d+\] = spu_link\(.*\); \{ SPU_DIRECT\()"
)

TARGET_PATTERNS = (
    "9039b3cc346b",
    "a8dec1c06729",
    "fcf0bbb30f3a",
    "44ed3fe39dae",
    "db01b31036e5",
    "5ea5e0ec1455",
)

PROMOTE_MARKER_BEGIN = "/* [GT6 0234 SPU INLINE LIFT BEGIN] */"
PROMOTE_MARKER_END = "/* [GT6 0234 SPU INLINE LIFT END] */"

HELPER_RUNTIME_BLOCK = """/* [GT6 0234 SPU INLINE LIFT BEGIN] */
#include <stdlib.h>
#if defined(__SSSE3__) && (defined(__x86_64__) || defined(_M_X64))
#include <tmmintrin.h>
#endif

static int g_gt6_spu_promote_0234 = -1;
static inline int gt6_spu_promote_0234_on(void)
{
    int v = __atomic_load_n(&g_gt6_spu_promote_0234, __ATOMIC_RELAXED);
    if (__builtin_expect(v < 0, 0)) {
        const char* e = getenv("GT6_SPU_PROMOTE_0234");
        v = !(e && e[0] == '0' && e[1] == '\\0');
        __atomic_store_n(&g_gt6_spu_promote_0234, v, __ATOMIC_RELAXED);
    }
    return v;
}

static inline int gt6_spu_p234_ctx_ok(const spu_context* ctx)
{
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    if (__builtin_expect(g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0))
        return 0;
#endif
    return __builtin_expect(
        g_spu_direct > 0 && ctx->steps != 0 &&
        !(ctx->int_enable && (ctx->event_status & ctx->event_mask)), 1);
}

#if defined(__clang__) || defined(__GNUC__)
#  define GT6_P234_INLINE static inline __attribute__((always_inline))
#  define GT6_P234_NOINLINE static __attribute__((noinline))
#  ifndef SPU_TAILCALL
#    define SPU_TAILCALL(call) __attribute__((musttail)) return call
#  endif
#else
#  define GT6_P234_INLINE static inline
#  define GT6_P234_NOINLINE static
#  ifndef SPU_TAILCALL
#    define SPU_TAILCALL(call) do { call; return; } while (0)
#  endif
#endif

GT6_P234_INLINE u128 NLQ_0234(const uint8_t* SPU_RESTRICT ls, uint32_t addr)
{
    const uint8_t* p = &ls[addr & 0x3FFF0u];
    u128 v;
#if defined(__SSSE3__) && (defined(__x86_64__) || defined(_M_X64))
    const __m128i shuf = _mm_setr_epi8(
        3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const __m128i m = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), shuf);
    memcpy(&v, &m, 16);
#else
    uint32_t w0, w1, w2, w3;
    memcpy(&w0, p, 4); memcpy(&w1, p + 4, 4);
    memcpy(&w2, p + 8, 4); memcpy(&w3, p + 12, 4);
    v._u32[0] = SPU_BSWAP32(w0); v._u32[1] = SPU_BSWAP32(w1);
    v._u32[2] = SPU_BSWAP32(w2); v._u32[3] = SPU_BSWAP32(w3);
#endif
    return v;
}

GT6_P234_INLINE void NSQ_0234(spu_context* ctx, uint8_t* SPU_RESTRICT ls, uint32_t addr, u128 val)
{
    const uint32_t lsa = addr & 0x3FFF0u;
    uint8_t* p = &ls[lsa];
#if defined(__SSSE3__) && (defined(__x86_64__) || defined(_M_X64))
    const __m128i shuf = _mm_setr_epi8(
        3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    __m128i m;
    memcpy(&m, &val, 16);
    _mm_storeu_si128((__m128i*)p, _mm_shuffle_epi8(m, shuf));
#else
    const uint32_t w0 = SPU_BSWAP32(val._u32[0]), w1 = SPU_BSWAP32(val._u32[1]);
    const uint32_t w2 = SPU_BSWAP32(val._u32[2]), w3 = SPU_BSWAP32(val._u32[3]);
    memcpy(p, &w0, 4); memcpy(p + 4, &w1, 4);
    memcpy(p + 8, &w2, 4); memcpy(p + 12, &w3, 4);
#endif
    spu_ls_code_store_check(ctx, lsa, 16);
}
/* [GT6 0234 SPU INLINE LIFT END] */
"""


def revert_bb_merge(txt: str) -> str:
    return BB_MERGE_RE.sub(
        lambda m: f"{{ SPU_DIRECT(ctx, {m.group(1)}, {m.group(2)}); }}", txt
    )


def _strip_comments(body: str) -> str:
    return re.sub(r"/\*.*?\*/", "", body)


def is_clean_block(addr: int, body: str, lines: list[str]) -> bool:
    if addr <= 0x4030 or not lines:
        return False
    if any(tok in body for tok in FORBIDDEN_TOKENS):
        return False
    if FORBIDDEN_ID_RE.search(_strip_comments(body)):
        return False
    for s in lines:
        if not any(r.fullmatch(s) for r in ALL_STMT_RES):
            return False
    if not UNCOND_TAIL_RE.match(lines[-1]):
        return False
    # Verify every internal goto target exists as a label inside this block
    labels = {m.group(1).upper() for s in lines for m in [RE_LABEL.fullmatch(s)] if m}
    for s in lines:
        mg = RE_GOTO.fullmatch(s)
        if mg and mg.group(4).upper() not in labels:
            return False
    return True


def parse_module(raw_text: str) -> dict:
    """Parse an spu_recomp.c (reverting BB-MERGE in memory) into block & CFG structures."""
    clean_text = revert_bb_merge(raw_text.replace("\r\n", "\n"))
    orig_spans = {}
    for m in FUNC_DEF_RE.finditer(raw_text.replace("\r\n", "\n")):
        addr = int(m.group(2), 16)
        orig_spans[addr] = (m.start(), m.end(), m.group(1), m.group(3))

    mod_name = ""
    blocks = {}
    adj: dict[int, list[int]] = defaultdict(list)
    inc: dict[int, set[int]] = defaultdict(set)

    for m in FUNC_DEF_RE.finditer(clean_text):
        fn, hx, body = m.group(1), m.group(2), m.group(3)
        if not mod_name:
            mod_name = fn.split("_spu_func_")[0]
        addr = int(hx, 16)
        lines = [ln.strip() for ln in body.splitlines() if ln.strip()]
        clean = is_clean_block(addr, body, lines)
        succs = []
        for s in lines:
            md = RE_DIRECT.fullmatch(s)
            if md:
                t = int(md.group(6), 16)
                succs.append(t)
                if t not in adj[addr]:
                    adj[addr].append(t)
                inc[t].add(addr)
        blocks[addr] = {
            "addr": addr,
            "fn": fn,
            "body": body,
            "lines": lines,
            "clean": clean,
            "succs": succs,
        }

    return {
        "mod_name": mod_name,
        "clean_text": clean_text,
        "blocks": blocks,
        "adj": adj,
        "inc": inc,
        "orig_spans": orig_spans,
    }


def _tarjan_sccs(nodes: list[int], adj: dict[int, list[int]], valid: set[int]) -> list[list[int]]:
    sys.setrecursionlimit(max(sys.getrecursionlimit(), len(nodes) + 2048))
    idx = [0]
    stack: list[int] = []
    on_stack: set[int] = set()
    indices: dict[int, int] = {}
    low: dict[int, int] = {}
    sccs: list[list[int]] = []

    def strongconnect(v: int) -> None:
        indices[v] = low[v] = idx[0]
        idx[0] += 1
        stack.append(v)
        on_stack.add(v)
        for w in adj.get(v, ()):
            if w not in valid:
                continue
            if w not in indices:
                strongconnect(w)
                if low[w] < low[v]:
                    low[v] = low[w]
            elif w in on_stack and indices[w] < low[v]:
                low[v] = indices[w]
        if low[v] == indices[v]:
            comp = []
            while True:
                w = stack.pop()
                on_stack.remove(w)
                comp.append(w)
                if w == v:
                    break
            if len(comp) > 1 or (len(comp) == 1 and comp[0] in adj.get(comp[0], ())):
                sccs.append(sorted(comp))

    for v in sorted(nodes):
        if v not in indices:
            strongconnect(v)
    return sccs


def find_regions(
    parsed: dict,
    max_scc_blocks: int = 64,
    max_scc_lines: int = 1500,
    max_dag_blocks: int = 32,
    max_dag_lines: int = 800,
    include_dags: bool = True,
) -> list[dict]:
    blocks = parsed["blocks"]
    adj = parsed["adj"]
    inc = parsed["inc"]
    valid = set(blocks.keys())

    sccs = _tarjan_sccs(list(blocks.keys()), adj, valid)
    regions: list[dict] = []
    used: set[int] = set()

    for comp in sorted(sccs, key=lambda c: c[0]):
        if len(comp) > max_scc_blocks:
            continue
        if not all(blocks[a]["clean"] for a in comp):
            continue
        tot_lines = sum(len(blocks[a]["lines"]) for a in comp)
        if tot_lines > max_scc_lines:
            continue
        cset = set(comp)
        ext_entries = sorted(
            [a for a in comp if inc.get(a, set()) - cset],
            key=lambda a: (-len(inc.get(a, set()) - cset), a),
        )
        entry = ext_entries[0] if ext_entries else comp[0]
        ordered = [entry] + [a for a in comp if a != entry]
        regions.append({"entry": entry, "blocks": ordered, "kind": "loop"})
        used.update(cset)

    if include_dags:
        # Prefer natural function roots (inc == 0 or external non-clean predecessors)
        clean_nodes = sorted(a for a, b in blocks.items() if b["clean"] and a not in used)
        roots = [a for a in clean_nodes if not (inc.get(a, set()) - used)]
        rest = [a for a in clean_nodes if a not in set(roots)]
        for v in roots + rest:
            if v in used:
                continue
            reg = [v]
            rset = {v}
            rlines = len(blocks[v]["lines"])
            q = deque([v])
            while q and len(reg) < max_dag_blocks:
                u = q.popleft()
                for w in adj.get(u, ()):
                    if w in rset or w in used or w not in blocks:
                        continue
                    if w <= u:
                        continue
                    if not blocks[w]["clean"]:
                        continue
                    wlines = len(blocks[w]["lines"])
                    if rlines + wlines > max_dag_lines:
                        continue
                    rset.add(w)
                    reg.append(w)
                    rlines += wlines
                    q.append(w)
            if len(reg) >= 3:
                used.update(rset)
                ordered = [v] + sorted(a for a in reg if a != v)
                regions.append({"entry": v, "blocks": ordered, "kind": "dag"})

    regions.sort(key=lambda r: r["entry"])
    return regions


def _rewrite_expr_ls(expr: str) -> tuple[str, int]:
    """Rewrite spu_ls_read128(ctx, <addr>) -> NLQ_0234(ls, <addr>)."""
    cnt = 0
    out = expr
    needle = "spu_ls_read128(ctx, "
    while needle in out:
        idx = out.index(needle)
        # Find matching closing paren
        depth = 1
        pos = idx + len(needle)
        while pos < len(out) and depth > 0:
            if out[pos] == "(":
                depth += 1
            elif out[pos] == ")":
                depth -= 1
            pos += 1
        if depth != 0:
            raise ValueError(f"Unbalanced parens in LS read: {expr}")
        inner = out[idx + len(needle):pos - 1]
        out = out[:idx] + f"NLQ_0234(ls, {inner})" + out[pos:]
        cnt += 1
    return out, cnt


def _fp_wrap_stmt(stmt: str) -> str:
    """Wrap one register operand in MXCSR-sensitive float ops with spu_lr_fp()."""
    def _one(m: re.Match) -> str:
        args = [a.strip() for a in m.group(2).split(",")]
        regs = [i for i, a in enumerate(args) if LOCAL_VAR_RE.fullmatch(a)]
        if not regs:
            return m.group(0)
        pick = regs[0]
        args[pick] = f"spu_lr_fp({args[pick]})"
        return m.group(1) + ", ".join(args) + ");"

    return FP_MODE_RE.sub(_one, stmt)


def _rewrite_expr_regs(expr: str) -> tuple[str, int]:
    """Replace ctx->gpr[K] -> rK and scalar ._u32[0] / ._u16[0] -> spu_lr_u32/16(rK)."""
    gpr_count = len(GPR_RE.findall(expr))
    s = GPR_RE.sub(lambda m: f"r{m.group(1)}", expr)
    s = LOCAL_GPR_RE.sub(lambda m: f"spu_lr_u{m.group(2)}({m.group(1)})", s)
    if re.search(r"(?<![A-Za-z0-9_])r\d+\._", s):
        raise ValueError(f"Residual member access in promoted expr: {s}")
    return s, gpr_count


def emit_promoted_region(
    parsed: dict,
    region: dict,
    fn_rename: dict[int, str] | None = None,
    fuzz_cap_guard: bool = False,
) -> tuple[str, dict]:
    """Emit promoted C body lines and metrics for one region."""
    blocks = parsed["blocks"]
    rset = set(region["blocks"])
    entry = region["entry"]

    used_regs: set[int] = set()
    written_regs: set[int] = set()
    has_calls = False
    internal_targets: set[int] = set()
    ls_ops = 0
    gpr_refs = 0
    spu_direct_elim = 0

    for addr in region["blocks"]:
        blk = blocks[addr]
        for s in blk["lines"]:
            if RE_COMMENT.fullmatch(s) or RE_LABEL.fullmatch(s):
                continue
            mcd = RE_CALL_DIRECT.fullmatch(s)
            if mcd:
                has_calls = True
                continue
            mci = RE_CALL_IB.fullmatch(s)
            if mci:
                has_calls = True
                used_regs.add(int(mci.group(1)))
                continue
            for m in GPR_RE.finditer(s):
                used_regs.add(int(m.group(1)))
            for m in GPR_WRITE_RE.finditer(s):
                written_regs.add(int(m.group(1)))
            md = RE_DIRECT.fullmatch(s)
            if md:
                tgt = int(md.group(6), 16)
                if tgt in rset:
                    internal_targets.add(tgt)

    used_sorted = sorted(used_regs)
    written_sorted = sorted(written_regs)
    all_written_mask = 0
    for k in written_sorted:
        all_written_mask |= 1 << k

    def _flush_mask(mask: int) -> str:
        return " ".join(f"ctx->gpr[{k}] = r{k};" for k in written_sorted if (mask >> k) & 1)

    # Exact statement-level CFG over (block_addr, stmt_idx) across region R.
    # Models mid-block conditional SPU_DIRECT branches AND intra-block forward/backward
    # loc_XXXX gotos without linear-scan over/under-approximation.
    lbl_pos: dict[int, dict[str, int]] = {}
    for a in region["blocks"]:
        lmap: dict[str, int] = {}
        for idx_s, s in enumerate(blocks[a]["lines"]):
            ml = RE_LABEL.fullmatch(s)
            if ml:
                lmap[ml.group(1).upper()] = idx_s
        lbl_pos[a] = lmap

    stmt_succs: dict[tuple[int, int], list[tuple[int, int]]] = {}
    stmt_eff: dict[tuple[int, int], tuple[int, bool]] = {}
    for a in region["blocks"]:
        blines = blocks[a]["lines"]
        n_lines = len(blines)
        for idx_s, s in enumerate(blines):
            node = (a, idx_s)
            nxt = (a, idx_s + 1) if (idx_s + 1) < n_lines else None
            mg = RE_GOTO.fullmatch(s)
            if mg:
                t_node = (a, lbl_pos[a][mg.group(4).upper()])
                succs = [t_node]
                if mg.group(1) is not None and nxt is not None:
                    succs.append(nxt)
                stmt_succs[node] = succs
                stmt_eff[node] = (0, False)
                continue
            md = RE_DIRECT.fullmatch(s)
            if md:
                tgt = int(md.group(6), 16)
                def_m = (1 << int(md.group(1))) if md.group(1) is not None else 0
                succs = []
                if tgt in rset:
                    succs.append((tgt, 0))
                if md.group(3) is not None and nxt is not None:
                    succs.append(nxt)
                stmt_succs[node] = succs
                stmt_eff[node] = (def_m, False)
                continue
            mr = RE_RET.fullmatch(s)
            if mr:
                stmt_succs[node] = [nxt] if (mr.group(1) is not None and nxt is not None) else []
                stmt_eff[node] = (0, False)
                continue
            mi = RE_IB_TAIL.fullmatch(s)
            if mi:
                stmt_succs[node] = [nxt] if (mi.group(1) is not None and nxt is not None) else []
                stmt_eff[node] = (0, False)
                continue
            ma = RE_ASSIGN.fullmatch(s)
            if ma:
                stmt_succs[node] = [nxt] if nxt is not None else []
                stmt_eff[node] = (1 << int(ma.group(1)), False)
                continue
            if RE_CALL_DIRECT.fullmatch(s) or RE_CALL_IB.fullmatch(s):
                stmt_succs[node] = [nxt] if nxt is not None else []
                stmt_eff[node] = (0, True)
                continue
            stmt_succs[node] = [nxt] if nxt is not None else []
            stmt_eff[node] = (0, False)

    # Forward fixed-point may_be_dirty over statement CFG starting at (entry, 0).
    dirty_before: dict[tuple[int, int], int] = {}
    entry_node = (entry, 0)
    dirty_before[entry_node] = 0
    wq: deque[tuple[int, int]] = deque([entry_node])
    in_q: set[tuple[int, int]] = {entry_node}
    while wq:
        node = wq.popleft()
        in_q.discard(node)
        d_in = dirty_before[node]
        def_m, is_call = stmt_eff[node]
        d_out = 0 if is_call else (d_in | def_m)
        for succ in stmt_succs[node]:
            prev = dirty_before.get(succ)
            nxt_d = d_out if prev is None else (prev | d_out)
            if prev is None or nxt_d != prev:
                dirty_before[succ] = nxt_d
                if succ not in in_q:
                    wq.append(succ)
                    in_q.add(succ)

    # Exact statement-level backward liveness for minimal, 100%-sound post-call reloads.
    # Because every exit/call includes dirty_before[node] as a use, any register flushed
    # on any path reachable after a call (even if dirtied on a sibling path bypassing the
    # call) is guaranteed live_after the call unless overwritten on every path to the flush.
    stmt_use: dict[tuple[int, int], int] = {}
    if has_calls:
        for a in region["blocks"]:
            for idx_s, s in enumerate(blocks[a]["lines"]):
                node = (a, idx_s)
                db = dirty_before.get(node, all_written_mask)
                if RE_COMMENT.fullmatch(s) or RE_LABEL.fullmatch(s):
                    u = 0
                elif RE_CALL_DIRECT.fullmatch(s):
                    u = db
                else:
                    mci = RE_CALL_IB.fullmatch(s)
                    if mci:
                        u = (1 << int(mci.group(1))) | db
                    else:
                        ma = RE_ASSIGN.fullmatch(s)
                        if ma:
                            u = 0
                            for m in GPR_RE.finditer(ma.group(2)):
                                u |= 1 << int(m.group(1))
                        else:
                            mw = RE_LS_WRITE.fullmatch(s)
                            if mw:
                                u = 1 << int(mw.group(2))
                                for m in GPR_RE.finditer(mw.group(1)):
                                    u |= 1 << int(m.group(1))
                            else:
                                md = RE_DIRECT.fullmatch(s)
                                if md:
                                    tgt = int(md.group(6), 16)
                                    def_m = (1 << int(md.group(1))) if md.group(1) is not None else 0
                                    u = (1 << int(md.group(3))) if md.group(3) is not None else 0
                                    if tgt not in rset or fuzz_cap_guard or (has_calls and tgt <= a):
                                        u |= db | def_m
                                else:
                                    mg = RE_GOTO.fullmatch(s)
                                    if mg:
                                        u = (1 << int(mg.group(1))) if mg.group(1) is not None else 0
                                        if fuzz_cap_guard:
                                            u |= db
                                    elif RE_RET.fullmatch(s) or RE_IB_TAIL.fullmatch(s):
                                        u = db
                                        for m in GPR_RE.finditer(s):
                                            u |= 1 << int(m.group(1))
                                    else:
                                        u = 0
                                        for m in GPR_RE.finditer(s):
                                            u |= 1 << int(m.group(1))
                stmt_use[node] = u

        live_in_st: dict[tuple[int, int], int] = {n: 0 for n in stmt_succs}
        live_after_st: dict[tuple[int, int], int] = {n: 0 for n in stmt_succs}
        stmt_preds: dict[tuple[int, int], list[tuple[int, int]]] = {n: [] for n in stmt_succs}
        for n, scs in stmt_succs.items():
            for sc in scs:
                stmt_preds[sc].append(n)
        bwq: deque[tuple[int, int]] = deque(stmt_succs.keys())
        in_bwq: set[tuple[int, int]] = set(stmt_succs.keys())
        while bwq:
            node = bwq.popleft()
            in_bwq.discard(node)
            la = 0
            for sc in stmt_succs[node]:
                la |= live_in_st[sc]
            def_m, is_call = stmt_eff[node]
            u_m = stmt_use[node]
            li = u_m if is_call else ((la & ~def_m) | u_m)
            if la != live_after_st[node] or li != live_in_st[node]:
                live_after_st[node] = la
                live_in_st[node] = li
                for pr in stmt_preds[node]:
                    if pr not in in_bwq:
                        bwq.append(pr)
                        in_bwq.add(pr)
    else:
        live_after_st = {}

    def _reload_mask(mask: int) -> str:
        return " ".join(f"r{k} = ctx->gpr[{k}];" for k in used_sorted if (mask >> k) & 1)

    def _cond_str(reg_s: str, width: str, op: str) -> str:
        return f"spu_lr_u{width}(r{reg_s}) {op} 0"

    def _ext_target_fn(tgt: int, orig_fn: str) -> str:
        if fn_rename and tgt in fn_rename:
            return fn_rename[tgt]
        return orig_fn

    out: list[str] = []
    if has_calls:
        out.append("    uint8_t* ls = ctx->ls;")
    else:
        out.append("    uint8_t* SPU_RESTRICT ls = ctx->ls;")
    # Always initialize every promoted local from ctx->gpr[k] (never spu_zero()).
    # LLVM -O2 DCE removes any dead load on unconditionally overwritten paths,
    # while guaranteeing no taken branch/goto can ever zero-clobber ctx->gpr[k].
    for k in used_sorted:
        out.append(f"    u128 r{k} = ctx->gpr[{k}];")

    for addr in region["blocks"]:
        blk = blocks[addr]
        if addr in internal_targets:
            out.append(f"loc_{addr:08X}:")
        blk_lines = blk["lines"]
        # Map any intra-block loc_XXXX labels to loc_in_<addr>_XXXX so they never collide with block labels
        in_prefix = f"loc_in_{addr:08X}_"
        for idx_s, s in enumerate(blk_lines):
            stmt_dirty = dirty_before.get((addr, idx_s), all_written_mask)
            if RE_COMMENT.fullmatch(s):
                out.append(f"        {s}")
                continue
            ml = RE_LABEL.fullmatch(s)
            if ml:
                out.append(f"{in_prefix}{ml.group(1).upper()}:")
                continue
            ma = RE_ASSIGN.fullmatch(s)
            if ma:
                reg, rhs = ma.group(1), ma.group(2)
                rhs_ls, n_ls = _rewrite_expr_ls(rhs)
                rhs_reg, n_gpr = _rewrite_expr_regs(rhs_ls)
                rhs_fp = _fp_wrap_stmt(rhs_reg + ";")
                ls_ops += n_ls
                gpr_refs += 1 + n_gpr
                out.append(f"        r{reg} = {rhs_fp}")
                continue
            mw = RE_LS_WRITE.fullmatch(s)
            if mw:
                addr_expr, val_reg = mw.group(1), mw.group(2)
                addr_rw, n_gpr = _rewrite_expr_regs(addr_expr)
                ls_ops += 1
                gpr_refs += 1 + n_gpr
                out.append(f"        NSQ_0234(ctx, ls, {addr_rw}, r{val_reg});")
                continue
            mg = RE_GOTO.fullmatch(s)
            if mg:
                c_reg, c_w, c_op, lhex = mg.groups()
                lbl = f"{in_prefix}{lhex.upper()}"
                laddr = int(lhex, 16)
                flush_code = _flush_mask(stmt_dirty)
                if c_reg is not None:
                    gpr_refs += 1
                    cond = _cond_str(c_reg, c_w, c_op)
                    if fuzz_cap_guard and laddr <= addr:
                        fl = f" {flush_code}" if flush_code else ""
                        out.append(
                            f"        if ({cond}) {{ if (++g_p234_unit_iters >= g_p234_unit_max_iters) "
                            f"{{{fl} ctx->pc = 0x{addr:X}u; return; }} goto {lbl}; }}"
                        )
                    else:
                        out.append(f"        if ({cond}) goto {lbl};")
                else:
                    if fuzz_cap_guard and laddr <= addr:
                        fl = f" {flush_code}" if flush_code else ""
                        out.append(
                            f"        {{ if (++g_p234_unit_iters >= g_p234_unit_max_iters) "
                            f"{{{fl} ctx->pc = 0x{addr:X}u; return; }} goto {lbl}; }}"
                        )
                    else:
                        out.append(f"        goto {lbl};")
                continue
            md = RE_DIRECT.fullmatch(s)
            if md:
                lnk_reg, lnk_pc, c_reg, c_w, c_op, tgt_hex, tgt_fn = md.groups()
                tgt = int(tgt_hex, 16)
                pfx = ""
                d_after_lnk = stmt_dirty
                if lnk_reg is not None:
                    gpr_refs += 1
                    d_after_lnk |= 1 << int(lnk_reg)
                    pfx = f"r{lnk_reg} = spu_link({lnk_pc}); "
                flush_code = _flush_mask(d_after_lnk)
                if tgt in rset:
                    spu_direct_elim += 1
                    jump = f"goto loc_{tgt:08X};"
                    if fuzz_cap_guard and tgt <= addr:
                        fl = f" {flush_code}" if flush_code else ""
                        jump = (
                            f"{{ if (++g_p234_unit_iters >= g_p234_unit_max_iters) "
                            f"{{{fl} ctx->pc = 0x{addr:X}u; return; }} goto loc_{tgt:08X}; }}"
                        )
                    elif has_calls and tgt <= addr and not fuzz_cap_guard:
                        fl = f"{flush_code} " if flush_code else ""
                        efn = _ext_target_fn(tgt, tgt_fn)
                        jump = (
                            f"{{ if (__builtin_expect(!gt6_spu_p234_ctx_ok(ctx), 0)) "
                            f"{{ {fl}SPU_DIRECT(ctx, {tgt_hex}, {efn}); }} goto loc_{tgt:08X}; }}"
                        )
                    if c_reg is not None:
                        gpr_refs += 1
                        out.append(f"        {pfx}if ({_cond_str(c_reg, c_w, c_op)}) {jump}")
                    else:
                        out.append(f"        {pfx}{jump}")
                else:
                    efn = _ext_target_fn(tgt, tgt_fn)
                    fl = f"{flush_code} " if flush_code else ""
                    ext = f"{{ {fl}SPU_DIRECT(ctx, {tgt_hex}, {efn}); }}"
                    if c_reg is not None:
                        gpr_refs += 1
                        out.append(f"        {pfx}if ({_cond_str(c_reg, c_w, c_op)}) {ext}")
                    else:
                        out.append(f"        {pfx}{ext}")
                continue
            mr = RE_RET.fullmatch(s)
            if mr:
                c_reg, c_w, c_op, ret_stmt, _ = mr.groups()
                flush_code = _flush_mask(stmt_dirty)
                fl = f"{flush_code} " if flush_code else ""
                body_ret = f"{{ {fl}{ret_stmt}; }}"
                if c_reg is not None:
                    gpr_refs += 1
                    out.append(f"        if ({_cond_str(c_reg, c_w, c_op)}) {body_ret}")
                else:
                    out.append(f"        {body_ret}")
                continue
            mi = RE_IB_TAIL.fullmatch(s)
            if mi:
                c_reg, c_w, c_op, pc_expr, pc_reg = mi.groups()
                flush_code = _flush_mask(stmt_dirty)
                fl = f"{flush_code} " if flush_code else ""
                if pc_reg is not None:
                    gpr_refs += 1
                    pc_rhs = f"spu_lr_u32(r{pc_reg})"
                else:
                    pc_rhs = pc_expr
                tail_stmt = f"{{ {fl}ctx->pc = {pc_rhs}; g_spu_trampoline_fn = spu_indirect_branch; return; }}"
                if c_reg is not None:
                    gpr_refs += 1
                    out.append(f"        if ({_cond_str(c_reg, c_w, c_op)}) {tail_stmt}")
                else:
                    out.append(f"        {tail_stmt}")
                continue
            mcd = RE_CALL_DIRECT.fullmatch(s)
            if mcd:
                lnk_reg, ret_pc, callee = mcd.groups()
                gpr_refs += 1
                flush_code = _flush_mask(stmt_dirty)
                reload_code = _reload_mask(live_after_st.get((addr, idx_s), 0))
                fl = f"{flush_code} " if flush_code else ""
                rl = f"{reload_code} " if reload_code else ""
                c_sym = _ext_target_fn(-1, callee) if fn_rename and -1 in fn_rename else callee
                out.append(
                    f"        {{ {fl}ctx->pc = 0x{addr:X}u; ctx->gpr[{lnk_reg}] = spu_link({ret_pc}); "
                    f"int32_t _si = (int32_t)ctx->image_id; ctx->host_depth++; {c_sym}(ctx); "
                    f"spu_drain_call(ctx, {ret_pc}); ctx->host_depth--; spu_img_restore(ctx, _si); "
                    f"{rl}ls = ctx->ls; }}"
                )
                continue
            mci = RE_CALL_IB.fullmatch(s)
            if mci:
                tg_reg, lnk_reg, ret_pc, ib_fn = mci.groups()
                gpr_refs += 2
                flush_code = _flush_mask(stmt_dirty)
                reload_code = _reload_mask(live_after_st.get((addr, idx_s), 0))
                fl = f"{flush_code} " if flush_code else ""
                rl = f"{reload_code} " if reload_code else ""
                ib_sym = _ext_target_fn(-2, ib_fn) if fn_rename and -2 in fn_rename else ib_fn
                out.append(
                    f"        {{ uint32_t _tg = spu_lr_u32(r{tg_reg}); {fl}"
                    f"ctx->gpr[{lnk_reg}] = spu_link({ret_pc}); "
                    f"int32_t _si = (int32_t)ctx->image_id; ctx->pc = _tg; ctx->host_depth++; "
                    f"{ib_sym}(ctx); spu_drain_call(ctx, {ret_pc}); ctx->host_depth--; "
                    f"spu_img_restore(ctx, _si); {rl}ls = ctx->ls; }}"
                )
                continue
            raise ValueError(f"Unhandled statement in block 0x{addr:08X}: {s}")

    metrics = {
        "blocks": len(region["blocks"]),
        "lines": sum(len(blocks[a]["lines"]) for a in region["blocks"]),
        "regs_promoted": len(used_sorted),
        "regs_written": len(written_sorted),
        "gpr_refs": gpr_refs,
        "ls_ops": ls_ops,
        "spu_direct_elim": spu_direct_elim,
        "has_calls": has_calls,
        "internal_targets": sorted(internal_targets),
    }
    return "\n".join(out) + "\n", metrics


def _stack_reset_guard_expr(internal_targets: list[int]) -> str:
    indices = sorted({(a >> 2) & 1023 for a in internal_targets})
    if not indices:
        return ""
    terms = " | ".join(f"g_spu_stack_reset_hint[{i}u]" for i in indices)
    return f" || (g_spu_stack_reset_count && (({terms}) != 0))"


def emit_staged_file(raw_text: str) -> tuple[str, dict]:
    """Produce a complete staged spu_recomp.c with promoted regions & rollback gate."""
    norm = raw_text.replace("\r\n", "\n")
    if PROMOTE_MARKER_BEGIN in norm:
        raise ValueError("Input already contains GT6 0234 inline-lift markers")
    parsed = parse_module(norm)
    regions = find_regions(parsed)
    mod = parsed["mod_name"]

    if not regions:
        return norm, {"regions": 0, "loop_regions": 0, "dag_regions": 0, "blocks": 0, "lines": 0, "gpr_refs": 0, "ls_ops": 0, "spu_direct_elim": 0}

    replacements: list[tuple[int, int, str]] = []
    tot = defaultdict(int)
    for reg in regions:
        entry = reg["entry"]
        start, end, fn_name, orig_body = parsed["orig_spans"][entry]
        promoted_body, m = emit_promoted_region(parsed, reg)
        tot["regions"] += 1
        tot["loop_regions" if reg["kind"] == "loop" else "dag_regions"] += 1
        for k in ("blocks", "lines", "gpr_refs", "ls_ops", "spu_direct_elim"):
            tot[k] += m[k]
        fb_name = f"{mod}_p234_fb_{entry:08X}"
        sr_guard = _stack_reset_guard_expr(m["internal_targets"])
        rep = (
            f"GT6_P234_NOINLINE void {fb_name}(spu_context* ctx) {{\n"
            f"{orig_body}"
            f"}}\n"
            f"void {fn_name}(spu_context* ctx) {{\n"
            f"    if (__builtin_expect(!gt6_spu_promote_0234_on() || !gt6_spu_p234_ctx_ok(ctx){sr_guard}, 0))\n"
            f"        SPU_TAILCALL({fb_name}(ctx));\n"
            f"{promoted_body}"
            f"}}"
        )
        replacements.append((start, end, rep))

    replacements.sort(key=lambda x: x[0], reverse=True)
    out = norm
    for start, end, rep in replacements:
        out = out[:start] + rep + out[end:]

    pos = -1
    for inc_anchor in ('#include "../../runtime/spu/spu_helpers.h"', '#include "spu_helpers.h"'):
        pos = out.find(inc_anchor)
        if pos >= 0:
            break
    if pos < 0:
        raise ValueError("Missing spu_helpers.h include anchor")
    nl = out.find("\n", pos)
    if nl < 0:
        raise ValueError("Malformed include header")
    out = out[:nl + 1] + HELPER_RUNTIME_BLOCK + out[nl + 1:]
    return out, dict(tot)


def _emit_orig_block_for_unit(
    blk: dict,
    rset: set[int],
    fn_map: dict[int, str],
    ext_exit_fn: str,
    ext_call_fn: str,
    fuzz_cap_guard: bool,
) -> str:
    addr = blk["addr"]
    out: list[str] = []
    for s in blk["lines"]:
        mg = RE_GOTO.fullmatch(s)
        if mg and fuzz_cap_guard:
            c_reg, c_w, c_op, lhex = mg.groups()
            laddr = int(lhex, 16)
            if laddr <= addr:
                if c_reg is not None:
                    out.append(
                        f"        if (ctx->gpr[{c_reg}]._u{c_w}[0] {c_op} 0) {{ "
                        f"if (++g_p234_unit_iters >= g_p234_unit_max_iters) "
                        f"{{ ctx->pc = 0x{addr:X}u; return; }} goto loc_{lhex}; }}"
                    )
                else:
                    out.append(
                        f"        {{ if (++g_p234_unit_iters >= g_p234_unit_max_iters) "
                        f"{{ ctx->pc = 0x{addr:X}u; return; }} goto loc_{lhex}; }}"
                    )
                continue
        md = RE_DIRECT.fullmatch(s)
        if md:
            lnk_reg, lnk_pc, c_reg, c_w, c_op, tgt_hex, _ = md.groups()
            tgt = int(tgt_hex, 16)
            pfx = f"ctx->gpr[{lnk_reg}] = spu_link({lnk_pc}); " if lnk_reg is not None else ""
            if tgt in rset:
                target_sym = fn_map[tgt]
                if fuzz_cap_guard and tgt <= addr:
                    dcall = (
                        f"{{ if (++g_p234_unit_iters >= g_p234_unit_max_iters) "
                        f"{{ ctx->pc = 0x{addr:X}u; return; }} SPU_DIRECT(ctx, {tgt_hex}, {target_sym}); }}"
                    )
                else:
                    dcall = f"{{ SPU_DIRECT(ctx, {tgt_hex}, {target_sym}); }}"
            else:
                dcall = f"{{ SPU_DIRECT(ctx, {tgt_hex}, {ext_exit_fn}); }}"
            if c_reg is not None:
                out.append(f"        {pfx}if (ctx->gpr[{c_reg}]._u{c_w}[0] {c_op} 0) {dcall}")
            else:
                out.append(f"        {pfx}{dcall}")
            continue
        mcd = RE_CALL_DIRECT.fullmatch(s)
        if mcd:
            lnk_reg, ret_pc, _ = mcd.groups()
            out.append(
                f"        ctx->gpr[{lnk_reg}] = spu_link({ret_pc}); "
                f"{{ int32_t _si = (int32_t)ctx->image_id; ctx->host_depth++; "
                f"{ext_call_fn}(ctx); spu_drain_call(ctx, {ret_pc}); "
                f"ctx->host_depth--; spu_img_restore(ctx, _si); }}"
            )
            continue
        mci = RE_CALL_IB.fullmatch(s)
        if mci:
            tg_reg, lnk_reg, ret_pc, _ = mci.groups()
            out.append(
                f"        {{ uint32_t _tg = ctx->gpr[{tg_reg}]._u32[0]; "
                f"ctx->gpr[{lnk_reg}] = spu_link({ret_pc}); "
                f"int32_t _si = (int32_t)ctx->image_id; ctx->pc = _tg; ctx->host_depth++; "
                f"{ext_call_fn}(ctx); spu_drain_call(ctx, {ret_pc}); "
                f"ctx->host_depth--; spu_img_restore(ctx, _si); }}"
            )
            continue
        out.append(f"        {s}")
    return "\n".join(out) + "\n"


def emit_verify_unit(src_path: pathlib.Path, out_dir: pathlib.Path, max_regions: int = 4, include_dags: bool = False) -> dict:
    """Emit standalone C11 comparison + benchmark harness in out_dir."""
    raw = src_path.read_text(encoding="utf-8", errors="replace")
    parsed = parse_module(raw)
    mod = parsed["mod_name"]
    all_regions = find_regions(parsed, include_dags=include_dags)
    # Pick top clean regions; when include_dags=True, mix loops + intra-block goto/DAG regions
    scored = []
    for reg in all_regions:
        blocks = parsed["blocks"]
        rblocks = [blocks[a] for a in reg["blocks"]]
        has_calls = any(
            RE_CALL_DIRECT.fullmatch(s) or RE_CALL_IB.fullmatch(s)
            for b in rblocks for s in b["lines"]
        )
        has_goto = any(
            RE_GOTO.fullmatch(s) for b in rblocks for s in b["lines"]
        )
        ls_cnt = sum(
            s.count("spu_ls_read128") + s.count("spu_ls_write128")
            for b in rblocks for s in b["lines"]
        )
        scored.append((has_goto, has_calls, ls_cnt + len(rblocks) * 2, reg))
    if include_dags:
        # Select a diverse mix: intra-block goto regions (DAG+loop), call-bearing regions, and hot loops
        goto_regs = sorted([x for x in scored if x[0]], key=lambda x: (-x[2], x[3]["entry"]))
        call_regs = sorted([x for x in scored if x[1] and not x[0]], key=lambda x: (-x[2], x[3]["entry"]))
        hot_regs = sorted([x for x in scored if not x[0] and not x[1]], key=lambda x: (-x[2], x[3]["entry"]))
        selected = []
        seen_entries: set[int] = set()
        for bucket, quota in ((goto_regs, max(2, max_regions // 2)), (call_regs, 2), (hot_regs, max_regions)):
            taken = 0
            for item in bucket:
                if len(selected) >= max_regions or taken >= quota:
                    break
                if item[3]["entry"] not in seen_entries:
                    selected.append(item[3])
                    seen_entries.add(item[3]["entry"])
                    taken += 1
        for item in sorted(scored, key=lambda x: (-x[2], x[3]["entry"])):
            if len(selected) >= max_regions:
                break
            if item[3]["entry"] not in seen_entries:
                selected.append(item[3])
                seen_entries.add(item[3]["entry"])
    else:
        loop_scored = [(0 if not x[1] else 1, -x[2], x[3]) for x in scored]
        loop_scored.sort(key=lambda x: (x[0], x[1], x[2]["entry"]))
        selected = [x[2] for x in loop_scored[:max_regions]]
    if not selected:
        raise ValueError(f"No fusible regions found in {src_path}")

    out_dir.mkdir(parents=True, exist_ok=True)
    harness_path = out_dir / "unit_harness.c"

    parts: list[str] = []
    parts.append(f"""/* Auto-generated by tools/gt6_spu_inline_lift.py --verify-unit ({mod}) */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_helpers.h"
#if defined(__x86_64__) || defined(_M_X64)
#include <xmmintrin.h>
#endif

#if defined(__clang__)
#  define SPU_TAILCALL(call) __attribute__((musttail)) return call
#else
#  define SPU_TAILCALL(call) do {{ call; return; }} while (0)
#endif

/* Minimal standalone runtime symbols for isolated unit verification */
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024] = {{0}};
unsigned g_spu_stack_reset_count = 0;
uint32_t g_spu_depth_guard_limit = 1024;
uint32_t g_p234_unit_iters = 0;
uint32_t g_p234_unit_max_iters = 512;
#if !defined(SPU_CTX_TRAMPOLINE) || !SPU_CTX_TRAMPOLINE
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*) = 0;
#endif
SPU_THREAD_LOCAL uint32_t g_spu_pch[8] = {{0}};
SPU_THREAD_LOCAL unsigned g_spu_pch_n = 0;

void spu_indirect_branch(spu_context* ctx) {{ (void)ctx; }}
void spu_indirect_branch_mt(spu_context* ctx) {{ (void)ctx; }}
#ifdef SPU_CALL_FAST_PATH
#pragma push_macro("spu_drain_call")
#pragma push_macro("spu_img_restore")
#undef spu_drain_call
#undef spu_img_restore
#endif
void spu_drain_call(spu_context* ctx, uint32_t return_pc) {{ (void)ctx; (void)return_pc; }}
void spu_img_restore(spu_context* ctx, int32_t saved_img) {{ (void)ctx; (void)saved_img; }}
#ifdef SPU_CALL_FAST_PATH
#pragma pop_macro("spu_img_restore")
#pragma pop_macro("spu_drain_call")
#endif
void spu_overlay_note_ls_write(spu_context* ctx, uint32_t lsa, uint32_t size) {{ (void)ctx; (void)lsa; (void)size; }}
void spu_ls_watch_slow(uint32_t lsa, int is_write, const uint8_t* p, uint32_t pc, uint32_t lr) {{
    (void)lsa; (void)is_write; (void)p; (void)pc; (void)lr;
}}
void spu_depth_guard(spu_context* ctx) {{ (void)ctx; }}
void spu_irqwait_diag(spu_context* ctx) {{ (void)ctx; }}
void (*spu_take_interrupt(spu_context* ctx, void (*tf)(spu_context*)))(spu_context*) {{ (void)ctx; return tf; }}
void spu_drain_hop(spu_context* ctx, void (*fn)(spu_context*)) {{ (void)ctx; (void)fn; }}
int spu_tailret_enabled(void) {{ return 0; }}
void spu_stop(spu_context* ctx) {{ (void)ctx; }}
void spu_halt(spu_context* ctx) {{ (void)ctx; }}
u128 spu_rdch(spu_context* ctx, uint32_t ch) {{ (void)ctx; (void)ch; return spu_zero(); }}
uint32_t spu_rchcnt(spu_context* ctx, uint32_t ch) {{ (void)ctx; (void)ch; return 0; }}
void (spu_wrch)(spu_context* ctx, uint32_t ch, u128 v) {{ (void)ctx; (void)ch; (void)v; }}

#if defined(__clang__) || defined(__GNUC__)
#  define GT6_UNIT_UNUSED __attribute__((unused))
#else
#  define GT6_UNIT_UNUSED
#endif

GT6_UNIT_UNUSED static void unit_ext_exit_stub(spu_context* ctx)
{{
    (void)ctx;
}}

GT6_UNIT_UNUSED static void unit_ext_call_stub(spu_context* ctx)
{{
    ctx->gpr[3] = spu_ai(ctx->gpr[3], 1);
    ctx->gpr[4] = spu_xor(ctx->gpr[4], ctx->gpr[5]);
    ctx->pc = ctx->gpr[0]._u32[0];
}}

{HELPER_RUNTIME_BLOCK}
""")

    reg_entries: list[str] = []
    for idx, reg in enumerate(selected):
        entry = reg["entry"]
        rset = set(reg["blocks"])
        tag = f"r{idx}_{entry:05X}"
        orig_fn_map = {a: f"orig_{tag}_bb_{a:08X}" for a in reg["blocks"]}
        for a in reg["blocks"]:
            parts.append(f"static void {orig_fn_map[a]}(spu_context* ctx);\n")
        for a in reg["blocks"]:
            blk = parsed["blocks"][a]
            obody = _emit_orig_block_for_unit(
                blk,
                rset,
                orig_fn_map,
                "unit_ext_exit_stub",
                "unit_ext_call_stub",
                fuzz_cap_guard=True,
            )
            parts.append(f"static void {orig_fn_map[a]}(spu_context* ctx) {{\n{obody}}}\n")

        # Also emit un-capped original and promoted variants for clean benchmarking!
        orig_bench_map = {a: f"bench_orig_{tag}_bb_{a:08X}" for a in reg["blocks"]}
        for a in reg["blocks"]:
            parts.append(f"GT6_UNIT_UNUSED static void {orig_bench_map[a]}(spu_context* ctx);\n")
        for a in reg["blocks"]:
            blk = parsed["blocks"][a]
            obody = _emit_orig_block_for_unit(
                blk,
                rset,
                orig_bench_map,
                "unit_ext_exit_stub",
                "unit_ext_call_stub",
                fuzz_cap_guard=False,
            )
            parts.append(f"GT6_UNIT_UNUSED static void {orig_bench_map[a]}(spu_context* ctx) {{\n{obody}}}\n")

        rename_fuzz = {a: "unit_ext_exit_stub" for a in parsed["blocks"] if a not in rset}
        rename_fuzz[-1] = "unit_ext_call_stub"
        rename_fuzz[-2] = "unit_ext_call_stub"
        rename_bench = dict(rename_fuzz)
        for a in rset:
            rename_bench[a] = orig_bench_map[a]
        pbody_fuzz, metrics = emit_promoted_region(
            parsed, reg, fn_rename=rename_fuzz, fuzz_cap_guard=True
        )
        pbody_bench, _ = emit_promoted_region(
            parsed, reg, fn_rename=rename_bench, fuzz_cap_guard=False
        )
        sr_guard = _stack_reset_guard_expr(metrics["internal_targets"])
        parts.append(
            f"static void prom_{tag}_entry(spu_context* ctx) {{\n"
            f"    if (__builtin_expect(!gt6_spu_promote_0234_on() || !gt6_spu_p234_ctx_ok(ctx){sr_guard}, 0))\n"
            f"        SPU_TAILCALL({orig_fn_map[entry]}(ctx));\n"
            f"{pbody_fuzz}"
            f"}}\n"
        )
        parts.append(
            f"GT6_UNIT_UNUSED static void bench_prom_{tag}_entry(spu_context* ctx) {{\n"
            f"    if (__builtin_expect(!gt6_spu_promote_0234_on() || !gt6_spu_p234_ctx_ok(ctx){sr_guard}, 0))\n"
            f"        SPU_TAILCALL({orig_bench_map[entry]}(ctx));\n"
            f"{pbody_bench}"
            f"}}\n"
        )
        reg_entries.append(
            f"    {{ \"0x{entry:05X}\", 0x{entry:08X}u, {metrics['blocks']}u, {metrics['lines']}u, "
            f"{metrics['ls_ops']}u, {orig_fn_map[entry]}, prom_{tag}_entry, "
            f"{orig_bench_map[entry]}, bench_prom_{tag}_entry }}"
        )

    parts.append("""
typedef struct {
    const char* label;
    uint32_t entry_pc;
    uint32_t blocks;
    uint32_t lines;
    uint32_t ls_ops;
    void (*orig_fuzz)(spu_context*);
    void (*prom_fuzz)(spu_context*);
    void (*orig_bench)(spu_context*);
    void (*prom_bench)(spu_context*);
} unit_region_t;

static const unit_region_t g_regions[] = {
""")
    parts.append(",\n".join(reg_entries) + "\n};\n")

    parts.append(f"""
static uint64_t rng_next(uint64_t* s)
{{
    uint64_t x = *s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *s = x;
    return x * UINT64_C(2685821657736338717);
}}

static void seed_context(spu_context* ctx, uint64_t seed, uint32_t entry_pc, int structured)
{{
    uint64_t st = seed ^ UINT64_C(0x9E3779B97F4A7C15);
    spu_context_init(ctx, 0);
    ctx->steps = 1;
    ctx->host_depth = 1;
    ctx->pc = entry_pc;
    for (int i = 0; i < 128; i++) {{
        ctx->gpr[i]._u64[0] = rng_next(&st);
        ctx->gpr[i]._u64[1] = rng_next(&st);
    }}
    for (size_t i = 0; i < SPU_LS_SIZE / 8; i++) {{
        uint64_t v = rng_next(&st);
        memcpy(&ctx->ls_store[i * 8], &v, 8);
    }}
    if (structured) {{
        /* Bias pointer/counter regs to aligned LS offsets and bounded counts so many
         * fuzz vectors also exercise natural loop exit without hitting max_iters. */
        ctx->gpr[1]._u32[0] = 0x3E000u;
        for (int i = 2; i < 128; i++) {{
            if ((rng_next(&st) & 3u) == 0u)
                ctx->gpr[i]._u32[0] = (uint32_t)((rng_next(&st) & 0xFFFu) << 4);
            else if ((rng_next(&st) & 3u) == 1u)
                ctx->gpr[i]._u32[0] = (uint32_t)(1u + (rng_next(&st) & 15u));
        }}
    }}
}}

static int compare_ctx(const spu_context* a, const spu_context* b,
                       const char* label, uint32_t vec_idx)
{{
    int diffs = 0;
    for (int i = 0; i < 128; i++) {{
        if (memcmp(&a->gpr[i], &b->gpr[i], 16) != 0) {{
            if (diffs < 4) {{
                fprintf(stderr, "DIFF %s vec=%u gpr[%d] orig=%08X:%08X:%08X:%08X prom=%08X:%08X:%08X:%08X\\n",
                        label, vec_idx, i,
                        a->gpr[i]._u32[0], a->gpr[i]._u32[1], a->gpr[i]._u32[2], a->gpr[i]._u32[3],
                        b->gpr[i]._u32[0], b->gpr[i]._u32[1], b->gpr[i]._u32[2], b->gpr[i]._u32[3]);
            }}
            diffs++;
        }}
    }}
    if (memcmp(a->ls_store, b->ls_store, SPU_LS_SIZE) != 0) {{
        for (uint32_t off = 0; off < SPU_LS_SIZE; off += 16) {{
            if (memcmp(&a->ls_store[off], &b->ls_store[off], 16) != 0) {{
                if (diffs < 4)
                    fprintf(stderr, "DIFF %s vec=%u ls[0x%05X]\\n", label, vec_idx, off);
                diffs++;
            }}
        }}
    }}
    if (a->pc != b->pc) {{
        fprintf(stderr, "DIFF %s vec=%u pc orig=0x%X prom=0x%X\\n", label, vec_idx, a->pc, b->pc);
        diffs++;
    }}
    if (a->status != b->status || a->stop_code != b->stop_code || a->steps != b->steps) {{
        fprintf(stderr, "DIFF %s vec=%u meta orig=(%u,%u,%u) prom=(%u,%u,%u)\\n",
                label, vec_idx, a->status, a->stop_code, a->steps,
                b->status, b->stop_code, b->steps);
        diffs++;
    }}
    return diffs;
}}

static spu_context g_ctx_orig, g_ctx_prom, g_ctx_init;

static int cmp_u64(const void* a, const void* b)
{{
    const uint64_t va = *(const uint64_t*)a;
    const uint64_t vb = *(const uint64_t*)b;
    return (va > vb) - (va < vb);
}}

int main(int argc, char** argv)
{{
    uint32_t vectors = 256;
    for (int i = 1; i + 1 < argc; i++) {{
        if (strcmp(argv[i], "--vectors") == 0) vectors = (uint32_t)strtoul(argv[i + 1], NULL, 0);
    }}
#if defined(__x86_64__) || defined(_M_X64)
    /* Match SPU MXCSR round-toward-zero + FTZ + DAZ mode */
    _mm_setcsr(0xFFC0u);
#endif
    /* Verify live SPURS runtime context invariants (Fix #1) */
    {{
        spu_context_init(&g_ctx_init, 0);
        g_ctx_init.steps = 1;
        g_ctx_init.resident_code_count = 1;
        g_ctx_init.int_enable = 1;
        g_ctx_init.event_status = 0;
        g_ctx_init.event_mask = 0x1u;
        g_spu_stack_reset_count = 2;
        g_spu_stack_reset_hint[(0x0400u >> 2) & 1023u] = 1;
        if (gt6_spu_p234_ctx_ok(&g_ctx_init) != 1) {{
            fprintf(stderr, "ERROR: gt6_spu_p234_ctx_ok failed under live SPURS invariants!\\n");
            return 2;
        }}
        g_ctx_init.event_status = 0x1u;
        if (gt6_spu_p234_ctx_ok(&g_ctx_init) != 0) {{
            fprintf(stderr, "ERROR: gt6_spu_p234_ctx_ok did not yield on pending IRQ!\\n");
            return 2;
        }}
        g_spu_stack_reset_count = 0;
        g_spu_stack_reset_hint[(0x0400u >> 2) & 1023u] = 0;
        printf("CTX_OK_LIVE_SPURS mod={mod} PASS\\n");
    }}
    const size_t n_regions = sizeof(g_regions) / sizeof(g_regions[0]);
    uint64_t total_diffs = 0;
    for (size_t r = 0; r < n_regions; r++) {{
        const unit_region_t* rg = &g_regions[r];
        uint32_t natural_exits = 0;
        for (uint32_t v = 0; v < vectors; v++) {{
            seed_context(&g_ctx_init, ((uint64_t)r << 32) | (uint64_t)(v + 1u),
                         rg->entry_pc, (v & 1u) == 0u);
            if ((v & 7u) == 0u) {{
                /* Exercise live SPURS state (resident_code_count=1, int_enable=1,
                 * event_mask!=0, g_spu_stack_reset_count=2 on <0x4000) during fuzz too */
                g_ctx_init.resident_code_count = 1;
                g_ctx_init.int_enable = 1;
                g_ctx_init.event_mask = 0x1u;
                g_ctx_init.event_status = 0;
                g_spu_stack_reset_count = 2;
                g_spu_stack_reset_hint[(0x0400u >> 2) & 1023u] = 1;
            }} else {{
                g_spu_stack_reset_count = 0;
                g_spu_stack_reset_hint[(0x0400u >> 2) & 1023u] = 0;
            }}
            memcpy(&g_ctx_orig, &g_ctx_init, sizeof(spu_context));
            g_ctx_orig.ls = g_ctx_orig.ls_store;
            memcpy(&g_ctx_prom, &g_ctx_init, sizeof(spu_context));
            g_ctx_prom.ls = g_ctx_prom.ls_store;

            g_p234_unit_iters = 0;
            rg->orig_fuzz(&g_ctx_orig);
            const uint32_t orig_iters = g_p234_unit_iters;
            if (orig_iters < g_p234_unit_max_iters) natural_exits++;

            g_p234_unit_iters = 0;
            rg->prom_fuzz(&g_ctx_prom);
            if (g_p234_unit_iters != orig_iters) {{
                fprintf(stderr, "DIFF %s vec=%u iters orig=%u prom=%u\\n",
                        rg->label, v, orig_iters, g_p234_unit_iters);
                total_diffs++;
            }}
            total_diffs += (uint64_t)compare_ctx(&g_ctx_orig, &g_ctx_prom, rg->label, v);
        }}
        printf("FUZZ mod={mod} region=%s blocks=%u lines=%u ls_ops=%u vectors=%u natural_exits=%u diffs=%llu\\n",
               rg->label, rg->blocks, rg->lines, rg->ls_ops, vectors, natural_exits,
               (unsigned long long)total_diffs);
    }}
    printf("SUMMARY_FUZZ mod={mod} REGIONS=%zu VECTORS=%u BIT_DIFFS=%llu\\n",
           n_regions, (unsigned)(n_regions * vectors), (unsigned long long)total_diffs);
    if (total_diffs != 0)
        return 1;

    /* Micro-benchmark: QueryThreadCycleTime on each region (AB/BA median of 15 trials).
     * Find a seed that executes real loop work (>= 16 iterations) so we never measure
     * a 0-iteration immediate-exit vector! */
    const HANDLE hThread = GetCurrentThread();
    g_p234_unit_max_iters = 4096u;
    for (size_t r = 0; r < n_regions; r++) {{
        const unit_region_t* rg = &g_regions[r];
        uint32_t best_v = 0;
        uint32_t best_iters = 0;
        for (uint32_t v = 0; v < 256u; v++) {{
            seed_context(&g_ctx_init, ((uint64_t)r << 32) | (uint64_t)(v + 1u),
                         rg->entry_pc, (v & 1u) == 0u);
            memcpy(&g_ctx_orig, &g_ctx_init, sizeof(spu_context));
            g_ctx_orig.ls = g_ctx_orig.ls_store;
            g_p234_unit_iters = 0;
            rg->orig_fuzz(&g_ctx_orig);
            if (g_p234_unit_iters > best_iters) {{
                best_iters = g_p234_unit_iters;
                best_v = v;
                if (best_iters >= 2048u) break;
            }}
        }}
        seed_context(&g_ctx_init, ((uint64_t)r << 32) | (uint64_t)(best_v + 1u),
                     rg->entry_pc, (best_v & 1u) == 0u);
        const uint32_t inner_reps = best_iters >= 1024u ? 8u : (best_iters >= 64u ? 64u : 512u);
        uint64_t orig_samples[15], prom_samples[15];
        /* Warmup */
        for (int w = 0; w < 8; w++) {{
            memcpy(&g_ctx_orig, &g_ctx_init, sizeof(spu_context));
            g_ctx_orig.ls = g_ctx_orig.ls_store;
            g_p234_unit_iters = 0;
            rg->orig_fuzz(&g_ctx_orig);
            memcpy(&g_ctx_prom, &g_ctx_init, sizeof(spu_context));
            g_ctx_prom.ls = g_ctx_prom.ls_store;
            g_p234_unit_iters = 0;
            rg->prom_fuzz(&g_ctx_prom);
        }}
        for (int p = 0; p < 15; p++) {{
            ULONG64 t0 = 0, t1 = 0;
            uint64_t acc_o = 0, acc_p = 0;
            if ((p & 1) == 0) {{
                for (uint32_t k = 0; k < inner_reps; k++) {{
                    memcpy(&g_ctx_orig, &g_ctx_init, sizeof(spu_context));
                    g_ctx_orig.ls = g_ctx_orig.ls_store;
                    g_p234_unit_iters = 0;
                    QueryThreadCycleTime(hThread, &t0);
                    rg->orig_fuzz(&g_ctx_orig);
                    QueryThreadCycleTime(hThread, &t1);
                    acc_o += (t1 - t0);
                }}
                for (uint32_t k = 0; k < inner_reps; k++) {{
                    memcpy(&g_ctx_prom, &g_ctx_init, sizeof(spu_context));
                    g_ctx_prom.ls = g_ctx_prom.ls_store;
                    g_p234_unit_iters = 0;
                    QueryThreadCycleTime(hThread, &t0);
                    rg->prom_fuzz(&g_ctx_prom);
                    QueryThreadCycleTime(hThread, &t1);
                    acc_p += (t1 - t0);
                }}
            }} else {{
                for (uint32_t k = 0; k < inner_reps; k++) {{
                    memcpy(&g_ctx_prom, &g_ctx_init, sizeof(spu_context));
                    g_ctx_prom.ls = g_ctx_prom.ls_store;
                    g_p234_unit_iters = 0;
                    QueryThreadCycleTime(hThread, &t0);
                    rg->prom_fuzz(&g_ctx_prom);
                    QueryThreadCycleTime(hThread, &t1);
                    acc_p += (t1 - t0);
                }}
                for (uint32_t k = 0; k < inner_reps; k++) {{
                    memcpy(&g_ctx_orig, &g_ctx_init, sizeof(spu_context));
                    g_ctx_orig.ls = g_ctx_orig.ls_store;
                    g_p234_unit_iters = 0;
                    QueryThreadCycleTime(hThread, &t0);
                    rg->orig_fuzz(&g_ctx_orig);
                    QueryThreadCycleTime(hThread, &t1);
                    acc_o += (t1 - t0);
                }}
            }}
            orig_samples[p] = acc_o;
            prom_samples[p] = acc_p;
        }}
        qsort(orig_samples, 15, sizeof(uint64_t), cmp_u64);
        qsort(prom_samples, 15, sizeof(uint64_t), cmp_u64);
        const double orig_med = (double)orig_samples[7];
        const double prom_med = (double)prom_samples[7];
        const double speedup = prom_med > 0.0 ? orig_med / prom_med : 0.0;
        const double pct = orig_med > 0.0 ? (1.0 - prom_med / orig_med) * 100.0 : 0.0;
        printf("BENCH mod={mod} region=%s iters=%u orig_cyc=%.0f prom_cyc=%.0f speedup=%.2fx reduction=%.1f%%\\n",
               rg->label, best_iters, orig_med, prom_med, speedup, pct);
    }}
    return 0;
}}
""")

    harness_text = "".join(parts)
    harness_path.write_text(harness_text, encoding="ascii", newline="\n")
    return {
        "mod": mod,
        "harness": str(harness_path),
        "regions": len(selected),
        "entries": [f"0x{r['entry']:05X}" for r in selected],
    }


def cmd_stats() -> int:
    files = sorted(SPU_JOBS_DIR.glob("*/spu_recomp.c"))
    if not files:
        print("ERROR: no spu_jobs/*/spu_recomp.c found", file=sys.stderr)
        return 1

    grand = defaultdict(int)
    per_mod: list[tuple[str, dict]] = []
    for p in files:
        raw = p.read_text(encoding="utf-8", errors="replace")
        parsed = parse_module(raw)
        regions = find_regions(parsed)
        st = defaultdict(int)
        st["funcs"] = len(parsed["blocks"])
        for reg in regions:
            _, m = emit_promoted_region(parsed, reg)
            st["regions"] += 1
            st["loop_regions" if reg["kind"] == "loop" else "dag_regions"] += 1
            for k in ("blocks", "lines", "gpr_refs", "ls_ops", "spu_direct_elim"):
                st[k] += m[k]
        for k, v in st.items():
            grand[k] += v
        per_mod.append((p.parent.name, dict(st)))

    print("=== TARGET HOT MODULES ===")
    for name, st in per_mod:
        if any(pat in name for pat in TARGET_PATTERNS):
            print(
                f"  {name}: regions={st.get('regions',0)} "
                f"(loop={st.get('loop_regions',0)}, dag={st.get('dag_regions',0)}) "
                f"blocks_fused={st.get('blocks',0)}/{st.get('funcs',0)} "
                f"lines={st.get('lines',0)} ls_ops={st.get('ls_ops',0)} "
                f"direct_elim={st.get('spu_direct_elim',0)} gpr_spills_elim={st.get('gpr_refs',0)}"
            )
    print("=== ALL 56 SPU JOB MODULES TOTAL ===")
    print(
        f"  modules={len(files)} funcs={grand['funcs']} regions={grand['regions']} "
        f"(loop={grand['loop_regions']}, dag={grand['dag_regions']}) "
        f"blocks_fused={grand['blocks']} lines_promoted={grand['lines']} "
        f"direct_ls_ops={grand['ls_ops']} spu_direct_elim={grand['spu_direct_elim']} "
        f"gpr_spills_elim={grand['gpr_refs']}"
    )
    return 0


def _write_if_changed(dst: pathlib.Path, text: str) -> bool:
    data = text.encode("utf-8")
    dst.parent.mkdir(parents=True, exist_ok=True)
    if dst.exists():
        old = dst.read_bytes()
        if hashlib.sha256(old).digest() == hashlib.sha256(data).digest():
            return False
    dst.write_bytes(data)
    return True


def cmd_batch_manifest(manifest_path: pathlib.Path) -> int:
    entries = json.loads(manifest_path.read_text(encoding="utf-8"))
    tool_sha = hashlib.sha256(pathlib.Path(__file__).read_bytes()).hexdigest()
    cache_path = manifest_path.with_suffix(".cache.json")
    cache = {}
    if cache_path.exists():
        try:
            loaded = json.loads(cache_path.read_text(encoding="utf-8"))
            if loaded.get("tool_sha") == tool_sha and isinstance(loaded.get("files"), dict):
                cache = loaded["files"]
        except Exception:
            cache = {}
    new_cache = {}
    tot = defaultdict(int)
    written = 0
    cached = 0
    for item in entries:
        src = pathlib.Path(item["src"])
        out = pathlib.Path(item["out"])
        src_bytes = src.read_bytes()
        src_sha = hashlib.sha256(src_bytes).hexdigest()
        key = str(out)
        prev = cache.get(key)
        if prev and prev.get("src_sha") == src_sha and out.exists():
            out_sha = hashlib.sha256(out.read_bytes()).hexdigest()
            if prev.get("out_sha") == out_sha:
                st = prev.get("stats", {})
                new_cache[key] = prev
                cached += 1
                tot["modules"] += 1
                for k in ("regions", "loop_regions", "dag_regions", "blocks", "lines", "ls_ops", "gpr_refs"):
                    tot[k] += st.get(k, 0)
                continue
        raw = src_bytes.decode("utf-8", errors="replace")
        staged, st = emit_staged_file(raw)
        if _write_if_changed(out, staged):
            written += 1
        out_sha = hashlib.sha256(staged.encode("utf-8")).hexdigest()
        new_cache[key] = {"src_sha": src_sha, "out_sha": out_sha, "stats": st}
        tot["modules"] += 1
        for k in ("regions", "loop_regions", "dag_regions", "blocks", "lines", "ls_ops", "gpr_refs"):
            tot[k] += st.get(k, 0)
    cache_path.write_text(json.dumps({"tool_sha": tool_sha, "files": new_cache}), encoding="utf-8")
    print(
        f"BATCH_STAGED modules={tot['modules']} written={written} cached={cached} "
        f"regions={tot['regions']} (loop={tot['loop_regions']}, dag={tot['dag_regions']}) "
        f"blocks={tot['blocks']} lines={tot['lines']} "
        f"direct_ls={tot['ls_ops']} gpr_spills_elim={tot['gpr_refs']}"
    )
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    grp = ap.add_mutually_exclusive_group(required=True)
    grp.add_argument("--stats", action="store_true")
    grp.add_argument("--emit-staged", type=pathlib.Path, metavar="SRC")
    grp.add_argument("--batch-manifest", type=pathlib.Path, metavar="MANIFEST_JSON")
    grp.add_argument("--verify-unit", type=pathlib.Path, metavar="SRC")
    ap.add_argument("--out", type=pathlib.Path, help="Destination path for --emit-staged")
    ap.add_argument("--out-dir", type=pathlib.Path, help="Output directory for --verify-unit")
    ap.add_argument("--max-regions", type=int, default=4, help="Max regions for --verify-unit")
    ap.add_argument("--include-dags", action="store_true", help="Include DAG and intra-block goto regions in --verify-unit")
    args = ap.parse_args()

    if args.stats:
        return cmd_stats()

    if args.batch_manifest:
        return cmd_batch_manifest(args.batch_manifest)

    if args.emit_staged:
        if not args.out:
            ap.error("--emit-staged requires --out")
        raw = args.emit_staged.read_text(encoding="utf-8", errors="replace")
        staged, st = emit_staged_file(raw)
        _write_if_changed(args.out, staged)
        print(
            f"EMIT_STAGED src={args.emit_staged} out={args.out} "
            f"regions={st['regions']} (loop={st['loop_regions']}, dag={st['dag_regions']}) "
            f"blocks={st['blocks']} lines={st['lines']} "
            f"direct_ls={st['ls_ops']} gpr_spills_elim={st['gpr_refs']}"
        )
        return 0

    if args.verify_unit:
        if not args.out_dir:
            ap.error("--verify-unit requires --out-dir")
        info = emit_verify_unit(args.verify_unit, args.out_dir, max_regions=args.max_regions, include_dags=args.include_dags)
        print(
            f"VERIFY_UNIT mod={info['mod']} regions={info['regions']} "
            f"entries={','.join(info['entries'])} harness={info['harness']}"
        )
        return 0

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
