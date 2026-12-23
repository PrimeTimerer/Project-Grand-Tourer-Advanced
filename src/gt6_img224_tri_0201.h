#ifndef GT6_IMG224_TRI_0201_H
#define GT6_IMG224_TRI_0201_H
/* Hash-pinned 68A0..6974 only. BE halfwords, three outcode bytes and
 * ordered compaction. No DMA or tag operations in this interval. */
#include "spu_context.h"
#include "spu_helpers.h"
#include <stdlib.h>

#ifdef SPU_DIRECT_TAILCALLS
static SPU_THREAD_LOCAL int gt6_tri201_mode = -1;
static inline int gt6_tri201_enabled(void)
{
    if (__builtin_expect(gt6_tri201_mode < 0, 0)) {
        const char* e = getenv("GT6_IMG224_TRI_0201");
        gt6_tri201_mode = !(e && !strcmp(e, "0"));
    }
    return gt6_tri201_mode;
}

static inline int gt6_tri201_interrupt(const spu_context* ctx)
{
    return ctx->int_enable &&
        (__atomic_load_n(&ctx->event_status, __ATOMIC_ACQUIRE) & ctx->event_mask);
}

/* Run a prefix only. The original last iteration materializes all scratch
 * registers except 70..75 on a rejected triangle. Those six registers hold
 * the three load/store pairs of the most recent accepted triangle. Save the
 * pre-store quadwords, including a possible boundary, and rebuild them once.
 * The cursors advance on all four lanes, just as in the original ai. */
static inline unsigned gt6_tri201_prefix(spu_context* ctx)
{
    u128* const r = ctx->gpr;
    const uint32_t left = r[21]._u32[0] - r[18]._u32[0];
    if (left < 9u || left > 3u * 512u || left % 3u ||
        r[17]._u32[0] != 65535u || !gt6_tri201_enabled() ||
        !ctx->ls || ctx->irq_frame || SPU__TRAMP(ctx) || !ctx->steps ||
        g_spu_direct <= 0 || g_spu_stack_reset_hint[(0x68a0u >> 2) & 1023u] ||
        g_spu_stack_reset_hint[(0x6970u >> 2) & 1023u]) return 0;
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    if (g_spu_ls_rdiag || g_spu_ls_wdiag) return 0;
#endif
    const uint32_t src = r[9]._u32[0];
    const uint32_t dst = r[87]._u32[0] + 2u * r[91]._u32[0];
    const uint32_t flags = r[85]._u32[0];
    const uint32_t bytes = 2u * (left - 3u);
    if (((src | dst) & 1u) || src > SPU_LS_SIZE - bytes ||
        dst > SPU_LS_SIZE - bytes) return 0;
    const uint32_t end_page = (dst + bytes - 1u) >> SPU_CODE_PAGE_SHIFT;
    for (uint32_t pg = dst >> SPU_CODE_PAGE_SHIFT; pg <= end_page; ++pg) {
        if (ctx->resident_code_pages[pg >> 6] & (UINT64_C(1) << (pg & 63u))) return 0;
    }

    uint8_t* const ls = ctx->ls;
    uint32_t out = dst, done = 0, ax = 0, bx = 0, cx = 0;
    u128 first = {0}, last = {0};
    for (; done < bytes; done += 6u) {
        const uint8_t* p = ls + src + done;
        const uint32_t a = (uint32_t)p[0] * 256u + p[1];
        const uint32_t b = (uint32_t)p[2] * 256u + p[3];
        const uint32_t c = (uint32_t)p[4] * 256u + p[5];
        const uint8_t common = ls[(flags + a) & SPU_LS_MASK] &
                               ls[(flags + b) & SPU_LS_MASK] &
                               ls[(flags + c) & SPU_LS_MASK];
        /* Until this point no part of this triangle is externally committed.
         * If a boundary cannot be folded, the raw body takes it instead. */
        if (__builtin_expect(gt6_tri201_interrupt(ctx) || g_spu_direct <= 0, 0)) break;
        if (common) continue;
        first = spu_ls_read128(ctx, out);
        last = ((out & 15u) >= 12u) ? spu_ls_read128(ctx, out + 4u) : first;
        ax = a; bx = b; cx = c;
        /* Read all six bytes before the first store, including for aliases. */
        ls[out] = (uint8_t)(a >> 8); ls[out+1] = (uint8_t)a;
        ls[out+2] = (uint8_t)(b >> 8); ls[out+3] = (uint8_t)b;
        ls[out+4] = (uint8_t)(c >> 8); ls[out+5] = (uint8_t)c;
        out += 6u;
    }
    if (!done) return 0;
    if (out != dst) {
        const u128 at = spu_splat_u32(out - 6u);
        const uint32_t pos = (out - 6u) & 15u;
        r[75] = first;
        r[74] = spu_shufb(spu_splat_u32(ax), r[75], spu_chd(at, 0));
        r[73] = pos == 14u ? last : r[74];
        r[72] = spu_shufb(spu_splat_u32(bx), r[73], spu_chd(at, 2));
        r[71] = pos == 12u ? last : r[72];
        r[70] = spu_shufb(spu_splat_u32(cx), r[71], spu_chd(at, 4));
        r[91] = spu_a(r[91], spu_splat_u32((out-dst)/2u));
    }
    r[18] = spu_a(r[18], spu_splat_u32(done/2u));
    r[9] = spu_a(r[9], spu_splat_u32(done));
    return done / 6u;
}
#endif
#endif
