#ifndef GT6_IMG236_0209_H
#define GT6_IMG236_0209_H

#include "gt6_img236_0190.h"
#include "spu_helpers.h"

#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS)
static int gt6_img236_bulk_0209_mode = -1;

static inline int gt6_img236_bulk_enabled0209(void)
{
    int mode = __atomic_load_n(&gt6_img236_bulk_0209_mode, __ATOMIC_RELAXED);
    if (__builtin_expect(mode < 0, 0)) {
        const char* env = getenv("GT6_IMG236_BULK_0209");
        mode = !(env && !strcmp(env, "0"));
        __atomic_store_n(&gt6_img236_bulk_0209_mode, mode, __ATOMIC_RELAXED);
    }
    return mode;
}

/* 25DE8 copies four words per iteration. Preserve its original final
 * iteration so every scratch register and the descriptor update survive. */
static inline uint32_t gt6_img236_suffix0209(spu_context* ctx)
{
    u128* const g = ctx->gpr;
    const uint32_t count = g[18]._u32[0] - g[16]._u32[0];
    if (count <= 1u || count > 7u || !gt6_img236_bulk_enabled0209() ||
        !ctx->ls || ctx->pc != 0x25DE8u || g_spu_direct <= 0 || !ctx->steps ||
        ctx->irq_frame || g_spu_ls_watch_n ||
        (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
        g_spu_stack_reset_hint[(0x25DE8u >> 2) & 1023u]) return 0;
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    if (g_spu_ls_rdiag || g_spu_ls_wdiag) return 0;
#endif
    const uint32_t d = g[17]._u32[0], s = g[15]._u32[0];
    const uint32_t bytes = count * 16u;
    if (((d | s) & 3u) || d > SPU_LS_SIZE - bytes || s > SPU_LS_SIZE - bytes)
        return 0;
    const uint32_t de = d + bytes, se = s + bytes;
    /* The lifted loop reads and writes rounded-down quadwords. Guard the
     * full envelopes, including the original last iteration. */
    if (((de + 15u) & ~15u) > (s & ~15u) && ((se + 15u) & ~15u) > (d & ~15u))
        return 0;
    if (gt6_img236_code190(ctx, d, de) || gt6_img236_code190(ctx, s, se)) return 0;

    const uint32_t prefix = count - 1u;
    const uint32_t copied = prefix * 16u;
    memcpy(ctx->ls + d, ctx->ls + s, copied);
    g[15] = spu_ai(g[15], (int)copied);
    g[17] = spu_ai(g[17], (int)copied);
    g[16] = spu_ai(g[16], (int)prefix);
    return prefix;
}
#endif
#endif
