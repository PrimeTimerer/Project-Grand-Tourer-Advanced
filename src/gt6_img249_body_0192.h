#ifndef GT6_IMG249_BODY_0192_H
#define GT6_IMG249_BODY_0192_H

#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"

#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS)
#define GT6_IMG249_BODY_0192_SIMD 1

static SPU_THREAD_LOCAL int gt6_img249_body_0192_mode = -1;

static inline int gt6_img249_body_eligible(const spu_context* ctx)
{
    return ctx->ls && g_spu_direct > 0 &&
        ctx->steps && !ctx->irq_frame && !g_spu_ls_watch_n && !g_spu_fix_count &&
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
        !g_spu_ls_rdiag && !g_spu_ls_wdiag &&
#endif
        !(ctx->int_enable && (ctx->event_status & ctx->event_mask)) &&
        !g_spu_stack_reset_hint[(ctx->pc >> 2) & 1023u];
}

static inline int gt6_img249_body_0192_on(const spu_context* ctx)
{
    if (gt6_img249_body_0192_mode < 0) {
        const char* e = getenv("GT6_BODY_0192");
        gt6_img249_body_0192_mode = !(e && !strcmp(e, "0"));
    }
    return gt6_img249_body_0192_mode && gt6_img249_body_eligible(ctx);
}

typedef struct {
    __m128i source_a;
    __m128i source_b;
    __m128i special;
} gt6_img249_body_mask192;

static inline gt6_img249_body_mask192 gt6_img249_body_prepare192(u128 control)
{
    /* Four-byte endian conversion in each word only. PSHUFB ignores
     * index bits 4..6 and returns zero for bit 7. Use that bit to disable
     * the unused source without blending on every reuse. */
    const __m128i raw = spu__x8_ld(control);
    const __m128i index = _mm_xor_si128(raw, _mm_set1_epi8(3));
    const __m128i high = _mm_set1_epi8((char)0x80);
    const __m128i disable_a = _mm_and_si128(_mm_slli_epi16(raw, 3), high);
    const __m128i lut = _mm_setr_epi8(0,0,0,0,0,0,(char)0xFF,(char)0x80, 0,0,0,0,0,0,0,0);
    const __m128i special_index = _mm_and_si128(_mm_srli_epi16(raw, 5), _mm_set1_epi8(7));
    const gt6_img249_body_mask192 mask = {
        _mm_or_si128(index, disable_a),
        _mm_or_si128(index, _mm_xor_si128(disable_a, high)),
        _mm_shuffle_epi8(lut, special_index)
    };
    return mask;
}

static inline u128 gt6_img249_body_shufb192(u128 a, u128 b, gt6_img249_body_mask192 mask)
{
    const __m128i x = _mm_shuffle_epi8(spu__x8_ld(a), mask.source_a);
    const __m128i y = _mm_shuffle_epi8(spu__x8_ld(b), mask.source_b);
    return spu__x8_st(_mm_or_si128(_mm_or_si128(x, y), mask.special));
}

#else
#define GT6_IMG249_BODY_0192_SIMD 0
#endif
#endif
