/* gt6_native_auddist19598.c - [GT6 0217] the distortion stage's matrix-vector inner loop (SGX audio module socepdidist, load
 * 0x18C00, leaf LS 0x19598, the loop that feeds 0x195CC) as native code. The game's sound is mixed by ONE SPU host thread that
 * runs out of time on 6-core CPUs without AVX-512 (sound stutter); this leaf is one of the ten hottest audio leaves.
 *
 * What the lifted leaf does (n = r8 - r12 iterations, a do-while; r12 counts up, r8 is the end, lane 0):
 *     c  = splat of the 4 bytes at LS byte address r9 + 4 i (read as a quad, rotated by r9 & 15, shuffled with r14 = splat
 *          0x00010203; for a word aligned r9 simply the float at r9 + 4 i)
 *     r13 = fma(c, LS[r10 + 32 i + 0x00 .. 16], r13)     r11 = fma(c, LS[r10 + 32 i + 0x10 .. 16], r11)
 * i.e. eight dot-product accumulators (r13 = outputs 0..3, r11 = outputs 4..7) over n inputs; 195CC then stores them.
 * All eight lanes are used, so nothing is dead: the lifted loop is slow only because every u128 fma goes through the helper
 * (widen to double, TwoSum check) and every iteration reloads / re-rotates six quads. The native code keeps both accumulators
 * in one 256-bit register: acc = fmadd(splat(c), m, acc), one fused op (4 cycles of latency) per iteration, in the same order.
 *
 * Exactness: the host op under MXCSR round-toward-zero / FTZ / DAZ (the SPU float mode) equals the SPU fma for every operand
 * of biased exponent below 255 and every result below FLT_MAX in magnitude (the lifted helpers' own fast path; fused, so the
 * product is never rounded alone). The largest |bits| of every input and every accumulator state is tracked; a value at
 * >= 0x7F7FFFFF (the SPU's extended range or overflow) declines the whole call before anything is written. A zero SIGN only
 * matters in the output (the SPU's zero is +0, the host's flushed result may be -0): cleared with + 0.0 on the accumulators.
 * Speculate and commit: nothing is written to the context until the loop is known safe. The leaf writes no local store.
 *
 * aud_try_dist19598(ctx) returns 1 when the whole leaf was done (the registers the lifted leaf writes - r4 r5 r9 r10 r11 r12 r13
 * r19 r20 r21 r22 - committed exactly as the lifted loop leaves them; the lifted code goes on at 0x195CC) and 0 when a guard
 * failed (nothing touched: the lifted leaf runs). Guards: SPU float mode, LS diagnostics off, n = 0 (2^32 iterations) or
 * n > 4096, r14 not the splat shuffle, the rows not inside the LS without wrap, a plain-range check.
 *
 * On by default; GT6_NATIVE_AUDDIST=0 off. "[auddist]" lines: at the start, then after 4,096 and every 2^20 calls. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native, 1 mode / gates, 2 count / range, 3 constants, 4 value out of the plain range, 5 iterations done native */
unsigned long long g_auddist19598_stat[8];
#define AUD_STAT(i) (g_auddist19598_stat[i]++)

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && !defined(SPU_SCALAR_HELPERS)

int aud_try_dist19598(spu_context* ctx)
{
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { AUD_STAT(1); return 0; }
    u128* g = ctx->gpr;
    const uint32_t n = g[8]._u32[0] - g[12]._u32[0];
    if (__builtin_expect(n == 0 || n > 4096u, 0)) { AUD_STAT(2); return 0; }
    if (__builtin_expect(g[14]._u32[0] != 0x00010203u || g[14]._u32[1] != 0x00010203u || g[14]._u32[2] != 0x00010203u ||
                         g[14]._u32[3] != 0x00010203u, 0)) { AUD_STAT(3); return 0; }
    const uint32_t r9 = g[9]._u32[0], r10 = g[10]._u32[0];
    const uint32_t A = r10 & SPU_LS_MASK & ~0xFu;
    if (__builtin_expect((uint64_t)A + 32ull * n > (uint64_t)SPU_LS_SIZE, 0)) { AUD_STAT(2); return 0; }

    const uint8_t* const ls = ctx->ls;
    const __m256i bs = _mm256_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12, 3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    const __m256i absm = _mm256_set1_epi32(0x7FFFFFFF);
    /* the accumulators: lanes 0..3 = r13, lanes 4..7 = r11 (the row words at +0x00 / +0x10 are the same two halves) */
    __m256 acc = _mm256_castsi256_ps(_mm256_set_m128i(_mm_loadu_si128((const __m128i*)g[11]._u32), _mm_loadu_si128((const __m128i*)g[13]._u32)));
    __m256i mx = _mm256_and_si256(_mm256_castps_si256(acc), absm);
    uint32_t cmx = 0, cw = 0;
    const uint8_t* row = ls + A;
    uint32_t a = r9 & SPU_LS_MASK;
    for (uint32_t i = 0; i < n; i++, row += 32, a = (a + 4u) & SPU_LS_MASK) {
        const uint32_t qa = a & ~0xFu, sh = a & 0xFu;
        if (__builtin_expect((sh & 3u) == 0, 1)) { uint32_t v; memcpy(&v, ls + qa + sh, 4); cw = __builtin_bswap32(v); }
        else { cw = 0; for (uint32_t b = 0; b < 4; b++) cw = (cw << 8) | ls[qa + ((sh + b) & 15u)]; }
        cmx = (cw & 0x7FFFFFFFu) > cmx ? (cw & 0x7FFFFFFFu) : cmx;
        const __m256i m = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)row), bs);
        acc = _mm256_fmadd_ps(_mm256_castsi256_ps(_mm256_set1_epi32((int)cw)), _mm256_castsi256_ps(m), acc);
        mx = _mm256_max_epu32(mx, _mm256_max_epu32(_mm256_and_si256(m, absm), _mm256_and_si256(_mm256_castps_si256(acc), absm)));
    }
    {
        __m128i m = _mm_max_epu32(_mm256_castsi256_si128(mx), _mm256_extracti128_si256(mx, 1));
        m = _mm_max_epu32(m, _mm_shuffle_epi32(m, 0x4E));
        m = _mm_max_epu32(m, _mm_shuffle_epi32(m, 0xB1));
        const uint32_t big = (uint32_t)_mm_cvtsi128_si32(m);
        if (__builtin_expect((big > cmx ? big : cmx) >= 0x7F7FFFFFu, 0)) { AUD_STAT(4); return 0; }
    }

    /* commit: a zero result is +0 on the SPU; then the registers the lifted loop leaves */
    acc = _mm256_add_ps(acc, _mm256_setzero_ps());
    const uint32_t r9l = g[9]._u32[0] + 4u * (n - 1u), r10l = r10 + 32u * (n - 1u);
    const u128 q22 = spu_ls_read128(ctx, r9l);
    u128 r9v = g[9]; for (int l = 0; l < 4; l++) r9v._u32[l] = g[9]._u32[l] + 4u * (n - 1u);
    const u128 r21 = spu_rotqby(q22, r9v);
    const u128 r4 = spu_ls_read128(ctx, r10l + 0x10u), r5 = spu_ls_read128(ctx, r10l + 0x0u);
    u128 r20; for (int l = 0; l < 4; l++) r20._u32[l] = r21._u32[0];
    _mm_storeu_si128((__m128i*)g[13]._u32, _mm_castps_si128(_mm256_castps256_ps128(acc)));
    _mm_storeu_si128((__m128i*)g[11]._u32, _mm_castps_si128(_mm256_extractf128_ps(acc, 1)));
    g[4] = r4; g[5] = r5; g[22] = q22; g[21] = r21; g[20] = r20;
    for (int l = 0; l < 4; l++) { g[9]._u32[l] += 4u * n; g[10]._u32[l] += 32u * n; g[12]._u32[l] += n; }
    g[19] = spu_ceq(g[8], g[12]);
    g_auddist19598_stat[5] += n;
    AUD_STAT(0);
    return 1;
}

#else
int aud_try_dist19598(spu_context* ctx) { (void)ctx; AUD_STAT(1); return 0; }
#endif

static int s_auddist_env = -1;
static unsigned long long s_auddist_calls, s_auddist_next = 4096;

/* the hook's entry: the switch, the call, now and then a line. 0 = run the lifted leaf, 1 = go on at 0x195CC */
int gt6_native_auddist19598(spu_context* ctx)
{
    int e = s_auddist_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUDDIST");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_auddist_env = e;
        fprintf(stderr, "[auddist] the distortion matrix-vector loop (socepdidist 0x19598) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUDDIST=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_dist19598(ctx);
    if (__builtin_expect(++s_auddist_calls >= s_auddist_next, 0)) {
        s_auddist_next = s_auddist_calls + (1ull << 20);
        fprintf(stderr, "[auddist] %llu calls: %llu native (%llu iterations); the lifted leaf for mode / gates %llu, count / range %llu, constants %llu, value out of the plain range %llu\n",
                s_auddist_calls, g_auddist19598_stat[0], g_auddist19598_stat[5], g_auddist19598_stat[1], g_auddist19598_stat[2],
                g_auddist19598_stat[3], g_auddist19598_stat[4]);
    }
    return done;
}
