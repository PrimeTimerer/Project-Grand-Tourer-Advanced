/* gt6_native_aud19ce4.c - [GT6 0200] the distortion stage's level loop (SGX audio module socepdidist, load 0x18C00, loop LS
 * 0x19CE4, the tail of func 0x19C38) as native code. The sound of the whole game is mixed by ONE SPU host thread that runs
 * out of time on 6-core CPUs without AVX-512 (sound stutter); this loop took 11.0 % of all SPU float fix-up calls of a race
 * ([GT6 0180]): the constants it multiplies with keep the SPU's extended range in lanes 2 and 3 (reciprocals of zero), so
 * every float op of every iteration paid an exact fix-up, although those lanes never reach the output.
 *
 * What the lifted loop does per iteration (32 bytes = 8 floats a0..a7 at LS[r12], in place; constants set by 0x19C38):
 *     S  = (fma(a4,a4,a0*a0) + fma(a5,a5,a1*a1)) + a2*a2                  (lane 0 of the lifted vector sums)
 *     T  = sqrt-style refinement of S: Q = fi(S, frsqest(S)); t60 = Q*S; t59 = r17 - Q*t60; T = fma(t59, t60*r23, t60)
 *     R  = fi(T, frest(T))                                                  (1/T)
 *     for j in 0,1:  u = r18_j*T;  v = min-select(u, r13_j) (fcgt);  w = v - r16_j;  x = max-select(w, r15_j);
 *                    y = r20_j*x;  p = fma(r21_j, y*y, v);  s = (r19_j*p)*R;  G_j = fma(r17_j - T*R, s, s)
 *     out_k = a_k * (a_k > r15_(k mod 4) ? G_0 : G_1)                       (all 8 words, written back in place)
 * Only lanes 0 and 1 of the constants, lane 0 of the sums and the eight data words reach the output; lanes 2/3 are dead
 * (that is where the extended-range garbage and the fix-ups come from). Iterations do not depend on each other, so the
 * native code does eight at once (one iteration per AVX2 lane, 8x8 transposes in and out).
 *
 * aud_try_19ce4(ctx) is called at the top of EVERY lifted iteration (the hook sits right behind the label loc_00019CE4):
 *   1  the whole rest of the loop was done (LS written, r12 / r29 as the lifted loop leaves them): the caller does SPU_RET;
 *   0  nothing, or only a prefix of iterations (r12 advanced past it), was done: the lifted code runs the next iteration
 *      itself and calls again - so one unsafe iteration costs one lifted iteration, not the whole call.
 * Every other register the loop writes (r29-r70 except r29) is dead after the loop: the only caller is 0x19C38's call site
 * at 0x1A598, whose live-in set is r0 r1 r81-r85 r87 r88 r126 (scratch/aud19/live.txt) and none of them is written here.
 *
 * Exactness: the host op under MXCSR round-toward-zero / FTZ / DAZ (the SPU float mode, spu__x8_rz) equals the SPU op for
 * every result below FLT_MAX in magnitude with no extended-range operand (the lifted helpers' own fast path). A chunk of
 * eight iterations tracks the largest |bits| of every input, intermediate and result per lane; a lane at >= 0x7F7FFFFF (an
 * input or a value in the extended range / overflow), or a zero S or T (frsqest / frest of zero is the extended range),
 * is unsafe. A zero SIGN only matters in the output (zero results are +0 on the SPU), cleared there with + 0.0. The
 * estimate / interpolate ops are the integer helpers' own formulas, eight lanes wide (exact for every input). A block of
 * eight words all of biased exponent 0 (silence) outputs eight +0 whatever the gain is (0 x anything is 0), done natively.
 * Guards, all falling back to the lifted loop with LS and registers untouched: not the SPU float mode, LS watches armed,
 * the range empty / not inside the LS, resident-code pages in the range, r14 not the splat shuffle 0x00010203, or an
 * extended-range constant in the lanes used.
 *
 * On by default; GT6_NATIVE_AUD19CE4=0 off. "[aud19ce4]" lines: at the start, then after 4,096 and every 2^20 attempts. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 calls finished natively, 1 mode / gates, 2 range, 3 code page, 4 constants, 5 declined at an unsafe first iteration,
 * 6 prefix done then unsafe, 7 iterations done natively, 8 of them silent blocks, 9 attempts */
unsigned long long g_aud19ce4_stat[10];
unsigned long long g_aud19ce4_why[3];   /* unsafe iterations by reason: a value out of the plain range / S zero / T zero */
#define AUD_STAT(i) (g_aud19ce4_stat[i]++)

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && !defined(SPU_SCALAR_HELPERS)

static inline float aud19_f(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }

/* ---- the estimate / interpolate helpers, eight lanes (the formulas of spu__xe_*) ---- */
static inline __m256i aud19_lut(const uint32_t* tbl, int n, __m256i idx)
{
    const __m256i row = _mm256_srli_epi32(idx, 3);
    __m256i r = _mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)tbl), idx);
    for (int k = 1; k < n; k++) {
        const __m256i v = _mm256_permutevar8x32_epi32(_mm256_loadu_si256((const __m256i*)(tbl + 8 * k)), idx);
        r = _mm256_blendv_epi8(r, v, _mm256_cmpeq_epi32(row, _mm256_set1_epi32(k)));
    }
    return r;
}
static inline __m256i aud19_frsqest(__m256i x)
{
    const __m256i exp = _mm256_and_si256(_mm256_srli_epi32(x, 23), _mm256_set1_epi32(0xFF));
    const __m256i idx = _mm256_and_si256(_mm256_srli_epi32(x, 18), _mm256_set1_epi32(0x3F));
    const __m256i frac = _mm256_and_si256(aud19_lut(spu_frsqest_fraction_lut, 8, idx), _mm256_set1_epi32(0x7FFFFF));
    __m256i rexp = _mm256_sub_epi32(_mm256_set1_epi32(190), _mm256_srli_epi32(_mm256_add_epi32(exp, _mm256_set1_epi32(1)), 1));
    rexp = _mm256_blendv_epi8(rexp, _mm256_set1_epi32(255), _mm256_cmpeq_epi32(exp, _mm256_setzero_si256()));
    return _mm256_or_si256(_mm256_slli_epi32(rexp, 23), frac);
}
static inline __m256i aud19_frest(__m256i x)
{
    const __m256i exp = _mm256_and_si256(_mm256_srli_epi32(x, 23), _mm256_set1_epi32(0xFF));
    const __m256i idx = _mm256_and_si256(_mm256_srli_epi32(x, 18), _mm256_set1_epi32(0x1F));
    const __m256i frac = _mm256_and_si256(aud19_lut(spu_frest_fraction_lut, 4, idx), _mm256_set1_epi32(0x7FFFFF));
    __m256i rexp = _mm256_sub_epi32(_mm256_set1_epi32(253), exp);
    rexp = _mm256_andnot_si256(_mm256_cmpgt_epi32(exp, _mm256_set1_epi32(252)), rexp);
    rexp = _mm256_blendv_epi8(rexp, _mm256_set1_epi32(255), _mm256_cmpeq_epi32(exp, _mm256_setzero_si256()));
    return _mm256_or_si256(_mm256_or_si256(_mm256_and_si256(x, _mm256_set1_epi32((int)0x80000000u)),
                                           _mm256_slli_epi32(rexp, 23)), frac);
}
static inline __m256i aud19_fi(__m256i a, __m256i est)
{
    const __m256i y = _mm256_and_si256(a, _mm256_set1_epi32(0x7FFFF));
    const __m256i exp = _mm256_and_si256(_mm256_srli_epi32(est, 23), _mm256_set1_epi32(0xFF));
    const __m256i b19 = _mm256_slli_epi32(_mm256_and_si256(_mm256_srli_epi32(est, 10), _mm256_set1_epi32(0x1FFF)), 19);
    const __m256i sy = _mm256_mullo_epi32(_mm256_and_si256(est, _mm256_set1_epi32(0x3FF)), y);
    const __m256i big = _mm256_cmpeq_epi32(_mm256_max_epu32(b19, sy), b19);
    const __m256i d = _mm256_sub_epi32(b19, sy);
    const __m256i frac = _mm256_and_si256(_mm256_blendv_epi8(_mm256_srli_epi32(d, 8), _mm256_srli_epi32(d, 9), big),
                                          _mm256_set1_epi32(0x7FFFFF));
    const __m256i e2 = _mm256_sub_epi32(exp, _mm256_andnot_si256(big, _mm256_set1_epi32(1)));
    const __m256i r = _mm256_or_si256(_mm256_or_si256(_mm256_and_si256(est, _mm256_set1_epi32((int)0x80000000u)),
                                                      _mm256_slli_epi32(e2, 23)), frac);
    const __m256i zero = _mm256_or_si256(_mm256_cmpeq_epi32(exp, _mm256_setzero_si256()),
                                         _mm256_cmpeq_epi32(e2, _mm256_setzero_si256()));
    return _mm256_andnot_si256(zero, r);
}
/* the SPU's float compare key: biased exponent 0 is zero (any sign), else sign-magnitude as an integer */
static inline __m256i aud19_key(__m256i x)
{
    const __m256i neg = _mm256_srai_epi32(x, 31);
    const __m256i m = _mm256_and_si256(x, _mm256_set1_epi32(0x7FFFFFFF));
    const __m256i den = _mm256_cmpeq_epi32(_mm256_and_si256(x, _mm256_set1_epi32(0x7F800000)), _mm256_setzero_si256());
    return _mm256_sub_epi32(_mm256_xor_si256(_mm256_andnot_si256(den, m), neg), neg);
}
static inline uint32_t aud19_key1(uint32_t x)
{
    if (!(x & 0x7F800000u)) return 0;
    const int32_t m = (int32_t)(x & 0x7FFFFFFFu);
    return (uint32_t)((x & 0x80000000u) ? -m : m);
}

/* 8x8 transpose of 32-bit words (its own inverse) */
static inline void aud19_transpose(__m256i r[8])
{
    const __m256i t0 = _mm256_unpacklo_epi32(r[0], r[1]), t1 = _mm256_unpackhi_epi32(r[0], r[1]);
    const __m256i t2 = _mm256_unpacklo_epi32(r[2], r[3]), t3 = _mm256_unpackhi_epi32(r[2], r[3]);
    const __m256i t4 = _mm256_unpacklo_epi32(r[4], r[5]), t5 = _mm256_unpackhi_epi32(r[4], r[5]);
    const __m256i t6 = _mm256_unpacklo_epi32(r[6], r[7]), t7 = _mm256_unpackhi_epi32(r[6], r[7]);
    const __m256i u0 = _mm256_unpacklo_epi64(t0, t2), u1 = _mm256_unpackhi_epi64(t0, t2);
    const __m256i u2 = _mm256_unpacklo_epi64(t1, t3), u3 = _mm256_unpackhi_epi64(t1, t3);
    const __m256i u4 = _mm256_unpacklo_epi64(t4, t6), u5 = _mm256_unpackhi_epi64(t4, t6);
    const __m256i u6 = _mm256_unpacklo_epi64(t5, t7), u7 = _mm256_unpackhi_epi64(t5, t7);
    r[0] = _mm256_permute2x128_si256(u0, u4, 0x20); r[4] = _mm256_permute2x128_si256(u0, u4, 0x31);
    r[1] = _mm256_permute2x128_si256(u1, u5, 0x20); r[5] = _mm256_permute2x128_si256(u1, u5, 0x31);
    r[2] = _mm256_permute2x128_si256(u2, u6, 0x20); r[6] = _mm256_permute2x128_si256(u2, u6, 0x31);
    r[3] = _mm256_permute2x128_si256(u3, u7, 0x20); r[7] = _mm256_permute2x128_si256(u3, u7, 0x31);
}

typedef struct {
    __m256 c13[2], c16[2], c17[2], c18[2], c19[2], c20[2], c21[2], c15[2], c23;
    __m256i k13[2], k15[4];
} Aud19K;

/* eight iterations, one per lane. in[k] = word k of every iteration (LS words, native order). out[k] likewise. Returns the
 * lanes that are unsafe (bit i = iteration i), and in *silent the lanes done as silent blocks. */
static inline uint32_t aud19_block8(const Aud19K* K, const __m256i in[8], __m256i out[8], uint32_t* silent, uint32_t why[3])
{
    const __m256i absm = _mm256_set1_epi32(0x7FFFFFFF), expm = _mm256_set1_epi32(0x7F800000);
    const __m256 zero = _mm256_setzero_ps();
    __m256 a[8];
    __m256i mx = _mm256_setzero_si256(), zb = _mm256_set1_epi32(-1);
    for (int k = 0; k < 8; k++) {
        a[k] = _mm256_castsi256_ps(in[k]);
        mx = _mm256_max_epu32(mx, _mm256_and_si256(in[k], absm));
        zb = _mm256_and_si256(zb, _mm256_cmpeq_epi32(_mm256_and_si256(in[k], expm), _mm256_setzero_si256()));
    }
#define CK(x) (mx = _mm256_max_epu32(mx, _mm256_and_si256(_mm256_castps_si256(x), absm)))
    const __m256 sq0 = _mm256_mul_ps(a[0], a[0]), sq1 = _mm256_mul_ps(a[1], a[1]), sq2 = _mm256_mul_ps(a[2], a[2]);
    const __m256 m0 = _mm256_fmadd_ps(a[4], a[4], sq0), m1 = _mm256_fmadd_ps(a[5], a[5], sq1);
    const __m256 s01 = _mm256_add_ps(m0, m1);
    const __m256 S = _mm256_add_ps(s01, sq2);
    CK(sq0); CK(sq1); CK(sq2); CK(m0); CK(m1); CK(s01); CK(S);
    const __m256i Sb = _mm256_castps_si256(S);
    const __m256i Q = aud19_fi(Sb, aud19_frsqest(Sb));
    const __m256 Qf = _mm256_castsi256_ps(Q);
    const __m256 t60 = _mm256_mul_ps(Qf, S);
    const __m256 t59 = _mm256_fnmadd_ps(Qf, t60, K->c17[0]);
    const __m256 t61 = _mm256_mul_ps(t60, K->c23);
    const __m256 T = _mm256_fmadd_ps(t59, t61, t60);
    CK(t60); CK(t59); CK(t61); CK(T);
    const __m256i Tb = _mm256_castps_si256(T);
    const __m256 R = _mm256_castsi256_ps(aud19_fi(Tb, aud19_frest(Tb)));
    __m256 G[2];
    for (int j = 0; j < 2; j++) {
        const __m256 u = _mm256_mul_ps(K->c18[j], T);
        const __m256i gt = _mm256_cmpgt_epi32(aud19_key(_mm256_castps_si256(u)), K->k13[j]);
        const __m256 v = _mm256_blendv_ps(u, K->c13[j], _mm256_castsi256_ps(gt));
        const __m256 w = _mm256_sub_ps(v, K->c16[j]);
        const __m256i lt = _mm256_cmpgt_epi32(K->k15[j], aud19_key(_mm256_castps_si256(w)));
        const __m256 x = _mm256_blendv_ps(w, K->c15[j], _mm256_castsi256_ps(lt));
        const __m256 y = _mm256_mul_ps(K->c20[j], x);
        const __m256 z = _mm256_mul_ps(y, y);
        const __m256 p = _mm256_fmadd_ps(K->c21[j], z, v);
        const __m256 q = _mm256_mul_ps(K->c19[j], p);
        const __m256 s = _mm256_mul_ps(q, R);
        const __m256 d = _mm256_fnmadd_ps(T, R, K->c17[j]);
        G[j] = _mm256_fmadd_ps(d, s, s);
        CK(u); CK(w); CK(v); CK(y); CK(z); CK(p); CK(q); CK(s); CK(d); CK(G[j]);
    }
    for (int k = 0; k < 8; k++) {
        const __m256i ma = _mm256_cmpgt_epi32(aud19_key(in[k]), K->k15[k & 3]);
        const __m256 sel = _mm256_blendv_ps(G[1], G[0], _mm256_castsi256_ps(ma));
        __m256 o = _mm256_mul_ps(a[k], sel);
        CK(o);
        o = _mm256_add_ps(o, zero);                                          /* a zero result is +0 on the SPU */
        out[k] = _mm256_andnot_si256(zb, _mm256_castps_si256(o));            /* silence: eight +0 */
    }
#undef CK
    const __m256i big = _mm256_cmpgt_epi32(mx, _mm256_set1_epi32(0x7F7FFFFE));
    const __m256i sz = _mm256_cmpeq_epi32(_mm256_and_si256(Sb, expm), _mm256_setzero_si256());
    const __m256i tz = _mm256_cmpeq_epi32(_mm256_and_si256(Tb, expm), _mm256_setzero_si256());
    const __m256i bad = _mm256_andnot_si256(zb, _mm256_or_si256(big, _mm256_or_si256(sz, tz)));
    *silent = (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(zb));
    why[0] = (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_andnot_si256(zb, big)));
    why[1] = (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_andnot_si256(zb, sz)));
    why[2] = (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_andnot_si256(zb, tz)));
    return (uint32_t)_mm256_movemask_ps(_mm256_castsi256_ps(bad));
}

static inline int aud19_pages_watched(const spu_context* ctx, uint32_t lsa, uint32_t size)
{
    const uint32_t first = lsa >> SPU_CODE_PAGE_SHIFT, last = (lsa + size - 1) >> SPU_CODE_PAGE_SHIFT;
    uint64_t w = 0;
    for (uint32_t p = first; p <= last; p++) w |= ctx->resident_code_pages[p >> 6] & (UINT64_C(1) << (p & 63));
    return w != 0;
}

int aud_try_19ce4(spu_context* ctx)
{
    AUD_STAT(9);
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { AUD_STAT(1); return 0; }
    const uint32_t X = ctx->gpr[12]._u32[0], E = ctx->gpr[22]._u32[0];
    if (__builtin_expect(E <= X, 0)) { AUD_STAT(2); return 0; }                 /* one iteration only: the lifted code */
    const uint64_t T64 = ((uint64_t)(E - X) + 31u) >> 5;                         /* iterations left, do-while: >= 1 */
    if (__builtin_expect((uint64_t)X + 32u * T64 > (uint64_t)SPU_LS_SIZE, 0)) { AUD_STAT(2); return 0; }
    const uint32_t T = (uint32_t)T64, A = X & ~0xFu;
    if (__builtin_expect(aud19_pages_watched(ctx, A, 32u * T), 0)) { AUD_STAT(3); return 0; }

    /* constants: lanes 0 and 1 reach the output (and must be plain), lane 0 of r23; r14 the splat shuffle */
    static const int cr[8] = { 13, 15, 16, 17, 18, 19, 20, 21 };
    for (int i = 0; i < 8; i++)
        for (int l = 0; l < 2; l++)
            if (__builtin_expect((ctx->gpr[cr[i]]._u32[l] & 0x7F800000u) == 0x7F800000u, 0)) { AUD_STAT(4); return 0; }
    if (__builtin_expect((ctx->gpr[23]._u32[0] & 0x7F800000u) == 0x7F800000u, 0)) { AUD_STAT(4); return 0; }
    for (int l = 0; l < 4; l++)
        if (__builtin_expect(ctx->gpr[14]._u32[l] != 0x00010203u, 0)) { AUD_STAT(4); return 0; }

    Aud19K K;
    for (int j = 0; j < 2; j++) {
        K.c13[j] = _mm256_set1_ps(aud19_f(ctx->gpr[13]._u32[j]));
        K.c15[j] = _mm256_set1_ps(aud19_f(ctx->gpr[15]._u32[j]));
        K.c16[j] = _mm256_set1_ps(aud19_f(ctx->gpr[16]._u32[j]));
        K.c17[j] = _mm256_set1_ps(aud19_f(ctx->gpr[17]._u32[j]));
        K.c18[j] = _mm256_set1_ps(aud19_f(ctx->gpr[18]._u32[j]));
        K.c19[j] = _mm256_set1_ps(aud19_f(ctx->gpr[19]._u32[j]));
        K.c20[j] = _mm256_set1_ps(aud19_f(ctx->gpr[20]._u32[j]));
        K.c21[j] = _mm256_set1_ps(aud19_f(ctx->gpr[21]._u32[j]));
        K.k13[j] = _mm256_set1_epi32((int)aud19_key1(ctx->gpr[13]._u32[j]));
    }
    K.c23 = _mm256_set1_ps(aud19_f(ctx->gpr[23]._u32[0]));
    for (int l = 0; l < 4; l++) K.k15[l] = _mm256_set1_epi32((int)aud19_key1(ctx->gpr[15]._u32[l]));

    const __m256i bs = _mm256_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12, 3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    uint8_t* ls = ctx->ls;
    uint32_t done = 0, silent_total = 0, unsafe_hit = 0;
    _Alignas(32) uint8_t tail[256];
    while (done < T) {
        const uint32_t cnt = T - done < 8u ? T - done : 8u;
        const uint8_t* src = ls + A + 32u * done;
        if (cnt < 8u) { memset(tail, 0, sizeof tail); memcpy(tail, src, 32u * cnt); src = tail; }
        __m256i in[8], out[8];
        for (int i = 0; i < 8; i++) in[i] = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(src + 32 * i)), bs);
        aud19_transpose(in);                                                     /* in[k] = word k of the 8 iterations */
        uint32_t silent, why[3];
        uint32_t bad = aud19_block8(&K, in, out, &silent, why);
        bad &= (1u << cnt) - 1u;
        if (__builtin_expect(bad != 0, 0)) {
            const uint32_t cm = (1u << cnt) - 1u;                                /* the first unsafe lane and what is behind it: counted as seen */
            for (int i = 0; i < 3; i++) g_aud19ce4_why[i] += (uint32_t)__builtin_popcount(why[i] & cm);
        }
        const uint32_t good = bad ? (uint32_t)__builtin_ctz(bad) : cnt;
        if (good) {
            aud19_transpose(out);                                                /* out[i] = the 8 words of iteration i */
            uint8_t* dst = ls + A + 32u * done;
            for (uint32_t i = 0; i < good; i++)
                _mm256_storeu_si256((__m256i*)(dst + 32u * i), _mm256_shuffle_epi8(out[i], bs));
            silent_total += (uint32_t)__builtin_popcount(silent & ((1u << good) - 1u));
        }
        done += good;
        if (bad) { unsafe_hit = 1; break; }
    }
    g_aud19ce4_stat[7] += done; g_aud19ce4_stat[8] += silent_total;
    if (done) {
        for (int l = 0; l < 4; l++) ctx->gpr[12]._u32[l] += 32u * done;
    }
    if (unsafe_hit) { AUD_STAT(done ? 6 : 5); return 0; }
    for (int l = 0; l < 4; l++) ctx->gpr[29]._u32[l] = ctx->gpr[22]._u32[l] > ctx->gpr[12]._u32[l] ? 0xFFFFFFFFu : 0u;
    AUD_STAT(0);
    return 1;
}

#else
int aud_try_19ce4(spu_context* ctx) { (void)ctx; AUD_STAT(1); return 0; }
#endif

static int s_aud19ce4_env = -1;
static unsigned long long s_aud19ce4_calls, s_aud19ce4_next = 4096;

static void aud19ce4_log(const char* what)
{
    fprintf(stderr, "[aud19ce4] %s%llu attempts: %llu finished the loop natively; %llu iterations native (%llu silent); declined at an "
                    "unsafe first iteration %llu, after a prefix %llu (big %llu, S=0 %llu, T=0 %llu); mode / gates %llu, range %llu, code page %llu, constants %llu\n",
            what, g_aud19ce4_stat[9], g_aud19ce4_stat[0], g_aud19ce4_stat[7], g_aud19ce4_stat[8], g_aud19ce4_stat[5],
            g_aud19ce4_stat[6], g_aud19ce4_why[0], g_aud19ce4_why[1], g_aud19ce4_why[2], g_aud19ce4_stat[1], g_aud19ce4_stat[2],
            g_aud19ce4_stat[3], g_aud19ce4_stat[4]);
}

/* the hook's entry (top of every lifted iteration): the switch, the call, now and then a line */
int gt6_native_aud19ce4(spu_context* ctx)
{
    int e = s_aud19ce4_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUD19CE4");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_aud19ce4_env = e;
        fprintf(stderr, "[aud19ce4] the distortion level loop (socepdidist 0x19CE4) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUD19CE4=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_19ce4(ctx);
    if (__builtin_expect(++s_aud19ce4_calls >= s_aud19ce4_next, 0)) {
        s_aud19ce4_next = s_aud19ce4_calls + (1ull << 20);
        aud19ce4_log("");
    }
    return done;
}
