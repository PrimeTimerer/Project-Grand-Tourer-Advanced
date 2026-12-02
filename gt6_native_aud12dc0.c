/* gt6_native_aud12dc0.c - [GT6 0199] the SGX audio module socefilter (load 0x12C00) biquad leaf at LS 0x12DC0 as native code.
 * Second audio leaf after 0x9318 ([GT6 0198], gt6_native_aud9318.c) and the same shape. The game's sound is mixed by ONE SPU
 * host thread that runs out of time on 6-core CPUs without AVX-512; this leaf took 15.0 % of all SPU float fix-up calls of a
 * race ([GT6 0180]): a scalar direct-form-I biquad over r13 samples (256 in the game) in place, whose unused lanes 1-3
 * saturate to the SPU's extended range, so every sample paid exact fix-ups.
 *
 * The lifted loop, per sample n, lane 0 only (lanes 1-3 of every loop value are dead: every op is lane-wise or reads word 0
 * of its address / control / branch operand; live-in at the exits: r24 r25 r26 (0x12D40), r27-r33 r35 (0x12E60)):
 *     t0 = fm(x1, c1); t1 = fma(b0, x, t0); t2 = fma(x2, b2, t1); t3 = fnms(y1, a1, t2); y = fnms(y2, a2, t3)
 * with x = the LS word at r6 + 4n, c1 = r17, b0 = r19, b2 = r16, a1 = r15, a2 = r18, x1 / x2 = r12 / r14, y1 / y2 = r8 / r11.
 * After the loop (N = r13 samples) the leaf's own tail: r24 += 20, r25 += 16, r26 += r34 (whole quads), r47 = ceq(r27, r24),
 * the four state words x[N-1], x[N-2], y[N-1], y[N-2] inserted (read-modify-write, in this order) into the quads at the byte
 * addresses r20, r23, r22, r21, and the exit: r47 == 0 -> 0x12D40 (next block), else -> 0x12E60.
 *
 * aud_try_12dc0(ctx) returns 1 when it did the call and the lifted code goes on at 0x12D40, 2 for 0x12E60 (LS and registers
 * committed exactly as the lifted leaf leaves them where the exits read them), 0 when a guard failed or a value left the plain
 * single range (LS and registers untouched: the lifted loop runs). AVX2 + FMA only. Exactness as in gt6_native_aud9318.c:
 * speculate into local arrays, track the largest |bits| of every intermediate and result, commit only when all are
 * < 0x7F7FFFFF (no extended-range operand reached an op, no overflow); a -0 intermediate differs from the lifted +0 only in
 * the sign of a zero, so only the stored y is cleared.
 *
 * The call sits at the top of the leaf's dispatcher in spu_audio/gt6_socefilter_12c00/spu_recomp.c (generated; put back by
 * tools/native_aud12dc0_hook.py after a new lift). On by default; GT6_NATIVE_AUD12DC0=0 off. The first line "[aud12dc0]"
 * after 4,096 calls and then every 2^20 calls gives how many calls ran native and why the others did not. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native, 1 mode / gates, 2 count, 3 address, 4 code page, 5 feed-forward range, 6 recurrence range (one thread: plain) */
unsigned long long g_aud12dc0_stat[8];
#define AUD_STAT(i) (g_aud12dc0_stat[i]++)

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

int aud_try_12dc0(spu_context* ctx)
{
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { AUD_STAT(1); return 0; }
    const uint32_t N = ctx->gpr[13]._u32[0];
    if (__builtin_expect(N == 0 || N > AUD_MAXN, 0)) { AUD_STAT(2); return 0; }
    const uint32_t nbytes = N << 2;
    uint32_t A0 = ctx->gpr[6]._u32[0];
    if (__builtin_expect((A0 & 3u) != 0, 0)) { AUD_STAT(3); return 0; }
    A0 &= SPU_LS_MASK;
    if (__builtin_expect(A0 + nbytes > (uint32_t)SPU_LS_SIZE, 0)) { AUD_STAT(3); return 0; }
    uint32_t sa[4];                                   /* x[N-1], x[N-2], y[N-1], y[N-2] go to the words at r20, r23, r22, r21 */
    sa[0] = ctx->gpr[20]._u32[0]; sa[1] = ctx->gpr[23]._u32[0]; sa[2] = ctx->gpr[22]._u32[0]; sa[3] = ctx->gpr[21]._u32[0];
    if (__builtin_expect(aud_page_watched(ctx, A0, nbytes), 0)) { AUD_STAT(4); return 0; }
    for (int k = 0; k < 4; k++)
        if (__builtin_expect(aud_page_watched(ctx, sa[k] & SPU_LS_MASK & ~0xFu, 16), 0)) { AUD_STAT(4); return 0; }

    const uint8_t* ls = ctx->ls;
    /* buf[0] = x2 init (r14), buf[1] = x1 init (r12), buf[2 + n] = x[n]; raw bits */
    _Alignas(32) uint32_t buf[AUD_MAXN + 16];
    _Alignas(32) float F[AUD_MAXN + 8];
    _Alignas(32) uint32_t T3[AUD_MAXN + 8], Y[AUD_MAXN + 8];
    buf[0] = ctx->gpr[14]._u32[0];
    buf[1] = ctx->gpr[12]._u32[0];
    const __m256i bs = _mm256_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12, 3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    const uint32_t nb = N & ~7u, M = (N + 7u) & ~7u;
    for (uint32_t n = 0; n < nb; n += 8)
        _mm256_storeu_si256((__m256i*)(buf + 2 + n), _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + A0 + 4 * n)), bs));
    for (uint32_t n = nb; n < N; n++) buf[2 + n] = aud_be32(ls + A0 + 4 * n);
    for (uint32_t n = N; n < M; n++) buf[2 + n] = 0;

    /* feed-forward part, eight samples at a time, off the recurrence's critical path */
    const __m256 c1 = _mm256_set1_ps(aud_f(ctx->gpr[17]._u32[0]));
    const __m256 b0 = _mm256_set1_ps(aud_f(ctx->gpr[19]._u32[0]));
    const __m256 b2 = _mm256_set1_ps(aud_f(ctx->gpr[16]._u32[0]));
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
    const __m128 a1 = _mm_set_ss(aud_f(ctx->gpr[15]._u32[0]));
    const __m128 a2 = _mm_set_ss(aud_f(ctx->gpr[18]._u32[0]));
    const __m128 sgn = _mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u));
    __m128 ny1 = _mm_xor_ps(_mm_set_ss(aud_f(ctx->gpr[8]._u32[0])), sgn);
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
    const uint32_t yl = Y[N - 1], yp = N >= 2 ? Y[N - 2] : ctx->gpr[8]._u32[0];
    const uint32_t sv[4] = { xl, xp, yl, yp };
    for (int k = 0; k < 4; k++) {
        const uint32_t qa = sa[k] & SPU_LS_MASK & ~0xFu;
        aud_st_be32(w + qa + 4u * ((sa[k] >> 2) & 3u), sv[k]);
    }
    /* registers: the tail's own updates (whole quads, as spu_ai / spu_a), the compare, lane 0 of the loop values (dead at the exits) */
    ctx->gpr[24] = spu_ai(ctx->gpr[24], 20);
    ctx->gpr[25] = spu_ai(ctx->gpr[25], 16);
    ctx->gpr[26] = spu_a(ctx->gpr[26], ctx->gpr[34]);
    ctx->gpr[47] = spu_ceq(ctx->gpr[27], ctx->gpr[24]);
    for (int l = 0; l < 4; l++) { ctx->gpr[6]._u32[l] += nbytes; ctx->gpr[13]._u32[l] -= N; }
    ctx->gpr[10]._u32[0] = xl;  ctx->gpr[12]._u32[0] = xl;
    ctx->gpr[14]._u32[0] = xp;
    ctx->gpr[9]._u32[0] = yl;   ctx->gpr[8]._u32[0] = yl;
    ctx->gpr[11]._u32[0] = yp;
    AUD_STAT(0);
    return ctx->gpr[47]._u32[0] == 0 ? 1 : 2;
}

#else
int aud_try_12dc0(spu_context* ctx) { (void)ctx; AUD_STAT(1); return 0; }
#endif

static int s_aud12dc0_env = -1;
static unsigned long long s_aud12dc0_calls, s_aud12dc0_next = 4096;

/* the hook's entry: the switch, the call, now and then a line. 0 = run the lifted loop, 1 = go on at 0x12D40, 2 = at 0x12E60 */
int gt6_native_aud12dc0(spu_context* ctx)
{
    int e = s_aud12dc0_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUD12DC0");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_aud12dc0_env = e;
        fprintf(stderr, "[aud12dc0] the sound-filter biquad (socefilter 0x12DC0) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUD12DC0=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_12dc0(ctx);
    if (__builtin_expect(++s_aud12dc0_calls >= s_aud12dc0_next, 0)) {
        s_aud12dc0_next = s_aud12dc0_calls + (1ull << 20);
        fprintf(stderr, "[aud12dc0] %llu calls: %llu native; the lifted loop for mode / gates %llu, count %llu, address %llu, "
                        "code page %llu, range %llu + %llu\n",
                s_aud12dc0_calls, g_aud12dc0_stat[0], g_aud12dc0_stat[1], g_aud12dc0_stat[2], g_aud12dc0_stat[3],
                g_aud12dc0_stat[4], g_aud12dc0_stat[5], g_aud12dc0_stat[6]);
    }
    return done;
}
