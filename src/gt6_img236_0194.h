#ifndef GT6_IMG236_0194_H
#define GT6_IMG236_0194_H

#include "gt6_img236_0190.h"

#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS)
static int gt6_img236_last_0194_mode = -1;

static inline int gt6_img236_last_0194_on(const spu_context* ctx, uint32_t d,
    uint32_t s, uint32_t index, uint32_t limit)
{
    if (limit - index != 1u || ((d | s) & 3u) ||
        d > SPU_LS_SIZE - 132u || s > SPU_LS_SIZE - 128u ||
        ((d & ~15u) < s + 128u && (s & ~15u) < d + 132u) || g_spu_ls_watch_n)
        return 0;
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    if (g_spu_ls_rdiag || g_spu_ls_wdiag) return 0;
#endif
    if (gt6_img236_code190(ctx, d, d + 132u) ||
        gt6_img236_code190(ctx, s, s + 128u)) return 0;
    int enabled = __atomic_load_n(&gt6_img236_last_0194_mode, __ATOMIC_RELAXED);
    if (enabled < 0) {
        const char* e = getenv("GT6_IMG236_LAST_0194");
        enabled = !(e && !strcmp(e, "0"));
        __atomic_store_n(&gt6_img236_last_0194_mode, enabled, __ATOMIC_RELAXED);
    }
    return enabled;
}

static inline uint32_t gt6_img236_last_0194_word(const uint8_t* ptr)
{
    uint32_t word;
    memcpy(&word, ptr, sizeof word);
    return SPU_BSWAP32(word);
}
#endif
#endif
