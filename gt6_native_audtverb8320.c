/* gt6_native_audtverb8320.c - [GT6 0216] the reverb's four-sample recursive filter loop (SGX audio module socetverb, load 0x04C00,
 * leaf LS 0x8320, falls through to 0x8370) as native code. The game's sound is mixed by ONE SPU host thread that runs out of
 * time on 6-core CPUs without AVX-512 (sound stutter); this leaf is one of the ten hottest audio leaves.
 *
 * What the lifted leaf does (n = r10 iterations, a do-while counting r10 down to 0; per iteration a quad x = LS[r8], d = LS[r9]):
 *     P  = x * r16                                      (lane-wise)
 *     m1 = P rotated left 4 bytes (words 1 2 3 0), m2 = by 8 (2 3 0 1), m3 = by 12 (3 0 1 2), m4 = P
 *     a  = fma(S, r11, m1);   b = shufb(S, a, r12)      S = r7, the state quad (lane-wise fma, word-select shuffle)
 *     c  = fma(b, r11, m2);   e = shufb(b, c, r12)
 *     f  = fma(e, r11, m3);   g = shufb(e, f, r12)
 *     S  = fma(g, r11, m4);   y = fma(S, r15, d);       LS[r8] = y;  r8 += 16, r9 += 16
 * The four stages are serial through the state quad, so the eight lanes of nothing are independent across stages; but all four lanes
 * are real data (every lane reaches the LS word or the state), so no lane is dead. The lifted code is slow because each of the
 * eight u128 ops goes through the helpers (widen / TwoSum / pack) and the shuffles through spu_shufb; the native code keeps the
 * chain in __m128 registers: 5 fmadd, 1 mul, 3 word shuffles (one vpermps each on the 8-word pool, the index set once per call
 * from the pattern r12) and 3 immediate rotations per iteration.
 *
 * Exactness: the host op under MXCSR round-toward-zero / FTZ / DAZ (the SPU float mode) equals the SPU op for every operand of
 * biased exponent below 255 and every result below FLT_MAX in magnitude (the lifted helpers' own fast path; the fma is fused).
 * The largest |bits| of every input, intermediate and result is tracked over the whole call; a value at >= 0x7F7FFFFF (extended
 * range / overflow) declines the whole call before anything is written. A zero SIGN only matters in what is stored or committed
 * (the SPU's zero is +0, the host's flushed result may be -0): cleared with + 0.0 there. The shuffle pattern r12 must be word
 * aligned (every word = four consecutive source bytes of one of the 8 pool words, or a constant-code word 0x00 / 0xFF / 0x80);
 * anything else declines. Speculate and commit: the 4n result quads are collected in a buffer and written only when the whole
 * call is safe. The LS aliasing the lifted order can see (a quad of the r9 stream written by an earlier iteration of the r8
 * stream) declines; so does a resident code page under a quad written.
 *
 * aud_try_tverb8320(ctx) returns 1 when the whole leaf was done (LS and every register the lifted leaf writes - r7 r8 r9 r10
 * r56-r60 r62-r70 - committed exactly as the lifted loop leaves them; the lifted code goes on at 0x8370) and 0 when a guard
 * failed (nothing touched: the lifted leaf runs). Registers other than those are not written by the leaf at all.
 *
 * On by default; GT6_NATIVE_AUDTVERB=0 off. "[audtverb]" lines: at the start, then after 4,096 and every 2^20 calls. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native, 1 mode / gates, 2 count / aliasing, 3 pattern, 4 code page, 5 value out of the plain range, 6 iterations done native */
unsigned long long g_audtverb8320_stat[8];
#define AUD_STAT(i) (g_audtverb8320_stat[i]++)

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && !defined(SPU_SCALAR_HELPERS)

enum { AUDTV_MAXN = 256 };

static inline int audtv_page_watched(const spu_context* ctx, uint32_t lsa)
{
    const uint32_t pg = lsa >> SPU_CODE_PAGE_SHIFT;                     /* a 16-byte aligned quad never crosses a page */
    return (ctx->resident_code_pages[pg >> 6] >> (pg & 63)) & 1u;
}
static inline __m128 audtv_ld(const uint8_t* p)
{
    return _mm_castsi128_ps(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)p), _mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12)));
}
static inline void audtv_st(uint8_t* p, __m128 v)
{
    _mm_storeu_si128((__m128i*)p, _mm_shuffle_epi8(_mm_castps_si128(v), _mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12)));
}
static inline __m128 audtv_v(u128 a) { return _mm_castsi128_ps(_mm_loadu_si128((const __m128i*)a._u32)); }
static inline u128 audtv_u(__m128 v) { u128 r; _mm_storeu_si128((__m128i*)r._u32, _mm_castps_si128(v)); return r; }
/* shufb(a, b, pattern) for a word aligned pattern: one vpermps of the 8-word pool (a = words 0..3, b = words 4..7), then the
 * constant words, when there are any */
static inline __m128 audtv_shuf(__m128 a, __m128 b, __m256i idx, __m128 cmask, __m128 cval, int hc)
{
    const __m256 pool = _mm256_insertf128_ps(_mm256_castps128_ps256(a), b, 1);
    const __m128 r = _mm256_castps256_ps128(_mm256_permutevar8x32_ps(pool, idx));
    return hc ? _mm_blendv_ps(r, cval, cmask) : r;
}

int aud_try_tverb8320(spu_context* ctx)
{
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { AUD_STAT(1); return 0; }
    u128* g = ctx->gpr;
    const uint32_t n = g[10]._u32[0];
    if (__builtin_expect(n == 0 || n > AUDTV_MAXN, 0)) { AUD_STAT(2); return 0; }
    const uint32_t r8 = g[8]._u32[0], r9 = g[9]._u32[0];
    {   /* a quad of the r9 stream that an earlier iteration of the r8 stream wrote: the lifted order reads the new value */
        const uint32_t e = (((r8 & SPU_LS_MASK) >> 4) - ((r9 & SPU_LS_MASK) >> 4)) & (SPU_LS_SIZE / 16 - 1);
        if (__builtin_expect(e >= 1 && e <= n - 1, 0)) { AUD_STAT(2); return 0; }
    }
    /* the pattern: a source word of the 8-word pool (idx), or a constant word */
    int32_t idxw[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    uint32_t cm[4] = { 0, 0, 0, 0 }, cv[4] = { 0, 0, 0, 0 };
    int hc = 0;
    for (int k = 0; k < 4; k++) {
        const uint32_t w = g[12]._u32[k];
        const uint32_t b0 = w >> 24, b1 = (w >> 16) & 255u, b2 = (w >> 8) & 255u, b3 = w & 255u;
        if (b0 < 0x20u && (b0 & 3u) == 0 && b1 == b0 + 1u && b2 == b0 + 2u && b3 == b0 + 3u) { idxw[k] = (int32_t)(b0 >> 2); continue; }
        if (b0 >= 0x80u && b1 >= 0x80u && b2 >= 0x80u && b3 >= 0x80u) {          /* four constant codes: 10x -> 00, 110 -> FF, 111 -> 80 */
            uint32_t v = 0;
            const uint32_t bb[4] = { b0, b1, b2, b3 };
            for (int j = 0; j < 4; j++) v = (v << 8) | ((bb[j] & 0xC0u) == 0x80u ? 0x00u : ((bb[j] & 0xE0u) == 0xC0u ? 0xFFu : 0x80u));
            cm[k] = 0xFFFFFFFFu; cv[k] = v; hc = 1; continue;
        }
        AUD_STAT(3); return 0;
    }
    /* the quads written: not under a resident code page */
    {
        uint32_t last = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t q = (r8 + 16u * i) & SPU_LS_MASK & ~0xFu;
            if (q != last) { last = q; if (__builtin_expect(audtv_page_watched(ctx, q), 0)) { AUD_STAT(4); return 0; } }
        }
    }

    const __m256i idx = _mm256_loadu_si256((const __m256i*)idxw);
    /* the usual pattern is a lane permutation of ONE operand (a shift of the lanes): vpermilps, 1 cycle, instead of the 6-cycle pool permute */
    int mode = 1;                                                               /* 1 generic pool permute, 0 all lanes from b, 2 all lanes from a */
    if (!hc) { int nb = 0; for (int k = 0; k < 4; k++) nb += idxw[k] >= 4; mode = nb == 4 ? 0 : (nb == 0 ? 2 : 1); }
    const __m128i idx4 = _mm_setr_epi32(idxw[0] & 3, idxw[1] & 3, idxw[2] & 3, idxw[3] & 3);
    { static int logged; if (!logged) { logged = 1; fprintf(stderr, "[audtverb] first pattern r12 = %08X %08X %08X %08X (mode %d: 0 = lanes of the new quad, 2 = of the state, 1 = mixed / constants), n = %u\n", g[12]._u32[0], g[12]._u32[1], g[12]._u32[2], g[12]._u32[3], mode, n); } }
    const __m128 cmask = _mm_castsi128_ps(_mm_loadu_si128((const __m128i*)cm)), cval = _mm_castsi128_ps(_mm_loadu_si128((const __m128i*)cv));
    const __m128 c11 = audtv_v(g[11]), c15 = audtv_v(g[15]), c16 = audtv_v(g[16]);
    const __m128i absm = _mm_set1_epi32(0x7FFFFFFF);
#define AUDTV_MAXABS(x) (mx = _mm_max_epu32(mx, _mm_and_si128(_mm_castps_si128(x), absm)))
    __m128 S = audtv_v(g[7]);
    __m128i mx = _mm_and_si128(_mm_castps_si128(S), absm);
    AUDTV_MAXABS(c11); AUDTV_MAXABS(c15); AUDTV_MAXABS(c16);
    const uint8_t* const ls = ctx->ls;
    const __m128 zero = _mm_setzero_ps();
    _Alignas(16) uint32_t ybuf[AUDTV_MAXN * 4];
    __m128 Sin = S, x = zero, d = zero, P = zero, m1 = zero, m2 = zero, m3 = zero, a = zero, b = zero, c = zero, e = zero, f = zero, gg = zero;
#define AUDTV_SHUF_B(a_, b_) _mm_permutevar_ps((b_), idx4)
#define AUDTV_SHUF_A(a_, b_) _mm_permutevar_ps((a_), idx4)
#define AUDTV_SHUF_G(a_, b_) audtv_shuf((a_), (b_), idx, cmask, cval, hc)
#define AUDTV_LOOP(SHUF) \
    for (uint32_t i = 0; i < n; i++) { \
        Sin = S; \
        x = audtv_ld(ls + ((r8 + 16u * i) & SPU_LS_MASK & ~0xFu)); \
        d = audtv_ld(ls + ((r9 + 16u * i) & SPU_LS_MASK & ~0xFu)); \
        P = _mm_mul_ps(x, c16); \
        m1 = _mm_shuffle_ps(P, P, _MM_SHUFFLE(0, 3, 2, 1)); \
        m2 = _mm_shuffle_ps(P, P, _MM_SHUFFLE(1, 0, 3, 2)); \
        m3 = _mm_shuffle_ps(P, P, _MM_SHUFFLE(2, 1, 0, 3)); \
        a = _mm_fmadd_ps(S, c11, m1); \
        b = SHUF(S, a); \
        c = _mm_fmadd_ps(b, c11, m2); \
        e = SHUF(b, c); \
        f = _mm_fmadd_ps(e, c11, m3); \
        gg = SHUF(e, f); \
        S = _mm_fmadd_ps(gg, c11, P); \
        const __m128 y = _mm_fmadd_ps(S, c15, d); \
        AUDTV_MAXABS(x); AUDTV_MAXABS(d); AUDTV_MAXABS(P); AUDTV_MAXABS(a); AUDTV_MAXABS(b); AUDTV_MAXABS(c); AUDTV_MAXABS(e); \
        AUDTV_MAXABS(f); AUDTV_MAXABS(gg); AUDTV_MAXABS(S); AUDTV_MAXABS(y); \
        _mm_store_ps((float*)(ybuf + 4u * i), _mm_add_ps(y, zero));               \
    }
    switch (mode) {
    case 0: AUDTV_LOOP(AUDTV_SHUF_B) break;
    case 2: AUDTV_LOOP(AUDTV_SHUF_A) break;
    default: AUDTV_LOOP(AUDTV_SHUF_G) break;
    }
    {
        __m128i m = _mm_max_epu32(mx, _mm_shuffle_epi32(mx, 0x4E));
        m = _mm_max_epu32(m, _mm_shuffle_epi32(m, 0xB1));
        if (__builtin_expect((uint32_t)_mm_cvtsi128_si32(m) >= 0x7F7FFFFFu, 0)) { AUD_STAT(5); return 0; }
    }
#undef AUDTV_MAXABS
#undef AUDTV_LOOP

    /* commit: the LS words in order, then the registers as the last lifted iteration leaves them */
    uint8_t* const lsw = ctx->ls;
    for (uint32_t i = 0; i < n; i++) audtv_st(lsw + ((r8 + 16u * i) & SPU_LS_MASK & ~0xFu), _mm_load_ps((const float*)(ybuf + 4u * i)));
    const uint32_t lq8 = (r8 + 16u * (n - 1u)) & SPU_LS_MASK & ~0xFu, lq9 = (r9 + 16u * (n - 1u)) & SPU_LS_MASK & ~0xFu;
    (void)lq8;
    /* the three shuffles of the last iteration, redone on the cleaned values: lanes taken from the state INPUT are raw only on the
     * first iteration (n == 1), where the input is the register itself (a raw -0 or denormal stays as it is) */
    const __m128 ac = _mm_add_ps(a, zero), cc2 = _mm_add_ps(c, zero), fc = _mm_add_ps(f, zero);
    const __m128 sinc = (n == 1u) ? Sin : _mm_add_ps(Sin, zero);
    const __m128 bq = audtv_shuf(sinc, ac, idx, cmask, cval, hc), eq = audtv_shuf(bq, cc2, idx, cmask, cval, hc), gq = audtv_shuf(eq, fc, idx, cmask, cval, hc);
    g[70] = audtv_u(x);                                   /* the raw quads: the x read happened before the (last) store of its own address */
    g[57] = audtv_u(d);
    g[69] = audtv_u(_mm_add_ps(P, zero));
    g[68] = audtv_u(_mm_add_ps(m1, zero));
    g[67] = audtv_u(ac);
    g[66] = audtv_u(_mm_add_ps(m2, zero));
    g[63] = audtv_u(_mm_add_ps(m3, zero));
    g[64] = audtv_u(bq);
    g[58] = audtv_u(_mm_add_ps(P, zero));
    g[65] = audtv_u(cc2);
    g[60] = audtv_u(eq);
    g[62] = audtv_u(fc);
    g[59] = audtv_u(gq);
    g[7] = audtv_u(_mm_add_ps(S, zero));
    g[56] = audtv_u(_mm_load_ps((const float*)(ybuf + 4u * (n - 1u))));
    (void)lq9;
    for (int l = 0; l < 4; l++) { g[8]._u32[l] += 16u * n; g[9]._u32[l] += 16u * n; g[10]._u32[l] -= n; }
    g_audtverb8320_stat[6] += n;
    AUD_STAT(0);
    return 1;
}

#else
int aud_try_tverb8320(spu_context* ctx) { (void)ctx; AUD_STAT(1); return 0; }
#endif

static int s_audtverb_env = -1;
static unsigned long long s_audtverb_calls, s_audtverb_next = 4096;

/* the hook's entry: the switch, the call, now and then a line. 0 = run the lifted leaf, 1 = go on at 0x8370 */
int gt6_native_audtverb8320(spu_context* ctx)
{
    int e = s_audtverb_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUDTVERB");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_audtverb_env = e;
        fprintf(stderr, "[audtverb] the reverb recursive filter loop (socetverb 0x8320) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUDTVERB=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_tverb8320(ctx);
    if (__builtin_expect(++s_audtverb_calls >= s_audtverb_next, 0)) {
        s_audtverb_next = s_audtverb_calls + (1ull << 20);
        fprintf(stderr, "[audtverb] %llu calls: %llu native (%llu iterations); the lifted leaf for mode / gates %llu, count / aliasing %llu, pattern %llu, code page %llu, value out of the plain range %llu\n",
                s_audtverb_calls, g_audtverb8320_stat[0], g_audtverb8320_stat[6], g_audtverb8320_stat[1], g_audtverb8320_stat[2],
                g_audtverb8320_stat[3], g_audtverb8320_stat[4], g_audtverb8320_stat[5]);
    }
    return done;
}
