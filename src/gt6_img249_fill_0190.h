#ifndef GT6_IMG249_FILL_0190_H
#define GT6_IMG249_FILL_0190_H

#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "gt6_perf_0190.h"

static SPU_THREAD_LOCAL int gt6_img249_fill_mode = -1;
static SPU_THREAD_LOCAL int gt6_img249_small_mode = -1;

#ifdef __cplusplus
extern "C" {
#endif
#if defined(_MSC_VER)
__declspec(selectany) void (*g_gt6_perf190_6688_cb)(
    int admitted, uint32_t reject_reason, uint32_t prefix_words) = 0;
#else
__attribute__((weak)) void (*g_gt6_perf190_6688_cb)(
    int admitted, uint32_t reject_reason, uint32_t prefix_words) = 0;
#endif
#ifdef __cplusplus
}
#endif

static inline void gt6_img249_perf190_note(int admitted, uint32_t reject_reason, uint32_t prefix_words)
{
    void (*const cb)(int, uint32_t, uint32_t) =
        __atomic_load_n(&g_gt6_perf190_6688_cb, __ATOMIC_RELAXED);
    if (__builtin_expect(cb != 0, 0))
        cb(admitted, reject_reason, prefix_words);
}

/* Skip only the prefix. The lifted last iteration still observes the
 * original destination word and supplies the final quadword and GPRs. */
static inline uint32_t gt6_img249_fill_prefix(spu_context* ctx)
{
    if (gt6_img249_fill_mode < 0) {
        const char* value = getenv("GT6_IMG249_FILL_0190");
        gt6_img249_fill_mode = !(value && !strcmp(value, "0"));
    }
    if (!gt6_img249_fill_mode) {
        gt6_img249_perf190_note(0, GT6_FILL_DISABLED, 0u);
        return 0;
    }
    if (!ctx->ls ||
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
        g_spu_ls_rdiag || g_spu_ls_wdiag ||
#endif
        g_spu_ls_watch_n || g_spu_direct <= 0 || !ctx->steps || ctx->irq_frame ||
        (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
        g_spu_stack_reset_hint[(0x6688u >> 2) & 1023u]) {
        gt6_img249_perf190_note(0, GT6_FILL_GUARD, 0u);
        return 0;
    }

    const uint32_t address = ctx->gpr[4]._u32[0];
    const uint32_t count = ctx->gpr[5]._u32[0];
    if (address & 3u) {
        gt6_img249_perf190_note(0, GT6_FILL_UNALIGNED, 0u);
        return 0;
    }
    if (address >= SPU_LS_SIZE || count > (SPU_LS_SIZE - address) / 4u) {
        gt6_img249_perf190_note(0, GT6_FILL_BOUNDS, 0u);
        return 0;
    }
    if (count < 5u) {
        /* Two words cost more to guard and advance than to execute directly. */
        if (count >= 3u && gt6_img249_small_mode < 0) {
            const char* value = getenv("GT6_IMG249_SMALL_0191");
            gt6_img249_small_mode = !(value && !strcmp(value, "0"));
        }
        if (count < 3u || !gt6_img249_small_mode) {
            gt6_img249_perf190_note(0, GT6_FILL_SHORT_COUNT, 0u);
            return 0;
        }
    }
    const uint32_t last = address + (count - 1u) * 4u;
    for (uint32_t pg = address >> SPU_CODE_PAGE_SHIFT; pg <= last >> SPU_CODE_PAGE_SHIFT; ++pg) {
        if (ctx->resident_code_pages[pg >> 6] & (UINT64_C(1) << (pg & 63u))) {
            gt6_img249_perf190_note(0, GT6_FILL_CODE_PAGE, 0u);
            return 0;
        }
    }

    uint8_t* const out = ctx->ls + address;
    const uint32_t prefix = count - 1u;
    const uint32_t value = ctx->gpr[6]._u32[0];
    if (prefix < 4u) {
        const uint32_t first = __builtin_bswap32(value);
        memcpy(out, &first, sizeof(first));
        if (prefix >= 2u) {
            const uint32_t second = __builtin_bswap32(value + 256u);
            memcpy(out + 4u, &second, sizeof(second));
        }
        if (prefix == 3u) {
            const uint32_t third = __builtin_bswap32(value + 512u);
            memcpy(out + 8u, &third, sizeof(third));
        }
    } else {
        uint32_t i = 0;
#if SPU_X86
        const __m128i swap = _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
        __m128i lanes = _mm_add_epi32(_mm_set1_epi32((int)value), _mm_setr_epi32(0, 256, 512, 768));
        for (; i + 4u <= prefix; i += 4u) {
            _mm_storeu_si128((__m128i*)(out + i * 4u), _mm_shuffle_epi8(lanes, swap));
            lanes = _mm_add_epi32(lanes, _mm_set1_epi32(1024));
        }
#endif
        for (; i < prefix; ++i) {
            const uint32_t word = __builtin_bswap32(value + i * 256u);
            memcpy(out + i * 4u, &word, sizeof(word));
        }
    }
    for (unsigned lane = 0; lane < 4u; ++lane) {
        ctx->gpr[4]._u32[lane] += prefix * 4u;
        ctx->gpr[5]._u32[lane] -= prefix;
        ctx->gpr[6]._u32[lane] += prefix * 256u;
    }
    gt6_img249_perf190_note(1, 0u, prefix);
    return prefix;
}

#endif
