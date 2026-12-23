#ifndef GT6_IMG249_0194_H
#define GT6_IMG249_0194_H

#include "gt6_img249_body_0192.h"

#if GT6_IMG249_BODY_0192_SIMD
static SPU_THREAD_LOCAL int gt6_img249_unpack_0194_mode = -1;

static inline int gt6_img249_unpack_0194_on(const spu_context* ctx, u128 high, u128 low)
{
    /* The producer reads these guest controls from LS 0x165A0/0x165B0.
     * SPU GPR words already have host byte order. Compare all 128 bits. */
    const __m128i hi = _mm_setr_epi32(0x08090a0b, 0x18191a1b, 0x0c0d0e0f, 0x1c1d1e1f);
    const __m128i lo = _mm_setr_epi32(0x00010203, 0x10111213, 0x04050607, 0x14151617);
    const __m128i different = _mm_or_si128(_mm_xor_si128(hi, spu__x8_ld(high)),
                                          _mm_xor_si128(lo, spu__x8_ld(low)));
    if (!_mm_testz_si128(different, different)) return 0;
    if (gt6_img249_unpack_0194_mode < 0) {
        const char* e = getenv("GT6_IMG249_UNPACK_0194");
        gt6_img249_unpack_0194_mode = !(e && !strcmp(e, "0"));
    }
    return gt6_img249_unpack_0194_mode && gt6_img249_body_eligible(ctx);
}

static inline u128 gt6_img249_unpack_0194_high(u128 a, u128 b)
{
    return spu__x8_st(_mm_unpackhi_epi32(spu__x8_ld(a), spu__x8_ld(b)));
}

static inline u128 gt6_img249_unpack_0194_low(u128 a, u128 b)
{
    return spu__x8_st(_mm_unpacklo_epi32(spu__x8_ld(a), spu__x8_ld(b)));
}
#endif
#endif
