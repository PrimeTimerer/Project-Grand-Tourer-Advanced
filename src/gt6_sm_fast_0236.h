#ifndef GT6_SM_FAST_0236_H
#define GT6_SM_FAST_0236_H

#if defined(__AVX2__) && defined(__FMA__)
#include "spu_context.h"
#include <immintrin.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static SPU_THREAD_LOCAL int sm_fast236_mode = -1;

static inline int sm_fast236_on(void)
{
    if (__builtin_expect(sm_fast236_mode < 0, 0)) {
        const char* e = getenv("GT6_SM_FAST_0236");
        sm_fast236_mode = !(e && !strcmp(e, "0"));
    }
    return sm_fast236_mode;
}

_Static_assert(SPU_CODE_PAGE_SHIFT == 10u && SPU_CODE_PAGE_WORDS == 4u,
    "sm_code_pages_clean_0236 expects 1KB pages across 256KB LS (4 x 64-bit words)");

static inline int sm_code_pages_clean_0236(const spu_context* ctx, uint32_t lo, uint32_t hi_incl)
{
    const uint32_t p0 = lo >> SPU_CODE_PAGE_SHIFT;
    const uint32_t p1 = hi_incl >> SPU_CODE_PAGE_SHIFT;
    if (p0 > p1) return 1;
    const uint32_t w0 = p0 >> 6u;
    const uint32_t w1 = p1 >> 6u;
    if (w0 >= SPU_CODE_PAGE_WORDS) return 1;
    const uint32_t w1_clamped = (w1 < SPU_CODE_PAGE_WORDS) ? w1 : (SPU_CODE_PAGE_WORDS - 1u);
    const uint64_t m0 = UINT64_MAX << (p0 & 63u);
    const uint64_t m1 = (w1 < SPU_CODE_PAGE_WORDS) ? (UINT64_MAX >> (63u - (p1 & 63u))) : UINT64_MAX;
    if (w0 == w1_clamped)
        return (ctx->resident_code_pages[w0] & (m0 & m1)) == 0u;
    uint64_t dirty = ctx->resident_code_pages[w0] & m0;
    for (uint32_t w = w0 + 1u; w < w1_clamped; ++w)
        dirty |= ctx->resident_code_pages[w];
    dirty |= ctx->resident_code_pages[w1_clamped] & m1;
    return dirty == 0u;
}

static inline int sm_eq48_avx2_0236(const uint8_t* a, const uint8_t* b)
{
    const __m256i d0 = _mm256_xor_si256(
        _mm256_loadu_si256((const __m256i*)a),
        _mm256_loadu_si256((const __m256i*)b));
    const __m128i d1 = _mm_xor_si128(
        _mm_loadu_si128((const __m128i*)(a + 32)),
        _mm_loadu_si128((const __m128i*)(b + 32)));
    const __m256i d = _mm256_or_si256(d0, _mm256_zextsi128_si256(d1));
    return _mm256_testz_si256(d, d);
}

static inline int sm_eq96_avx2_0236(const uint8_t* a, const uint8_t* b)
{
    const __m256i d0 = _mm256_xor_si256(
        _mm256_loadu_si256((const __m256i*)a),
        _mm256_loadu_si256((const __m256i*)b));
    const __m256i d1 = _mm256_xor_si256(
        _mm256_loadu_si256((const __m256i*)(a + 32)),
        _mm256_loadu_si256((const __m256i*)(b + 32)));
    const __m256i d2 = _mm256_xor_si256(
        _mm256_loadu_si256((const __m256i*)(a + 64)),
        _mm256_loadu_si256((const __m256i*)(b + 64)));
    const __m256i d = _mm256_or_si256(_mm256_or_si256(d0, d1), d2);
    return _mm256_testz_si256(d, d);
}

static inline int sm_eq144_avx2_0236(const uint8_t* a, const uint8_t* b)
{
    const __m256i d0 = _mm256_xor_si256(
        _mm256_loadu_si256((const __m256i*)a),
        _mm256_loadu_si256((const __m256i*)b));
    const __m256i d1 = _mm256_xor_si256(
        _mm256_loadu_si256((const __m256i*)(a + 32)),
        _mm256_loadu_si256((const __m256i*)(b + 32)));
    const __m256i d2 = _mm256_xor_si256(
        _mm256_loadu_si256((const __m256i*)(a + 64)),
        _mm256_loadu_si256((const __m256i*)(b + 64)));
    const __m256i d3 = _mm256_xor_si256(
        _mm256_loadu_si256((const __m256i*)(a + 96)),
        _mm256_loadu_si256((const __m256i*)(b + 96)));
    const __m128i d4 = _mm_xor_si128(
        _mm_loadu_si128((const __m128i*)(a + 128)),
        _mm_loadu_si128((const __m128i*)(b + 128)));
    const __m256i d01 = _mm256_or_si256(d0, d1);
    const __m256i d23 = _mm256_or_si256(d2, d3);
    const __m256i d = _mm256_or_si256(_mm256_or_si256(d01, d23), _mm256_zextsi128_si256(d4));
    return _mm256_testz_si256(d, d);
}

typedef struct sm_pair236 { __m256i bytes, left, right; } sm_pair236;

/* Register-clean 2-vertex AVX2 bitstream window unpacker (no constant-lane blend,
 * zero hardware DIV, zero per-iteration bounds check, period=1 pinned in YMM regs).
 * Fits cleanly inside AVX2's 16 YMM registers with zero stack spills. */
static inline uint32_t sm_window236_plain(
    const uint8_t* in, uint8_t* out, uint32_t n, uint32_t bp, uint32_t stride,
    uint32_t op, uint32_t step, const uint32_t off[4], __m128i rotate,
    __m256i mask, __m256 scale, __m256 bias, __m256i floating)
{
    uint32_t hi = off[1] > off[2] ? off[1] : off[2];
    if (off[3] > hi) hi = off[3];
    if (n < 2u || hi > 96u || off[0] || !stride) return 0u;

    const uint32_t end = ((bp + (n - 1u) * stride + hi) >> 3) + 4u;
    uint32_t n_safe = n & ~1u;
    while (n_safe >= 2u && (((bp + (n_safe - 1u) * stride) >> 3) + 16u > end))
        n_safe -= 2u;
    if (!n_safe) return 0u;

    const __m256i two = _mm256_andnot_si256(mask, _mm256_set1_epi32(0x40000000));
    const __m256i neg = _mm256_set1_epi32((int)0x80000000u);
    const __m256i limit = _mm256_set1_epi32(0x7F7FFFFE);
    const __m256i rev = _mm256_broadcastsi128_si256(
        _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12));
    const __m256i rel = _mm256_broadcastsi128_si256(_mm_loadu_si128((const __m128i*)off));
    const __m256i base = _mm256_setr_epi32(0, 0, 0, 0, (int)stride, (int)stride, (int)stride, (int)stride);
    const __m256i rep = _mm256_broadcastsi128_si256(_mm_setr_epi32(0, 0x04040404, 0x08080808, 0x0C0C0C0C));
    const __m256i seven = _mm256_set1_epi32(7);
    const __m256i rot256 = _mm256_broadcastsi128_si256(rotate);
    const uint32_t bp2 = 2u * stride;
    const uint32_t op2 = 2u * step;
    uint32_t i = 0u;

    if (__builtin_expect((stride & 3u) == 0u, 1)) {
        const __m256i bit = _mm256_and_si256(seven, _mm256_add_epi32(base, _mm256_set1_epi32((int)bp)));
        const __m256i pos = _mm256_add_epi32(bit, rel);
        const __m256i idx = _mm256_shuffle_epi8(_mm256_srli_epi32(pos, 3), rep);
        const __m256i p_bytes = _mm256_add_epi8(idx, _mm256_set1_epi32(0x00010203));
        const __m256i p_left = _mm256_and_si256(_mm256_set1_epi32(31), _mm256_add_epi32(
            _mm256_and_si256(pos, seven), rot256));
        const __m256i p_right = _mm256_sub_epi32(_mm256_set1_epi32(32), p_left);

        for (; i < n_safe; i += 2u, bp += bp2, op += op2) {
            const __m256i src = _mm256_set_m128i(
                _mm_loadu_si128((const __m128i*)(in + ((bp + stride) >> 3))),
                _mm_loadu_si128((const __m128i*)(in + (bp >> 3))));
            const __m256i raw = _mm256_shuffle_epi8(src, p_bytes);
            const __m256i rw = _mm256_or_si256(
                _mm256_sllv_epi32(raw, p_left),
                _mm256_srlv_epi32(raw, p_right));
            const __m256i fb = _mm256_or_si256(_mm256_and_si256(rw, mask), two);
            const __m256i fr = _mm256_castps_si256(_mm256_fmadd_ps(_mm256_castsi256_ps(fb), scale, bias));
            if (__builtin_expect(_mm256_movemask_ps(_mm256_castsi256_ps(
                    _mm256_cmpgt_epi32(_mm256_andnot_si256(neg, fr), limit))) != 0, 0))
                break;
            const __m256i f = _mm256_andnot_si256(_mm256_cmpeq_epi32(fr, neg), fr);
            const __m256i be = _mm256_shuffle_epi8(_mm256_blendv_epi8(rw, f, floating), rev);
            _mm_storeu_si128((__m128i*)(out + op), _mm256_castsi256_si128(be));
            _mm_storeu_si128((__m128i*)(out + op + step), _mm256_extracti128_si256(be, 1));
        }
        return i;
    }

    const unsigned period = (stride & 1u) ? 4u : 2u;
    const unsigned pm = period - 1u;
    sm_pair236 plan[4];
    for (unsigned k = 0; k < period; ++k) {
        const __m256i bit = _mm256_and_si256(seven, _mm256_add_epi32(base,
            _mm256_set1_epi32((int)(bp + k * bp2))));
        const __m256i pos = _mm256_add_epi32(bit, rel);
        const __m256i idx = _mm256_shuffle_epi8(_mm256_srli_epi32(pos, 3), rep);
        plan[k].bytes = _mm256_add_epi8(idx, _mm256_set1_epi32(0x00010203));
        plan[k].left = _mm256_and_si256(_mm256_set1_epi32(31), _mm256_add_epi32(
            _mm256_and_si256(pos, seven), rot256));
        plan[k].right = _mm256_sub_epi32(_mm256_set1_epi32(32), plan[k].left);
    }
    for (; i < n_safe; i += 2u, bp += bp2, op += op2) {
        const sm_pair236* const p = plan + ((i >> 1) & pm);
        const __m256i src = _mm256_set_m128i(
            _mm_loadu_si128((const __m128i*)(in + ((bp + stride) >> 3))),
            _mm_loadu_si128((const __m128i*)(in + (bp >> 3))));
        const __m256i raw = _mm256_shuffle_epi8(src, p->bytes);
        const __m256i rw = _mm256_or_si256(
            _mm256_sllv_epi32(raw, p->left),
            _mm256_srlv_epi32(raw, p->right));
        const __m256i fb = _mm256_or_si256(_mm256_and_si256(rw, mask), two);
        const __m256i fr = _mm256_castps_si256(_mm256_fmadd_ps(_mm256_castsi256_ps(fb), scale, bias));
        if (__builtin_expect(_mm256_movemask_ps(_mm256_castsi256_ps(
                _mm256_cmpgt_epi32(_mm256_andnot_si256(neg, fr), limit))) != 0, 0))
            break;
        const __m256i f = _mm256_andnot_si256(_mm256_cmpeq_epi32(fr, neg), fr);
        const __m256i be = _mm256_shuffle_epi8(_mm256_blendv_epi8(rw, f, floating), rev);
        _mm_storeu_si128((__m128i*)(out + op), _mm256_castsi256_si128(be));
        _mm_storeu_si128((__m128i*)(out + op + step), _mm256_extracti128_si256(be, 1));
    }
    return i;
}

#endif /* __AVX2__ && __FMA__ */

#endif /* GT6_SM_FAST_0236_H */
