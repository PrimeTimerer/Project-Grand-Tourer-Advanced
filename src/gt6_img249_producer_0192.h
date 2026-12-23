#ifndef GT6_IMG249_PRODUCER_0192_H
#define GT6_IMG249_PRODUCER_0192_H

#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"

#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS)
static SPU_THREAD_LOCAL int gt6_img249_producer_0192_mode = -1;

static inline __m256 gt6_img249_producer_pair(__m128i lo, __m128i hi)
{
    return _mm256_castsi256_ps(_mm256_inserti128_si256(_mm256_castsi128_si256(lo), hi, 1));
}

static inline __m128i gt6_img249_producer_swap(__m128i x)
{
    return _mm_shuffle_epi8(x, _mm_setr_epi8(3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12));
}

/* 12F50 executes the Z stage of the current vertex and the Y stage of
 * the following vertex independently. Preserve the native SPU lane fixups. */
static inline __m128i gt6_img249_producer_fix(__m128i result, __m128i ok,
    __m128i coefficient, __m128i component, __m128i partial)
{
    const __m128i positive_zero = spu__xr_pos0(result);
    if (spu__x8_all4(ok)) return positive_zero;
    return spu__x8_ld(spu__x8_fma_fix(spu__x8_st(positive_zero), ok,
        spu__x8_st(coefficient), spu__x8_st(component), spu__x8_st(partial), 0, 0));
}

/* Caller emits the original SPU_RET after successful loop completion. */
static inline int gt6_img249_producer_12f50(spu_context* ctx)
{
    /* The paired FMA wins only on the four-iteration tail. Longer
     * sequences retain the original independent instruction schedule. */
    if (ctx->gpr[4]._u32[0] != 4u) return 0;
    if (gt6_img249_producer_0192_mode < 0) {
        const char* e = getenv("GT6_PRODUCER_0192");
        gt6_img249_producer_0192_mode = !(e && !strcmp(e, "0"));
    }

    u128* const g = ctx->gpr;
    const uint32_t count = g[4]._u32[0];
    if (!gt6_img249_producer_0192_mode || !ctx->ls ||
        g_spu_direct <= 0 || !ctx->steps || ctx->irq_frame || g_spu_fix_count ||
        (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
        g_spu_stack_reset_hint[(0x12F50u >> 2) & 1023u] ||
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
        g_spu_ls_rdiag || g_spu_ls_wdiag ||
#endif
        g_spu_ls_watch_n || !spu__x8_rz() ||
        (_mm_getcsr() & 0xFFC0u) != SPU_MXCSR_RZFZ)
        return 0;

    const uint32_t mask = SPU_LS_MASK & ~15u;
    const uint32_t output = g[2]._u32[0] & mask;
    const uint32_t lookahead = g[18]._u32[0] & mask;
    if (count > (SPU_LS_SIZE - output) / 16u ||
        count >= (SPU_LS_SIZE - lookahead) / 16u ||
        lookahead != output + 32u)
        return 0;

    /* The merged and standalone 12EE0 producer establish these controls.
     * Direct arrivals with different controls retain the generic SHUFB. */
    const __m128i controls = _mm_or_si128(
        _mm_or_si128(_mm_xor_si128(spu__x8_ld(g[14]), _mm_set1_epi32(0x00010203)),
                     _mm_xor_si128(spu__x8_ld(g[15]), _mm_set1_epi32(0x04050607))),
        _mm_xor_si128(spu__x8_ld(g[16]), _mm_set1_epi32(0x08090A0B)));
    if (!_mm_testz_si128(controls, controls)) return 0;
    for (uint32_t page = output >> SPU_CODE_PAGE_SHIFT;
         page <= (output + count * 16u - 1u) >> SPU_CODE_PAGE_SHIFT; ++page)
        if (ctx->resident_code_pages[page >> 6] & (UINT64_C(1) << (page & 63u))) return 0;

    uint8_t* const ls = ctx->ls;
    const u128 m_x = g[13], m_bias = g[12];
    const __m128i m_z = spu__x8_ld(g[17]);
    const __m128i m_y = spu__x8_ld(g[11]);
    const __m256 m_zy = gt6_img249_producer_pair(m_z, m_y);
    const __m256i abs_mask = _mm256_set1_epi32(0x7FFFFFFF);
    const __m256i limit = _mm256_set1_epi32(0x7F7FFFFF);
    const __m256i negative_zero = _mm256_set1_epi32((int)0x80000000u);

    __m128i xyz = spu__x8_ld(g[24]);
    __m128i xy = spu__x8_ld(g[20]);
    __m128i x = spu__x8_ld(g[22]);
    __m128i y = spu__x8_ld(g[23]);
    __m128i z = spu__x8_ld(g[19]);
    __m128i next = spu__x8_ld(g[9]);
    __m128i after_next = spu__x8_ld(g[10]);
    __m128i x_component = _mm_setzero_si128();
    for (uint32_t offset = 0; offset < count * 16u; offset += 16u) {
        const __m256i fused = _mm256_castps_si256(_mm256_fmadd_ps(m_zy,
            gt6_img249_producer_pair(z, y), gt6_img249_producer_pair(xy, x)));
        const __m256i ok = _mm256_cmpgt_epi32(limit, _mm256_and_si256(abs_mask, fused));
        if (__builtin_expect(_mm256_movemask_ps(_mm256_castsi256_ps(ok)) == 255, 1)) {
            const __m256i normalized = _mm256_andnot_si256(_mm256_cmpeq_epi32(fused, negative_zero), fused);
            xyz = _mm256_castsi256_si128(normalized);
            xy = _mm256_extracti128_si256(normalized, 1);
        } else {
            xyz = gt6_img249_producer_fix(_mm256_castsi256_si128(fused),
                _mm256_castsi256_si128(ok), m_z, z, xy);
            xy = gt6_img249_producer_fix(_mm256_extracti128_si256(fused, 1),
                _mm256_extracti128_si256(ok, 1), m_y, y, x);
        }
        x_component = _mm_shuffle_epi32(after_next, 0x00);
        y = _mm_shuffle_epi32(after_next, 0x55);
        z = _mm_shuffle_epi32(next, 0xaa);
        next = after_next;
        after_next = gt6_img249_producer_swap(_mm_loadu_si128((const __m128i*)(ls + lookahead + offset + 16u)));
        x = spu__x8_ld(spu__xr_fma(m_x, spu__x8_st(x_component), m_bias, 0, 0));
        _mm_storeu_si128((__m128i*)(ls + output + offset), gt6_img249_producer_swap(xyz));
    }

    g[2] = spu_ai(g[2], (int)(count * 16u));
    g[4] = spu_ai(g[4], -(int)count);
    g[9] = spu__x8_st(next);
    g[10] = spu__x8_st(after_next);
    g[18] = spu_ai(g[18], (int)(count * 16u));
    g[19] = spu__x8_st(z);
    g[20] = spu__x8_st(xy);
    g[21] = spu__x8_st(x_component);
    g[22] = spu__x8_st(x);
    g[23] = spu__x8_st(y);
    g[24] = spu__x8_st(xyz);
    return 1;
}
#else
static inline int gt6_img249_producer_12f50(spu_context* ctx) { (void)ctx; return 0; }
#endif
#endif
