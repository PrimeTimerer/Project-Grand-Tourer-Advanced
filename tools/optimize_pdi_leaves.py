#!/usr/bin/env python3
"""Optimized PDI leaves of the car vertex job (module 9039b3cc346b) in V2 form.

  optimize_pdi_leaves.py              apply (idempotent)
  optimize_pdi_leaves.py --check      read-only: every region is in place and is what this tool writes
  optimize_pdi_leaves.py --restore    put the lifted bodies back
  optimize_pdi_leaves.py --pin        print the SHA-256 of the lifted bodies (to review and paste into PINNED)
  optimize_pdi_leaves.py --fixture D  write D/pdi_leaves_cases.inc for tools/tests/test_pdi_leaves.c

[GT6 0276] V2 upgrade over the original 6-leaf transform:
  - Adds 10 measured SmoothMesh winners (16 total): 8 single-block FP loops plus 3 fused multi-chunk
    SPU_DIRECT vertex loops (000124D8, 00012910, 00012CB0), turning 00012910 from an unfused spill
    regression into a net win and eliminating per-vertex register spill/reload across split chunks.
  - Uses gt6_pdi_u32() (_mm_cvtsi128_si32) for scalar word-0 reads to prevent Clang's {i32, i96}
    SROA split on local u128 registers.
  - Caches uint8_t* const _ls = ctx->ls and calls spu_ls_read128_ls / spu_ls_write128_ls.
  - Uses per-leaf measured promotion policy ("all": all touched regs; "wo": written regs only so
    read-only shuffle masks stay in ctx->gpr without stack spill bloat; "r5": r5+ locals).
  - Gated on gt6_pdi_ls_diag_off() (compile-time 1 under SPU_NO_LS_DIAG=1; checks g_spu_ls_rdiag/wdiag
    otherwise so LS watch callbacks keep r0-r4 live in ctx->gpr[]). Fused cycles additionally require
    SPU_DIRECT_TAILCALLS, g_spu_direct > 0, ctx->steps != 0, no stack-reset hint on member PCs, and
    !ctx->int_enable.

Every original lifted body (including all member chunks of fused cycles) is SHA-256 pinned and
preserved byte-for-byte behind the fast path.
"""
from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
MODULE = "jobmod_9039b3cc346b_e0030"
SOURCE = ROOT / "spu_jobs" / MODULE / "spu_recomp.c"
PREFIX = MODULE + "_spu_func_"

# Pinned SHA-256 of every untouched lifted function body (LF line ends).
PINNED = {
    "00008EF8": "a9fa168a29efffc84ef87cd800010c822e0d2910a9c0919ad0c2bf7bb3843752",
    "0000ADB0": "6075d183554360bf8098a1b190a6372d840c9006c59a78a4f2ef9e5e61811ba4",
    "0000C438": "7d38c04f00dd4504c9b2232e0aeae5a4f38e4465287e2d1d1bbc88b5b15a5eb1",
    "0000C578": "9c84a8a9705d6c6b32a083d3458874c9f9d272eb271597812320f60bf65ca6d1",
    "0000C8C8": "520571e8f5e830d6d328be22553f4e12f368e2c737c0e2e54472a1f6cd427e58",
    "0000CAE0": "c3bd930cd22e93e06906534f2fdca57b243d11691a3a0b14027480a5dc248664",
    "0000CCE8": "3a1c30ef35666678f9877bf691a55c8412af3c82b01aa5ff75e53d160acc95c4",
    "00010E60": "1e2ac056fe3c9e4d33d879f7c736e0654d0f4a2b7636de5938a7686a81d0d860",
    "00011A70": "08bf169bd7d225defbb11cac059074dc677757c97c975a07800340af015bff5f",
    "00011E18": "a8df5c8cdce07d17faf4fa41260d2783c73f7eaf098318fa6f8859b30669d6f1",
    "000122A0": "91ab032bed490963ce10ecfd7f06004a307fd181a0de9b5c39a694497da1a11d",
    "000124D8": "7d51ff2cd53c432d119d2bd84ec78c445f10eb906f328d99397834fc5fc299a8",
    "000125E0": "d0d9422e24ecb37e2eb663d8804c6161fa5a2f07021757d604f29d42d63d9fc0",
    "00012910": "e4f7278e39d6d44e2f6265d15d8c228819ffe3d28c7aab9f807d7841c25c8405",
    "00012A70": "59ad73086f665942fbd43c78433c0711794c701409587a5836c3f8025e1d3356",
    "00012A80": "03579162418b066af32eeab206343af7606e7d6713acc8a3dec6e3ab443f695a",
    "00012CB0": "4a6c88ce98a7b8b95875e6b05a436149e102d5130ba1996262b226a7e38b82e6",
    "00012DB4": "1ff120d55d2170f2d797531642e078e2b3c3ffc22bb8c8d9e09a5fc7c0e222f9",
    "00012DC0": "a81e5de45c9735b76595d157d75ba672bc9e34beb57210014a71ec7e16bdc3df",
    "00012DF0": "6c2d9edc04c1e638c150a97259f4cf356ce83d8b8eca0a9cecde7139d9babc16",
    "00012E70": "bffb960d97ce0e6b0ce6449fc229ae0e252b1187e2daa99f2b384c46195c6451",
    "00013010": "c4eab9300140265e91f9f278692d15d6c79019dec18b458257dd1ea72d242140",
    "000134D8": "6dd182376e321f8dd9baa99c2a7eee7cf9bf61d0eb6ebfe3d1bf9426323ce0e2",
    "00013E88": "10df90a1022ae85b788bcc6b076e79529ad88cae98340ee68c9e8436e82f094b",
    "00014210": "b7211f7493c4a8b57c67f33f714d653a6b9422d6e8e5884a0d67cb9d1b8d6604",
}

# Measured per-leaf promotion policy (verified with test_pdi_leaves under build-release flags).
LEAVES = {
    "00008EF8": "fill",
    "0000ADB0": "wo",
    "0000C438": "all",
    "0000C578": "all",
    "0000C8C8": "r5",
    "0000CAE0": "all",
    "0000CCE8": "all",
    "00010E60": "all",
    "00011A70": "wo",
    "00011E18": "wo",
    "000122A0": "all",
    "000124D8": "cycle",
    "00012910": "cycle",
    "00012CB0": "cycle",
    "00013010": "wo",
    "000134D8": "wo",
    "00013E88": "wo",
    "00014210": "wo",
}

# Multi-chunk SPU_DIRECT loops fused at their loop head (interior chunks remain intact for fallback).
CYCLES = {
    "000124D8": ["000124D8", "000125E0"],
    "00012910": ["00012910", "00012A70", "00012A80"],
    "00012CB0": ["00012CB0", "00012DB4", "00012DC0", "00012DF0", "00012E70"],
}

PRELUDE_BEGIN = "/* GT6_PDI_LEAVES2_PRELUDE_BEGIN */\n"
PRELUDE_END = "/* GT6_PDI_LEAVES2_PRELUDE_END */\n"
PRELUDE = PRELUDE_BEGIN + r'''/* tools/optimize_pdi_leaves.py (V2). g_gt6_pdi_leaves2: -1 = not read yet, 0 = lifted bodies, 1 = fast paths.
 * It is read at every call, so the port may change it between two calls (GT6_AB "vleaves"). */
#include <stdlib.h>
#include <string.h>
#if defined(_MSC_VER)
__declspec(selectany) int g_gt6_pdi_leaves2 = -1;
#else
__attribute__((weak)) int g_gt6_pdi_leaves2 = -1;
#endif
static inline int gt6_pdi_leaves2_enabled(void)
{
#if defined(__clang__) || defined(__GNUC__)
    int v = __atomic_load_n(&g_gt6_pdi_leaves2, __ATOMIC_RELAXED);
#else
    int v = g_gt6_pdi_leaves2;
#endif
    if (__builtin_expect(v < 0, 0)) {
        const char* native = getenv("GT6_NATIVE_PDI_LEAVES");
        const char* off = getenv("GT6_PDI_LEAVES2");
        v = native && native[0] == '1' && native[1] == '\0' && !(off && off[0] == '0' && off[1] == '\0');
#if defined(__clang__) || defined(__GNUC__)
        int initial = -1;
        if (!__atomic_compare_exchange_n(&g_gt6_pdi_leaves2, &initial, v, 0,
                                         __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            v = initial;
#else
        g_gt6_pdi_leaves2 = v;
#endif
    }
    return v;
}
static inline int gt6_pdi_ls_diag_off(void)
{
#if defined(SPU_NO_LS_DIAG) && SPU_NO_LS_DIAG
    return 1;
#else
    return g_spu_ls_rdiag == 0 && g_spu_ls_wdiag == 0;
#endif
}
#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS)
static int gt6_pdi_8ef8_fast = -1;
static int gt6_pdi_14210_fast = -1;
static inline int gt6_pdi_leaf_enabled(int* flag, const char* env)
{
    int enabled = __atomic_load_n(flag, __ATOMIC_RELAXED);
    if (__builtin_expect(enabled < 0, 0)) {
        const char* value = getenv(env);
        enabled = !(value && value[0] == '0' && value[1] == '\0');
        __atomic_store_n(flag, enabled, __ATOMIC_RELAXED);
    }
    return enabled;
}
/* Resident-code stores have observable per-store callbacks. Check only pages
 * touched by this contiguous fill before issuing any wide stores. */
static inline int gt6_pdi_fill_clear(const spu_context* ctx, uint32_t start, uint32_t end)
{
    const unsigned first = start >> SPU_CODE_PAGE_SHIFT;
    const unsigned last = (end - 1u) >> SPU_CODE_PAGE_SHIFT;
    for (unsigned word = first >> 6; word <= (last >> 6); ++word) {
        uint64_t mask = UINT64_MAX;
        if (word == (first >> 6)) mask &= UINT64_MAX << (first & 63u);
        if (word == (last >> 6)) mask &= UINT64_MAX >> (63u - (last & 63u));
        if (ctx->resident_code_pages[word] & mask) return 0;
    }
    return 1;
}
/* Scalar word-0 extract without Clang {i32, i96} SROA splitting of local u128 values. */
static inline uint32_t gt6_pdi_u32(u128 v)
{
    __m128i m;
    memcpy(&m, &v, 16);
    return (uint32_t)_mm_cvtsi128_si32(m);
}
/* spu_csflt / spu_cuflt where the SPU float mode is known (the caller tested spu__x8_rz() and nothing in a leaf
 * changes it): the same expressions as in spu_helpers.h [GT6 0052], without asking the mode again. */
#if !defined(SPU_CXFLT_EXACT_ONLY)
#define GT6_PDI_CXFLT_RANGE(i8) (__builtin_constant_p(i8) && ((i8) & 0xFF) >= 29 && ((i8) & 0xFF) <= 250)
#else
#define GT6_PDI_CXFLT_RANGE(i8) 0
#endif
SPU__XE_INLINE u128 gt6_pdi_csflt_rz(u128 a, int i8)
{
    if (GT6_PDI_CXFLT_RANGE(i8))
        return spu__xe_st(_mm_castps_si128(_mm_mul_ps(_mm_cvtepi32_ps(spu__xe_ld(a)), spu__xe_pow2((i8 & 0xFF) - 155))));
    return spu_csflt(a, i8);
}
SPU__XE_INLINE u128 gt6_pdi_cuflt_rz(u128 a, int i8)
{
    if (GT6_PDI_CXFLT_RANGE(i8)) {
        const __m128i v = spu__xe_ld(a);
        const __m128 hi = _mm_cvtepi32_ps(_mm_srli_epi32(v, 16)), lo = _mm_cvtepi32_ps(_mm_and_si128(v, _mm_set1_epi32(0xFFFF)));
        return spu__xe_st(_mm_castps_si128(_mm_mul_ps(_mm_fmadd_ps(hi, _mm_set1_ps(65536.0f), lo), spu__xe_pow2((i8 & 0xFF) - 155))));
    }
    return spu_cuflt(a, i8);
}
#endif
''' + PRELUDE_END

FORBIDDEN = ("spu_rdch", "spu_wrch", "spu_rchcnt", "spu_drain_call", "spu_indirect_branch", "g_spu_trampoline_fn",
             "spu_stop", "host_depth", "SPU_DRAIN", "spu_img_restore", "int_enable", "SPU_INDIRECT", "SPU_CALL")
FLOAT = {
    "fm": "spu__xr_fm({})",
    "fma": "spu__xr_fma({}, 0, 0)",
    "fms": "spu__xr_fma({}, 0, 0x80000000u)",
    "fnms": "spu__xr_fma({}, 0x80000000u, 0)",
    "fa": "spu__xr_fa({}, 0)",
    "fs": "spu__xr_fa({}, 0x80000000u)",
    "csflt": "gt6_pdi_csflt_rz({})",
    "cuflt": "gt6_pdi_cuflt_rz({})",
}
FLOAT_RE = re.compile(r"\bspu_(" + "|".join(FLOAT) + r")\(([^()]*)\)")

FILL = r'''        const uint32_t address = gt6_pdi_u32(ctx->gpr[3]);
        const uint32_t start_ls = address & (SPU_LS_MASK & ~15u);
        const uint32_t count = gt6_pdi_u32(ctx->gpr[4]);
        if (!(address & 15u) && count <= (SPU_LS_SIZE - start_ls) / 16u &&
            gt6_pdi_fill_clear(ctx, start_ls, start_ls + count * 16u)) {
            uint8_t* dst = ctx->ls + start_ls;
            const __m128i initial = spu__xe_ld(ctx->gpr[5]);
            const __m128i swap32 = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4,
                                               11, 10, 9, 8, 15, 14, 13, 12);
            const __m256i swap_pair = _mm256_broadcastsi128_si256(swap32);
            const __m128i one = _mm_set1_epi32(1);
            __m256i value = _mm256_set_m128i(_mm_add_epi32(initial, one), initial);
            for (uint32_t i = 0; i < count / 2u; ++i) {
                _mm256_storeu_si256((__m256i*)(dst + i * 32u), _mm256_shuffle_epi8(value, swap_pair));
                value = _mm256_add_epi32(value, _mm256_set1_epi32(2));
            }
            if (count & 1u)
                _mm_storeu_si128((__m128i*)(dst + (count - 1u) * 16u),
                                 _mm_shuffle_epi8(_mm256_castsi256_si128(value), swap32));
            const __m128i n = _mm_set1_epi32((int)count);
            const u128 final_value = spu__xe_st(_mm_add_epi32(initial, n));
            ctx->gpr[3] = spu__xe_st(_mm_add_epi32(spu__xe_ld(ctx->gpr[3]), _mm_slli_epi32(n, 4)));
            ctx->gpr[4] = spu__xe_st(_mm_sub_epi32(spu__xe_ld(ctx->gpr[4]), n));
            ctx->gpr[43] = final_value;
            ctx->gpr[5] = final_value;
            SPU_DIRECT(ctx, 0x8F10, jobmod_9039b3cc346b_e0030_spu_func_00008F10);
        }
'''


def sha256(text: str) -> str:
    return hashlib.sha256(text.encode()).hexdigest()


def name(addr: str) -> str:
    return PREFIX + addr


def begin(addr: str) -> str:
    return f"/* GT6_PDI_LEAF_{addr}_BEGIN */\n"


def end(addr: str) -> str:
    return f"/* GT6_PDI_LEAF_{addr}_END */\n"


def fallback(addr: str) -> str:
    return f"    /* GT6_PDI_LEAF_{addr}_ORIGINAL_FALLBACK */\n"


def verify_original(addr: str, body: str) -> None:
    if addr not in PINNED or not PINNED[addr] or sha256(body) != PINNED[addr]:
        raise ValueError(f"{addr}: the lifted body is not the reviewed one; no source written")


def registers(inner: str, mode: str) -> tuple[list[int], list[int]]:
    min_r = 5 if mode == "r5" else 0
    regs = sorted({int(x) for x in re.findall(r"ctx->gpr\[(\d+)\]", inner) if int(x) >= min_r})
    writes = sorted({int(x) for x in re.findall(r"ctx->gpr\[(\d+)\]\s*=(?!=)", inner) if int(x) >= min_r})
    if mode == "wo":
        return writes, writes
    return regs, writes


def flush_text(writes: list[int]) -> str:
    return " ".join(f"ctx->gpr[{r}] = gpr_{r};" for r in writes)


def add_budget(text: str, flush: str) -> str:
    """Test only: leave after a given number of loop passes, the registers written back."""
    out, _ = re.subn(r"^(\s*)(if \([^\n]*\) goto (?:pdi_rz_)?loc_[0-9A-F]+;)$",
                     lambda m: f"{m[1]}if (--test_budget == 0) {{ {flush} SPU_RET(ctx); }}\n{m[1]}{m[2]}", text, flags=re.M)
    return out


def fast_body(addr: str, inner: str, mode: str, budget: bool = False) -> tuple[str, str, list[int], list[int]]:
    """The fast path's statements and the declarations of its locals."""
    if any(token in inner for token in FORBIDDEN):
        raise ValueError(f"{addr} is not a pure leaf any more")
    if "SPU_RET(ctx);" not in inner and "SPU_DIRECT(ctx," not in inner:
        raise ValueError(f"{addr}: no way out found")
    regs, writes = registers(inner, mode)
    rset = set(regs)
    uses_ls = "spu_ls_read128(" in inner or "spu_ls_write128(" in inner

    def sub_u32(m: re.Match) -> str:
        r = int(m.group(1))
        return f"gt6_pdi_u32(gpr_{r})" if r in rset else m.group(0)

    def sub_gpr(m: re.Match) -> str:
        r = int(m.group(1))
        return f"gpr_{r}" if r in rset else m.group(0)

    fast = re.sub(r"ctx->gpr\[(\d+)\]\._u32\[0\]", sub_u32, inner)
    fast = re.sub(r"ctx->gpr\[(\d+)\](?!\.)", sub_gpr, fast)
    if re.search(r"\bgpr_\d+\._", fast):
        raise ValueError(f"{addr}: unexpected narrow union access on promoted local")
    if uses_ls:
        fast = fast.replace("spu_ls_read128(ctx, ", "spu_ls_read128_ls(ctx, _ls, ")
        fast = fast.replace("spu_ls_write128(ctx, ", "spu_ls_write128_ls(ctx, _ls, ")
    fast = re.sub(r"\bloc_([0-9A-F]+)\b", r"pdi_rz_loc_\1", fast)
    fast, count = FLOAT_RE.subn(lambda m: FLOAT[m[1]].format(m[2]), fast)
    if FLOAT_RE.search(fast) or re.search(r"\bspu_(?:" + "|".join(FLOAT) + r")\(", fast):
        raise ValueError(f"{addr}: a float operation was left in its mode-asking form")
    expected = len(re.findall(r"\bspu_(?:" + "|".join(FLOAT) + r")\(", inner))
    if count != expected:
        raise ValueError(f"{addr}: {expected} float operations, {count} rewritten")
    flush = flush_text(writes)
    ways_out = fast.count("SPU_RET(ctx);") + fast.count("SPU_DIRECT(ctx,")
    if flush:
        fast = fast.replace("SPU_RET(ctx);", flush + " SPU_RET(ctx);").replace("SPU_DIRECT(ctx,", flush + " SPU_DIRECT(ctx,")
    if fast.count("SPU_RET(ctx);") + fast.count("SPU_DIRECT(ctx,") != ways_out:
        raise ValueError(f"{addr}: ways out changed")
    if budget:
        fast = add_budget(fast, flush)
    init = ("        uint8_t* const _ls = ctx->ls;\n" if uses_ls else "")
    init += "".join(f"        u128 gpr_{r} = ctx->gpr[{r}];\n" for r in regs)
    return init, fast, regs, writes


def combine_cycle_inner(head: str, chain: list[str], bodies: dict[str, str]) -> tuple[str, str]:
    """Fuse a straight-line multi-chunk SPU_DIRECT cycle into one loop body; returns (inner, counter_reg)."""
    parts = []
    ctr = "-1"
    for idx, a in enumerate(chain):
        body = bodies[a]
        verify_original(a, body)
        inn = body[body.index("{") + 1:body.rfind("}")]
        if any(token in inn for token in FORBIDDEN):
            raise ValueError(f"{a}: forbidden token inside fused cycle {head}")
        nxt = chain[(idx + 1) % len(chain)]
        target_sym = name(nxt)
        if idx == 0:
            parts.append(f"\nloc_{head}:\n")
        if idx + 1 < len(chain):
            pat = rf"\s*\{{\s*SPU_DIRECT\(ctx,\s*0x[0-9A-Fa-f]+,\s*{target_sym}\);\s*\}}\s*$"
            new_inn, n = re.subn(pat, "\n", inn)
            if n != 1 or "SPU_DIRECT(" in new_inn or "SPU_RET(" in new_inn:
                raise ValueError(f"{a}: unexpected control flow in fused cycle {head}")
            parts.append(new_inn)
        else:
            pat = rf"if \(ctx->gpr\[(\d+)\]\._u32\[0\] != 0\) \{{ SPU_DIRECT\(ctx, 0x[0-9A-Fa-f]+, {target_sym}\); \}}"
            m = re.search(pat, inn)
            if not m:
                raise ValueError(f"{a}: backedge to {head} not found")
            ctr = m.group(1)
            new_inn = inn[:m.start()] + f"if (ctx->gpr[{ctr}]._u32[0] != 0) goto loc_{head};" + inn[m.end():]
            if "SPU_DIRECT(" in new_inn:
                raise ValueError(f"{a}: unexpected SPU_DIRECT remaining in fused cycle {head}")
            parts.append(new_inn)
    return "".join(parts), ctr


def transform_body(addr: str, body: str, all_bodies: dict[str, str] | None = None, budget: bool = False) -> str:
    verify_original(addr, body)
    mode = LEAVES[addr]
    start = body.index("{") + 1
    if mode == "cycle":
        assert all_bodies is not None
        chain = CYCLES[addr]
        combined, _ = combine_cycle_inner(addr, chain, all_bodies)
        init, fast, _, _ = fast_body(addr, combined, "wo", budget)
        hints = " || ".join(f"g_spu_stack_reset_hint[(0x{a}u >> 2) & 1023u]" for a in chain)
        gate = (f"gt6_pdi_leaves2_enabled() && spu__x8_rz() && gt6_pdi_ls_diag_off() && "
                f"(g_spu_direct > 0) && ctx->steps && !({hints}) && "
                f"!(ctx->int_enable && (ctx->event_status & ctx->event_mask)) && !ctx->irq_frame")
        guard = "#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS) && defined(SPU_DIRECT_TAILCALLS)"
        comment = (f"    /* tools/optimize_pdi_leaves.py (V2 fused cycle {' -> '.join(chain)}): written regs in locals,\n"
                   f"     * cached _ls, gt6_pdi_u32() SROA fix, RZ float forms. Untouched chunks stay below for fallback. */")
    elif mode == "fill":
        init = ""
        fast = FILL
        gate = ('gt6_pdi_u32(ctx->gpr[4]) > 3u && gt6_pdi_leaves2_enabled() && '
                'gt6_pdi_ls_diag_off() && ctx->ls == ctx->ls_store && '
                'gt6_pdi_leaf_enabled(&gt6_pdi_8ef8_fast, "GT6_SPU_8EF8_FAST")')
        if budget:
            gate += " && gt6_pdi_u32(ctx->gpr[4]) < test_budget"
        guard = "#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS)"
        comment = "    /* Use the lifted loop for short, wrapped, unaligned or observable stores. */"
    else:
        inner = body[start:body.rfind("}")]
        init, fast, _, _ = fast_body(addr, inner, mode, budget)
        diag_term = " && gt6_pdi_ls_diag_off()" if mode != "r5" else ""
        gate = f"gt6_pdi_leaves2_enabled() && spu__x8_rz(){diag_term}"
        if addr == "00014210":
            gate += ' && gt6_pdi_leaf_enabled(&gt6_pdi_14210_fast, "GT6_SPU_14210_FAST")'
        guard = "#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS)"
        comment = (f"    /* tools/optimize_pdi_leaves.py (V2 mode={mode}): pure leaf, cached _ls, gt6_pdi_u32() SROA fix,\n"
                   f"     * RZ float forms. The untouched lifted body stays below for fallback. */")
    tail = body[start:]
    if budget and mode != "cycle":
        tail = add_budget(tail, "")
    return body[:start] + f"\n{guard}\n{comment}\n    if ({gate}) {{\n" + init + fast + "    }\n#endif\n" + fallback(addr) + tail


def region(addr: str, body: str, all_bodies: dict[str, str] | None = None) -> str:
    return begin(addr) + transform_body(addr, body, all_bodies) + end(addr)


def extract_plain_body(text: str, addr: str) -> tuple[int, int, str]:
    start = text.index("void " + name(addr) + "(spu_context* ctx) {")
    stop = text.index("\nvoid ", start + 1) + 1
    return start, stop, text[start:stop]


def locate(text: str, addr: str) -> tuple[int, int, str, bool]:
    b, e, f = begin(addr), end(addr), fallback(addr)
    if b in text:
        if text.count(b) != 1 or text.count(e) != 1:
            raise ValueError(f"{addr}: ambiguous generated region")
        start = text.index(b)
        stop = text.index(e, start) + len(e)
        current = text[start:stop]
        body = "void " + name(addr) + "(spu_context* ctx) {" + current[current.index(f) + len(f):-len(e)]
        verify_original(addr, body)
        return start, stop, body, True
    start, stop, body = extract_plain_body(text, addr)
    verify_original(addr, body)
    return start, stop, body, False


def strip_prelude(text: str) -> str:
    if PRELUDE_BEGIN not in text:
        return text
    if text.count(PRELUDE_BEGIN) != 1 or text.count(PRELUDE_END) != 1:
        raise ValueError("ambiguous prelude")
    a = text.index(PRELUDE_BEGIN)
    b = text.index(PRELUDE_END, a) + len(PRELUDE_END)
    return text[:a] + text[b:]


def all_plain_bodies(text: str) -> dict[str, str]:
    plain = strip_prelude(text)
    out = {}
    for addr in sorted(PINNED):
        if begin(addr) in plain:
            _, _, body, _ = locate(plain, addr)
        else:
            _, _, body = extract_plain_body(plain, addr)
        verify_original(addr, body)
        out[addr] = body
    return out


def rewrite(text: str, restore: bool) -> tuple[str, int]:
    bodies = all_plain_bodies(text)
    text = strip_prelude(text)
    applied = 0
    for addr in sorted(LEAVES):
        start, stop, body, was = locate(text, addr)
        verify_original(addr, body)
        if was and text[start:stop] == region(addr, body, bodies):
            applied += 1
        text = text[:start] + (body if restore else region(addr, body, bodies)) + text[stop:]
    if not restore:
        first = min(text.index(begin(addr)) for addr in LEAVES)
        text = text[:first] + PRELUDE + text[first:]
    return text, applied


def fixture(text: str, out: Path) -> None:
    """Both forms of every leaf (and full multi-chunk chains for cycles) for tools/tests/test_pdi_leaves.c."""
    out.mkdir(parents=True, exist_ok=True)
    bodies = all_plain_bodies(text)
    parts = []
    table = []
    stubs = set()
    for addr in sorted(LEAVES):
        mode = LEAVES[addr]
        body = bodies[addr]
        if mode == "cycle":
            chain = CYCLES[addr]
            for c in chain:
                parts.append(f"__declspec(noinline) static void orig_cyc_{addr}_{c}(spu_context* ctx);")
            ctr = "-1"
            for idx, c in enumerate(chain):
                inn = bodies[c][bodies[c].index("{") + 1:bodies[c].rfind("}")]
                nxt = chain[(idx + 1) % len(chain)]
                tsym = name(nxt)
                if idx + 1 < len(chain):
                    inn_r = inn.replace(tsym, f"orig_cyc_{addr}_{nxt}")
                else:
                    m = re.search(rf"^(\s*)(if \(ctx->gpr\[(\d+)\]\._u32\[0\] != 0\) \{{ SPU_DIRECT\(ctx, 0x[0-9A-Fa-f]+, {tsym}\); \}})$", inn, re.M)
                    assert m
                    ctr = m.group(3)
                    rep = (f"{m.group(1)}if (--test_budget == 0) {{ SPU_RET(ctx); }}\n"
                           f"{m.group(1)}{m.group(2).replace(tsym, f'orig_cyc_{addr}_{nxt}')}")
                    inn_r = inn[:m.start()] + rep + inn[m.end():]
                parts.append(f"__declspec(noinline) static void orig_cyc_{addr}_{c}(spu_context* ctx) {{{inn_r}}}")
            parts.append(f"__declspec(noinline) static void original_{addr}(spu_context* ctx) {{ orig_cyc_{addr}_{addr}(ctx); }}")
            combined, _ = combine_cycle_inner(addr, chain, bodies)
            init, fast, regs, writes = fast_body(addr, combined, "wo", budget=True)
            hints = " || ".join(f"g_spu_stack_reset_hint[(0x{a}u >> 2) & 1023u]" for a in chain)
            gate = (f"gt6_pdi_leaves2_enabled() && spu__x8_rz() && gt6_pdi_ls_diag_off() && "
                    f"(g_spu_direct > 0) && ctx->steps && !({hints}) && "
                    f"!(ctx->int_enable && (ctx->event_status & ctx->event_mask)) && !ctx->irq_frame")
            parts.append(
                f"__declspec(noinline) static void native_{addr}(spu_context* ctx) {{\n"
                f"#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS) && defined(SPU_DIRECT_TAILCALLS)\n"
                f"    if ({gate}) {{\n{init}{fast}    }}\n#endif\n"
                f"    orig_cyc_{addr}_{addr}(ctx);\n}}\n"
            )
            table.append((addr, ctr, [], len(regs), len(writes), f"cycle({'->'.join(chain)})"))
        else:
            start = body.index("{") + 1
            original = body[:start] + add_budget(body[start:], "")
            native = transform_body(addr, body, bodies, budget=True)
            for label, src in (("original_", original), ("native_", native)):
                src = src[:src.rfind("}") + 1]
                parts.append(src.replace("void " + name(addr) + "(spu_context* ctx)",
                                         "__declspec(noinline) void " + label + addr + "(spu_context* ctx)", 1))
            if addr in ("00008EF8", "00014210"):
                for label, src in (("bench_original_", body), ("bench_native_", transform_body(addr, body, bodies))):
                    parts.append(src[:src.rfind("}") + 1].replace(
                        "void " + name(addr) + "(spu_context* ctx)",
                        "__declspec(noinline) static void " + label + addr + "(spu_context* ctx)", 1))
            regs, writes = registers(body[start:body.rfind("}")], mode)
            counter = re.findall(r"if \(ctx->gpr\[(\d+)\]\._u32\[0\] != 0\) goto loc_", body)
            targets = sorted(set(re.findall(r"SPU_DIRECT\(ctx, 0x[0-9A-Fa-f]+, (\w+)\)", body)))
            stubs.update(targets)
            table.append((addr, counter[0] if counter else "-1", targets, len(regs), len(writes), mode))
    head = PRELUDE + "".join(f"void {t}(spu_context* ctx) {{ stub_call(ctx, 0x{t[-8:]}u); }}\n" for t in sorted(stubs))
    parts.insert(0, head)
    parts.append("static const struct { const char* name; void (*original)(spu_context*); "
                 "void (*native)(spu_context*); int counter; } leaf_cases[] = {\n" +
                 "".join(f'    {{ "{a}", original_{a}, native_{a}, {c} }},\n' for a, c, _, _, _, _ in table) + "};\n")
    (out / "pdi_leaves_cases.inc").write_text("\n".join(parts), encoding="utf-8")
    for a, c, t, nr, nw, mode in table:
        print(f"{a} [{mode}]: counter r{c}, {nr} locals, {nw} written back, direct targets {', '.join(x[-8:] for x in t) or 'none'}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--check", action="store_true")
    action.add_argument("--restore", action="store_true")
    action.add_argument("--pin", action="store_true")
    action.add_argument("--fixture", type=Path)
    args = parser.parse_args()
    raw = SOURCE.read_bytes()
    text = raw.decode("utf-8").replace("\r\n", "\n")
    if args.pin:
        plain = strip_prelude(text)
        for addr in sorted(PINNED):
            if begin(addr) in plain:
                raise ValueError(f"{addr} is already transformed: --restore first")
            _, _, body = extract_plain_body(plain, addr)
            print(f'    "{addr}": "{sha256(body)}",')
        return
    if args.fixture:
        fixture(text, args.fixture)
        return
    # 0185 adds an independent kernel ahead of the pinned C8C8 V2 leaf.
    # Keep it in place for normal rewrites and restore the full lift on --restore.
    from optimize_spu_0185 import MARK, install
    bare = MARK.sub("", text)
    output, applied = rewrite(bare, args.restore)
    if bare != text and not args.restore:
        output = install(output)
    changed = output != text
    if args.check:
        if applied != len(LEAVES) or changed:
            raise ValueError(f"{applied} of {len(LEAVES)} leaves are in place" + (", and the file is not what this tool writes" if changed else ""))
        print(f"check: {applied} leaves in place, the file is what this tool writes")
        return
    if changed:
        newline = "\r\n" if b"\r\n" in raw else "\n"
        SOURCE.write_bytes(output.replace("\n", newline).encode())
    print(("restored" if args.restore else "applied") + f": {len(LEAVES)} leaves, file {'written' if changed else 'unchanged'}")


if __name__ == "__main__":
    main()
