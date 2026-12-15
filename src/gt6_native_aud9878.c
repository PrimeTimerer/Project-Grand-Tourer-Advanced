/* gt6_native_aud9878.c - [GT6 0202] the engine-sound synthesiser's second biquad loop (SGX audio module socisynth, load 0x04C00,
 * leaf LS 0x9878, the second stage loop whose first sibling is 0x9318) as native code. Fourth audio leaf after 0x9318 / 0x12DC0 /
 * 0xB468 and the same shape as 0x9318 / 0x12DC0: a scalar direct-form-I biquad whose unused lanes 1-3 saturate to the SPU's
 * extended range, so every sample paid exact fix-ups on the lifted path.
 *
 * The lifted loop, per sample n (r7 = byte offset, 0 .. r22 step 4, r22 = 1024 in the game), lane 0 only (lanes 1-3 of every
 * loop value are dead: every op is lane-wise or reads word 0 of its address / control / branch operand):
 *     t0 = fm(c1, x1); t1 = fma(b0, x, t0); t2 = fma(b2, x2, t1); t3 = fnms(a1, y1, t2); y = fnms(a2, y2, t3)
 * with x = the LS word at r7 + r17 (the input buffer), y stored to the LS word at r7 + r14 (the output buffer; r17 == r14 in
 * place for every stage after the first), c1 = r20, b0 = r23, b2 = r19, a1 = r18, a2 = r21, x1 / x2 = r13 / r15,
 * y1 / y2 = r10 / r11. After the loop: r17 = r14 and the four state words x[N-1], x[N-2], y[N-1], y[N-2] are inserted
 * (read-modify-write, in this order) into the quads at the byte addresses r24, r25, r26, r27; the only exit is 0x9918.
 * Live-in at 0x9918 that the loop writes: r17 (scripts: scratch/aud/live.py; r66 r80 r83 r85 r86 appear live there only because
 * the following leaf 0x9A50 loads them as promoted locals before defining them - it writes each before its first read).
 *
 * aud_try_9878(ctx) returns 1 when it did the call (LS and registers committed exactly as the lifted loop leaves them where the
 * exit reads them) and the lifted code goes on at 0x9918, 0 when a guard failed or a value left the plain single range (LS and
 * registers untouched: the lifted loop runs). AVX2 + FMA only. Exactness as in gt6_native_aud9318.c / gt6_native_aud12dc0.c:
 * speculate into local arrays, track the largest |bits| of every intermediate and result, commit only when all are
 * < 0x7F7FFFFF; a -0 intermediate differs from the lifted +0 only in the sign of a zero, so only the stored y is cleared.
 * Guards: SPU float mode, LS diagnostics, count 1 .. 256 (r22 - r7 a multiple of 4), word aligned in / out addresses inside
 * the LS, in place or disjoint buffers, no resident code page under the output or the four state words.
 *
 * The call sits at the top of the leaf's dispatcher in spu_audio/gt6_socisynth_04c00/spu_recomp.c (generated; put back by
 * tools/native_aud9878_hook.py after a new lift). On by default; GT6_NATIVE_AUD9878=0 off. The first line "[aud9878]" after
 * 4,096 calls and then every 2^20 calls gives how many calls ran native and why the others did not. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native, 1 mode / gates, 2 count, 3 address, 4 code page, 5 feed-forward range, 6 recurrence range (one thread: plain) */
unsigned long long g_aud9878_stat[8];
#define AUD_STAT(i) (g_aud9878_stat[i]++)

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

int aud_try_9878(spu_context* ctx)
{
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { AUD_STAT(1); return 0; }
    const uint32_t r7 = ctx->gpr[7]._u32[0], r22 = ctx->gpr[22]._u32[0];
    const uint32_t span = r22 - r7;                                   /* the loop runs until r7 == r22, steps of 4 */
    if (__builtin_expect(span == 0 || (span & 3u) != 0 || span > 4u * AUD_MAXN, 0)) { AUD_STAT(2); return 0; }
    const uint32_t N = span >> 2, nbytes = span;
    const uint32_t ai = r7 + ctx->gpr[17]._u32[0], ao = r7 + ctx->gpr[14]._u32[0];     /* the first sample's input / output address */
    if (__builtin_expect(((ai | ao) & 3u) != 0 || ai > (uint32_t)SPU_LS_SIZE || ao > (uint32_t)SPU_LS_SIZE ||
                         ai + nbytes > (uint32_t)SPU_LS_SIZE || ao + nbytes > (uint32_t)SPU_LS_SIZE, 0)) { AUD_STAT(3); return 0; }
    if (__builtin_expect(ai != ao && !(ai + nbytes <= ao || ao + nbytes <= ai), 0)) { AUD_STAT(3); return 0; }   /* in place or apart */
    uint32_t sa[4];                                   /* x[N-1], x[N-2], y[N-1], y[N-2] go to the words at r24, r25, r26, r27 */
    sa[0] = ctx->gpr[24]._u32[0]; sa[1] = ctx->gpr[25]._u32[0]; sa[2] = ctx->gpr[26]._u32[0]; sa[3] = ctx->gpr[27]._u32[0];
    if (__builtin_expect(aud_page_watched(ctx, ao, nbytes), 0)) { AUD_STAT(4); return 0; }
    for (int k = 0; k < 4; k++)
        if (__builtin_expect(aud_page_watched(ctx, sa[k] & SPU_LS_MASK & ~0xFu, 16), 0)) { AUD_STAT(4); return 0; }

    const uint8_t* ls = ctx->ls;
    /* buf[0] = x2 init (r15), buf[1] = x1 init (r13), buf[2 + n] = x[n]; raw bits */
    _Alignas(32) uint32_t buf[AUD_MAXN + 16];
    _Alignas(32) float F[AUD_MAXN + 8];
    _Alignas(32) uint32_t T3[AUD_MAXN + 8], Y[AUD_MAXN + 8];
    buf[0] = ctx->gpr[15]._u32[0];
    buf[1] = ctx->gpr[13]._u32[0];
    const __m256i bs = _mm256_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12, 3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    const uint32_t nb = N & ~7u, M = (N + 7u) & ~7u;
    for (uint32_t n = 0; n < nb; n += 8)
        _mm256_storeu_si256((__m256i*)(buf + 2 + n), _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + ai + 4 * n)), bs));
    for (uint32_t n = nb; n < N; n++) buf[2 + n] = aud_be32(ls + ai + 4 * n);
    for (uint32_t n = N; n < M; n++) buf[2 + n] = 0;

    /* feed-forward part, eight samples at a time, off the recurrence's critical path */
    const __m256 c1 = _mm256_set1_ps(aud_f(ctx->gpr[20]._u32[0]));
    const __m256 b0 = _mm256_set1_ps(aud_f(ctx->gpr[23]._u32[0]));
    const __m256 b2 = _mm256_set1_ps(aud_f(ctx->gpr[19]._u32[0]));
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
    const __m128 a1 = _mm_set_ss(aud_f(ctx->gpr[18]._u32[0]));
    const __m128 a2 = _mm_set_ss(aud_f(ctx->gpr[21]._u32[0]));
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
        _mm256_storeu_si256((__m256i*)(w + ao + 4 * n), _mm256_shuffle_epi8(_mm256_load_si256((const __m256i*)(Y + n)), bs));
    for (uint32_t n = nb; n < N; n++) aud_st_be32(w + ao + 4 * n, Y[n]);
    const uint32_t xl = buf[1 + N], xp = buf[N];                        /* x[N-1], x[N-2] (x1 init when N == 1) */
    const uint32_t yl = Y[N - 1], yp = N >= 2 ? Y[N - 2] : ctx->gpr[10]._u32[0];
    const uint32_t sv[4] = { xl, xp, yl, yp };
    for (int k = 0; k < 4; k++) {
        const uint32_t qa = sa[k] & SPU_LS_MASK & ~0xFu;
        aud_st_be32(w + qa + 4u * ((sa[k] >> 2) & 3u), sv[k]);
    }
    /* registers: r17 = r14 (whole quad, live at 0x9918), r7 (whole quad), lane 0 of the loop values (dead at the exit) */
    ctx->gpr[17] = ctx->gpr[14];
    ctx->gpr[7] = spu_ai(ctx->gpr[7], (int)nbytes);
    ctx->gpr[9]._u32[0] = xl;   ctx->gpr[13]._u32[0] = xl;  ctx->gpr[12]._u32[0] = xp;  ctx->gpr[15]._u32[0] = xp;
    ctx->gpr[8]._u32[0] = yl;   ctx->gpr[10]._u32[0] = yl;  ctx->gpr[16]._u32[0] = yp;  ctx->gpr[11]._u32[0] = yp;
    AUD_STAT(0);
    return 1;
}

#else
int aud_try_9878(spu_context* ctx) { (void)ctx; AUD_STAT(1); return 0; }
#endif

static int s_aud9878_env = -1;
static unsigned long long s_aud9878_calls, s_aud9878_next = 4096;

/* the hook's entry: the switch, the call, now and then a line. 0 = run the lifted loop, 1 = go on at 0x9918 */
int gt6_native_aud9878(spu_context* ctx)
{
    int e = s_aud9878_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUD9878");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_aud9878_env = e;
        fprintf(stderr, "[aud9878] the engine-sound second biquad (socisynth 0x9878) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUD9878=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_9878(ctx);
    if (__builtin_expect(++s_aud9878_calls >= s_aud9878_next, 0)) {
        s_aud9878_next = s_aud9878_calls + (1ull << 20);
        fprintf(stderr, "[aud9878] %llu calls: %llu native; the lifted loop for mode / gates %llu, count %llu, address %llu, "
                        "code page %llu, range %llu + %llu\n",
                s_aud9878_calls, g_aud9878_stat[0], g_aud9878_stat[1], g_aud9878_stat[2], g_aud9878_stat[3],
                g_aud9878_stat[4], g_aud9878_stat[5], g_aud9878_stat[6]);
    }
    return done;
}
