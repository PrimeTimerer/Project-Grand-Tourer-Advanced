#ifndef GT6_XFORM_PAIR_0197_H
#define GT6_XFORM_PAIR_0197_H

/* Included after sm_clip188_pair. The caller holds the existing transform
 * contract, with contiguous output, disjoint input and deferred zero
 * normalization. The unfinished suffix uses the original pair grouping. */
static inline __m256i sm_pair_load197(const uint8_t* in, uint32_t address,
                                    uint32_t stride, __m256i swap)
{
    const uint32_t first = address & 0x3fff0u;
    if (stride == 16u)
        return _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(in + first)), swap);
    const uint32_t second = (address + stride) & 0x3fff0u;
    const __m128i lo = _mm_loadu_si128((const __m128i*)(in + first));
    const __m128i hi = _mm_loadu_si128((const __m128i*)(in + second));
    return _mm256_shuffle_epi8(_mm256_set_m128i(hi, lo), swap);
}

static inline __m256i sm_pair_absmax197(__m256 a, __m256 b, __m256i abs)
{
    return _mm256_max_epu32(_mm256_and_si256(_mm256_castps_si256(a), abs),
                            _mm256_and_si256(_mm256_castps_si256(b), abs));
}

static SPU_THREAD_LOCAL int sm_bounds0200_mode = -1;
static SPU_THREAD_LOCAL int sm_stream0201_mode = -1;
#ifdef GT6_TEST_BOUNDS200
static unsigned sm_skipped_groups200;
#endif
#ifdef GT6_TEST_STREAM201
static unsigned sm_stream_groups201, sm_stream_rejects201;
#endif

static inline int sm_bounds0200_enabled(void)
{
    if (__builtin_expect(sm_bounds0200_mode < 0, 0)) {
        const char* setting = getenv("GT6_SM_BOUNDS_0200");
        sm_bounds0200_mode = !(setting && !strcmp(setting, "0"));
    }
    return sm_bounds0200_mode;
}

static inline __m256 sm_stream_load201(const uint8_t* p, uint32_t stride, __m256i swap)
{
    const __m256i pair = stride == 16u ?
        _mm256_loadu_si256((const __m256i*)p) :
        _mm256_set_m128i(_mm_loadu_si128((const __m128i*)(p + stride)),
                         _mm_loadu_si128((const __m128i*)p));
    return _mm256_castsi256_ps(_mm256_shuffle_epi8(pair, swap));
}

static inline int sm_stream0201_enabled(void)
{
    if (__builtin_expect(sm_stream0201_mode < 0, 0)) {
        const char* setting = getenv("GT6_SM_STREAM_0201");
        sm_stream0201_mode = !(setting && !strcmp(setting, "0"));
    }
    return sm_stream0201_mode;
}

typedef struct {
    __m256 a0, b0, a1, b1, ac, bc, as, bs;
} sm_pair_result197;

static inline __attribute__((always_inline)) sm_pair_result197 sm_pair_fma197(__m256 a, __m256 b,
    __m256 m0, __m256 m1, __m256 m2, __m256 m3, __m256 scale)
{
    sm_pair_result197 r;
    r.a0 = _mm256_fmadd_ps(m0, _mm256_permute_ps(a, 0x00), m3);
    r.b0 = _mm256_fmadd_ps(m0, _mm256_permute_ps(b, 0x00), m3);
    r.a1 = _mm256_fmadd_ps(m1, _mm256_permute_ps(a, 0x55), r.a0);
    r.b1 = _mm256_fmadd_ps(m1, _mm256_permute_ps(b, 0x55), r.b0);
    r.ac = _mm256_fmadd_ps(m2, _mm256_permute_ps(a, 0xaa), r.a1);
    r.bc = _mm256_fmadd_ps(m2, _mm256_permute_ps(b, 0xaa), r.b1);
    r.as = _mm256_mul_ps(r.ac, scale);
    r.bs = _mm256_mul_ps(r.bc, scale);
    return r;
}

static inline void sm_pair_store197(uint8_t* dst, __m256 clip, __m256 scaled,
                                    __m256i sign)
{
    const __m256 w = _mm256_permute_ps(clip, _MM_SHUFFLE(3, 3, 3, 3));
    const __m256 nw = _mm256_xor_ps(w, _mm256_castsi256_ps(sign));
    sm_clip188_pair(dst, sm_clear_neg0_256(scaled, sign),
                    _mm256_cmp_ps(clip, w, _CMP_GT_OQ),
                    _mm256_cmp_ps(nw, clip, _CMP_GT_OQ));
}

static inline uint32_t sm_pairs197(const uint8_t* in, uint8_t* out,
    const uint8_t* shuf, uint32_t in_raw, uint32_t out_raw, uint32_t stride,
    uint32_t n, u128 m0_u, u128 m1_u, u128 m2_u, u128 m3_u, u128 sc_u, int options)
{
    (void)shuf; (void)options;
    /* Speculating one independent pair must never move an unmasked trap.
     * Masked exception flags are sticky, and the fallback repeats exactly
     * the original operations for both pairs of a rejected group. */
    if ((_mm_getcsr() & _MM_MASK_MASK) != _MM_MASK_MASK) return 0;
    const __m256 m0 = sm_bcast_u128_f(m0_u);
    const __m256 m1 = sm_bcast_u128_f(m1_u);
    const __m256 m2 = sm_bcast_u128_f(m2_u);
    const __m256 m3 = sm_bcast_u128_f(m3_u);
    const __m256 scale = sm_bcast_u128_f(sc_u);
    const __m256i abs = _mm256_set1_epi32(0x7fffffff);
    const __m256i abs_xyz = _mm256_setr_epi32(
        0x7fffffff, 0x7fffffff, 0x7fffffff, 0, 0x7fffffff, 0x7fffffff, 0x7fffffff, 0);
    const __m256i sign = _mm256_set1_epi32((int)0x80000000u);
    const __m256i limit = _mm256_set1_epi32(0x7f7ffffe);
    const __m256i bound = _mm256_set1_epi32(0x4e7fffff); /* largest float below 2^30 */
    const __m256i swap = _mm256_setr_epi8(
        3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12,
        3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    uint8_t* dst = out + (out_raw & 0x3fff0u);
    uint32_t i = 0;
    int bounded = sm_bounds0200_enabled();
    if (bounded) {
        const __m256i matrix = _mm256_max_epu32(sm_pair_absmax197(m0, m1, abs),
                                                sm_pair_absmax197(m2, m3, abs));
        const __m256i high = _mm256_cmpgt_epi32(
            _mm256_max_epu32(matrix, _mm256_and_si256(_mm256_castps_si256(scale), abs)), bound);
        bounded = _mm256_testz_si256(high, high);
    }
    /* For aligned quads prove two original four-vertex groups at once.
     * All FP operands then meet the original 0200 bound, so one integer
     * check covers both without interpreting input W as a float.
     * Leave the cursor at the start of a rejected group for the old loop. */
    const uint32_t in_start = in_raw & 0x3fff0u;
    const uint32_t out_start = out_raw & 0x3fff0u;
    const uint64_t span = (uint64_t)n * 16u;
    if (bounded && n >= 8u && stride && stride <= 64u && !((in_raw | out_raw | stride) & 15u) &&
        (uint64_t)(n - 1u) * stride + 16u <= SPU_LS_SIZE - in_start && span <= SPU_LS_SIZE - out_start &&
        sm_stream0201_enabled()) {
        for (; n - i >= 8u; i += 8u, dst += 128u) {
            const uint8_t* src = in + in_start + i * stride;
            __m256 a = sm_stream_load201(src, stride, swap);
            __m256 b = sm_stream_load201(src + 2u * stride, stride, swap);
            __m256 c = sm_stream_load201(src + 4u * stride, stride, swap);
            __m256 d = sm_stream_load201(src + 6u * stride, stride, swap);
            const __m256i xyz = _mm256_and_si256(
                _mm256_max_epu32(sm_pair_absmax197(a, b, abs), sm_pair_absmax197(c, d, abs)), abs_xyz);
            const __m256i high = _mm256_cmpgt_epi32(xyz, bound);
            if (__builtin_expect(!_mm256_testz_si256(high, high), 0)) {
#ifdef GT6_TEST_STREAM201
                ++sm_stream_rejects201;
#endif
                break;
            }
            /* Preserve the guard-before-FP dependency under relaxed FP. */
            __asm__ volatile("" : "+x"(a), "+x"(b), "+x"(c), "+x"(d));
            const sm_pair_result197 ab = sm_pair_fma197(a, b, m0, m1, m2, m3, scale);
            sm_pair_store197(dst, ab.ac, ab.as, sign);
            sm_pair_store197(dst + 32u, ab.bc, ab.bs, sign);
            const sm_pair_result197 cd = sm_pair_fma197(c, d, m0, m1, m2, m3, scale);
            sm_pair_store197(dst + 64u, cd.ac, cd.as, sign);
            sm_pair_store197(dst + 96u, cd.bc, cd.bs, sign);
#ifdef GT6_TEST_BOUNDS200
            sm_skipped_groups200 += 2u;
#endif
#ifdef GT6_TEST_STREAM201
            ++sm_stream_groups201;
#endif
        }
        in_raw += i * stride;
    }
    for (; n - i >= 4u; i += 4u, in_raw += 4u * stride, dst += 64u) {
        const __m256i ia = sm_pair_load197(in, in_raw, stride, swap);
        const __m256i ib = sm_pair_load197(in, in_raw + 2u * stride, stride, swap);
        const __m256 a = _mm256_castsi256_ps(ia);
        const __m256 b = _mm256_castsi256_ps(ib);
        const __m256i xyz = _mm256_and_si256(sm_pair_absmax197(a, b, abs), abs_xyz);
        if (bounded) {
            /* Every used operand is finite and <2^30. Each product is <2^60;
             * three rounded sums stay <2^63, and scaling stays <2^94. */
            const __m256i high = _mm256_cmpgt_epi32(xyz, bound);
            bounded = _mm256_testz_si256(high, high);
        }
        const sm_pair_result197 r = sm_pair_fma197(a, b, m0, m1, m2, m3, scale);

#ifdef GT6_TEST_BOUNDS200
        sm_skipped_groups200 += (unsigned)bounded;
#endif
        if (!bounded) {
            const __m256i stage0 = sm_pair_absmax197(r.a0, r.b0, abs);
            const __m256i stage1 = sm_pair_absmax197(r.a1, r.b1, abs);
            const __m256i clip = sm_pair_absmax197(r.ac, r.bc, abs);
            const __m256i scaled = sm_pair_absmax197(r.as, r.bs, abs);
            const __m256i magnitude = _mm256_max_epu32(xyz,
                _mm256_max_epu32(_mm256_max_epu32(stage0, stage1), _mm256_max_epu32(clip, scaled)));
            const __m256i exceptional = _mm256_cmpgt_epi32(magnitude, limit);
            if (__builtin_expect(!_mm256_testz_si256(exceptional, exceptional), 0)) break;
        }

        sm_pair_store197(dst, r.ac, r.as, sign);
        sm_pair_store197(dst + 32u, r.bc, r.bs, sign);
    }
    return i;
}
#endif
