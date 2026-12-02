/* gt6_native_aud9318.c - [GT6 0198] the engine-sound synthesiser's biquad (SGX audio module socisynth, load 0x04C00, leaf LS
 * 0x9318) as native code. The sound of the whole game is mixed by ONE SPU host thread; on the development PC (Zen 5, the
 * AVX-512 clones) it is 65 .. 93 % busy, so a 6-core CPU without AVX-512 runs out of time and the sound stutters (public
 * issues: sound stutters in races). This leaf took 25.6 % of all SPU float fix-up calls of a race ([GT6 0180]): a scalar
 * direct-form-I biquad over up to 256 samples in place, whose unused lanes 1-3 saturate to the SPU's extended range, so every
 * sample paid two exact fix-ups. Offline (tools/tests/test_aud_leaf.c): 11.5 us -> 0.57 us a 256-sample call (about 20x),
 * bit-identical over 1.5 M random calls + a 100,000-case edge sweep + 2,000 code-page calls (whole local store and the
 * live-in registers at the exit 0x93B4 compared; scratch/aud/phase12.txt).
 *
 * The lifted loop, per sample n, lane 0 only (lanes 1-3 of every value are dead - scratch/aud/report.txt):
 *     t0 = fm(x1, c1); t1 = fma(b0, x, t0); t2 = fma(x2, b2, t1); t3 = fnms(y1, a1, t2); y = fnms(y2, a2, t3)
 * with x = the LS word, x1 / x2 = the two samples before (r13 / r16), y1 / y2 = the two outputs before (r10 / r11), and at
 * the exit the four state words x[N-1], x[N-2], y[N-1], y[N-2] inserted into the quads at r23 .. r26.
 *
 * aud_try_9318(ctx) returns 1 when it did the call (LS and state committed exactly as the lifted loop leaves them; the caller
 * then goes to the exit 0x93B4), 0 when a guard failed or a value left the plain single range (LS and registers untouched: the
 * lifted loop runs). AVX2 + FMA only.
 *
 * Exactness: the host op in MXCSR round-toward-zero / FTZ / DAZ equals the SPU op for every result below FLT_MAX in magnitude
 * (the lifted helpers' own fast path). The speculation computes everything into local arrays, tracks the largest |bits| of
 * every intermediate and result, and commits only when all are < 0x7F7FFFFF (no Inf / NaN = no extended-range operand reached
 * an op, no overflow). A -0 intermediate differs from the lifted +0 only in the sign of a zero, which can only reach a zero
 * result, so only the stored y is cleared.
 *
 * The call sits at the top of the leaf's dispatcher in spu_audio/gt6_socisynth_04c00/spu_recomp.c (generated - put back by
 * tools/native_aud9318_hook.py after a new lift). On by default; GT6_NATIVE_AUD9318=0 off. The first line "[aud9318]" after
 * 4,096 calls and then every 2^20 calls gives how many calls ran native and why the others did not. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native, 1 mode / gates, 2 count, 3 address, 4 code page, 5 feed-forward range, 6 recurrence range (one thread: plain) */
unsigned long long g_aud9318_stat[8];
#define AUD_STAT(i) (g_aud9318_stat[i]++)

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && !defined(SPU_SCALAR_HELPERS)

#define AUD_MAXN 256

static inline uint32_t aud_be32(const uint8_t* p) { uint32_t w; memcpy(&w, p, 4); return __builtin_bswap32(w); }
static inline void aud_st_be32(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static inline float aud_f(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }
static inline int aud_page_watched(const spu_context* ctx, uint32_t lsa, uint32_t size)
{
    const uint32_t first = lsa >> SPU_CODE_PAGE_SHIFT, last = (lsa + size - 1) >> SPU_CODE_PAGE_SHIFT;
    uint64_t w = ctx->resident_code_pages[first >> 6] & (UINT64_C(1) << (first & 63));
    if (last != first) w |= ctx->resident_code_pages[last >> 6] & (UINT64_C(1) << (last & 63));
    return w != 0;
}
static inline uint32_t aud_hmax(__m256i v)
{
    __m128i m = _mm_max_epu32(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
    m = _mm_max_epu32(m, _mm_shuffle_epi32(m, 0x4E));
    m = _mm_max_epu32(m, _mm_shuffle_epi32(m, 0xB1));
    return (uint32_t)_mm_cvtsi128_si32(m);
}

int aud_try_9318(spu_context* ctx)
{
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { AUD_STAT(1); return 0; }
    const uint32_t r7 = ctx->gpr[7]._u32[0], r14 = ctx->gpr[14]._u32[0], r22 = ctx->gpr[22]._u32[0];
    const uint32_t nbytes = r22 - r7;
    if (__builtin_expect(nbytes == 0 || (nbytes & 3u) != 0 || nbytes > 4u * AUD_MAXN, 0)) { AUD_STAT(2); return 0; }
    const uint32_t N = nbytes >> 2;
    uint32_t A0 = r7 + r14;
    if (__builtin_expect((A0 & 3u) != 0, 0)) { AUD_STAT(3); return 0; }
    A0 &= SPU_LS_MASK;
    if (__builtin_expect(A0 + nbytes > (uint32_t)SPU_LS_SIZE, 0)) { AUD_STAT(3); return 0; }
    uint32_t sa[4];
    for (int k = 0; k < 4; k++) sa[k] = ctx->gpr[23 + k]._u32[0];
    if (__builtin_expect(aud_page_watched(ctx, A0, nbytes), 0)) { AUD_STAT(4); return 0; }
    for (int k = 0; k < 4; k++)
        if (__builtin_expect(aud_page_watched(ctx, sa[k] & SPU_LS_MASK & ~0xFu, 16), 0)) { AUD_STAT(4); return 0; }

    const uint8_t* ls = ctx->ls;
    /* buf[0] = x2 init (r16), buf[1] = x1 init (r13), buf[2 + n] = x[n]; raw bits */
    _Alignas(32) uint32_t buf[AUD_MAXN + 16];
    _Alignas(32) float F[AUD_MAXN + 8];
    _Alignas(32) uint32_t T3[AUD_MAXN + 8], Y[AUD_MAXN + 8];
    buf[0] = ctx->gpr[16]._u32[0];
    buf[1] = ctx->gpr[13]._u32[0];
    const __m256i bs = _mm256_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12, 3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    const uint32_t nb = N & ~7u, M = (N + 7u) & ~7u;
    for (uint32_t n = 0; n < nb; n += 8)
        _mm256_storeu_si256((__m256i*)(buf + 2 + n), _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + A0 + 4 * n)), bs));
    for (uint32_t n = nb; n < N; n++) buf[2 + n] = aud_be32(ls + A0 + 4 * n);
    for (uint32_t n = N; n < M; n++) buf[2 + n] = 0;

    /* feed-forward part, eight samples at a time, off the recurrence's critical path */
    const __m256 c1 = _mm256_set1_ps(aud_f(ctx->gpr[19]._u32[0]));
    const __m256 b0 = _mm256_set1_ps(aud_f(ctx->gpr[21]._u32[0]));
    const __m256 b2 = _mm256_set1_ps(aud_f(ctx->gpr[18]._u32[0]));
    const __m256i absm = _mm256_set1_epi32(0x7FFFFFFF);
    __m256i mx = _mm256_setzero_si256();
    for (uint32_t n = 0; n < M; n += 8) {
        const __m256 x = _mm256_loadu_ps((const float*)(buf + 2 + n));
        const __m256 x1 = _mm256_loadu_ps((const float*)(buf + 1 + n));
        const __m256 x2 = _mm256_loadu_ps((const float*)(buf + n));
        const __m256 t0 = _mm256_mul_ps(x1, c1);
        const __m256 t1 = _mm256_fmadd_ps(b0, x, t0);
        const __m256 t2 = _mm256_fmadd_ps(x2, b2, t1);
        __m256i a0 = _mm256_and_si256(_mm256_castps_si256(t0), absm);
        __m256i a1v = _mm256_and_si256(_mm256_castps_si256(t1), absm);
        __m256i a2v = _mm256_and_si256(_mm256_castps_si256(t2), absm);
        __m256 tt = t2;
        if (n + 8 > N) {                           /* the tail block: lanes >= N are padding, not part of the loop */
            const __m256i lane = _mm256_cmpgt_epi32(_mm256_set1_epi32((int)(N - n)), _mm256_setr_epi32(0,1,2,3,4,5,6,7));
            a0 = _mm256_and_si256(a0, lane); a1v = _mm256_and_si256(a1v, lane); a2v = _mm256_and_si256(a2v, lane);
            tt = _mm256_and_ps(t2, _mm256_castsi256_ps(lane));
        }
        mx = _mm256_max_epu32(mx, _mm256_max_epu32(a0, _mm256_max_epu32(a1v, a2v)));
        _mm256_store_ps(F + n, tt);
    }
    if (__builtin_expect(aud_hmax(mx) >= 0x7F7FFFFFu, 0)) { AUD_STAT(5); return 0; }

    /* the recurrence: two dependent fused multiply-adds a sample */
    const __m128 a1 = _mm_set_ss(aud_f(ctx->gpr[17]._u32[0]));
    const __m128 a2 = _mm_set_ss(aud_f(ctx->gpr[20]._u32[0]));
    const __m128 sgn = _mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u));
    __m128 ny1 = _mm_xor_ps(_mm_set_ss(aud_f(ctx->gpr[10]._u32[0])), sgn);
    __m128 ny2 = _mm_xor_ps(_mm_set_ss(aud_f(ctx->gpr[11]._u32[0])), sgn);
    for (uint32_t n = 0; n < N; n++) {
        const __m128 t3 = _mm_fmadd_ss(ny1, a1, _mm_load_ss(F + n));
        const __m128 y = _mm_fmadd_ss(ny2, a2, t3);
        _mm_store_ss((float*)(T3 + n), t3);
        _mm_store_ss((float*)(Y + n), y);
        ny2 = ny1;
        ny1 = _mm_xor_ps(y, sgn);
    }
    for (uint32_t n = N; n < M; n++) { T3[n] = 0; Y[n] = 0; }
    {
        __m256i m2 = _mm256_setzero_si256();
        const __m256i neg0 = _mm256_set1_epi32((int)0x80000000u);
        for (uint32_t n = 0; n < M; n += 8) {
            const __m256i t = _mm256_load_si256((const __m256i*)(T3 + n)), y = _mm256_load_si256((const __m256i*)(Y + n));
            m2 = _mm256_max_epu32(m2, _mm256_max_epu32(_mm256_and_si256(t, absm), _mm256_and_si256(y, absm)));
            _mm256_store_si256((__m256i*)(Y + n), _mm256_andnot_si256(_mm256_cmpeq_epi32(y, neg0), y));   /* -0 -> +0 */
        }
        if (__builtin_expect(aud_hmax(m2) >= 0x7F7FFFFFu, 0)) { AUD_STAT(6); return 0; }
    }

    /* commit: the words, then the four state words in the lifted order (read-modify-write of the quads) */
    uint8_t* w = ctx->ls;
    for (uint32_t n = 0; n < nb; n += 8)
        _mm256_storeu_si256((__m256i*)(w + A0 + 4 * n), _mm256_shuffle_epi8(_mm256_load_si256((const __m256i*)(Y + n)), bs));
    for (uint32_t n = nb; n < N; n++) aud_st_be32(w + A0 + 4 * n, Y[n]);
    const uint32_t xl = buf[1 + N], xp = buf[N];                        /* x[N-1], x[N-2] (x1 init when N == 1) */
    const uint32_t yl = Y[N - 1], yp = N >= 2 ? Y[N - 2] : ctx->gpr[10]._u32[0];
    const uint32_t sv[4] = { xl, xp, yl, yp };
    u128 q[4];
    for (int k = 0; k < 4; k++) {
        const uint32_t qa = sa[k] & SPU_LS_MASK & ~0xFu;
        aud_st_be32(w + qa + 4u * ((sa[k] >> 2) & 3u), sv[k]);
        for (int j = 0; j < 4; j++) q[k]._u32[j] = aud_be32(w + qa + 4 * j);
    }
    /* registers (dead at the exit, kept as the lifted code leaves them where cheap): the quads of r37 r7 r62 r60, lane 0 of the loop values */
    ctx->gpr[37] = q[0]; ctx->gpr[7] = q[1]; ctx->gpr[62] = q[2]; ctx->gpr[60] = q[3];
    ctx->gpr[8]._u32[0] = xl;  ctx->gpr[13]._u32[0] = xl;
    ctx->gpr[12]._u32[0] = xp; ctx->gpr[16]._u32[0] = xp;
    ctx->gpr[9]._u32[0] = yl;  ctx->gpr[10]._u32[0] = yl;
    ctx->gpr[15]._u32[0] = yp; ctx->gpr[11]._u32[0] = yp;
    AUD_STAT(0);
    return 1;
}

#else
int aud_try_9318(spu_context* ctx) { (void)ctx; AUD_STAT(1); return 0; }
#endif

static int s_aud9318_env = -1;
static unsigned long long s_aud9318_calls, s_aud9318_next = 4096;

/* the hook's entry: the switch, the call, now and then a line */
int gt6_native_aud9318(spu_context* ctx)
{
    int e = s_aud9318_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUD9318");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_aud9318_env = e;
        fprintf(stderr, "[aud9318] the engine-sound biquad (socisynth 0x9318) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUD9318=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_9318(ctx);
    if (__builtin_expect(++s_aud9318_calls >= s_aud9318_next, 0)) {
        s_aud9318_next = s_aud9318_calls + (1ull << 20);
        fprintf(stderr, "[aud9318] %llu calls: %llu native; the lifted loop for mode / gates %llu, count %llu, address %llu, "
                        "code page %llu, range %llu + %llu\n",
                s_aud9318_calls, g_aud9318_stat[0], g_aud9318_stat[1], g_aud9318_stat[2], g_aud9318_stat[3],
                g_aud9318_stat[4], g_aud9318_stat[5], g_aud9318_stat[6]);
    }
    return done;
}
