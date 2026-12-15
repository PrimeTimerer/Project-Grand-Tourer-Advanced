/* gt6_native_aud90c4.c - [GT6 0222] the engine-sound synthesiser's resampler (SGX audio module socisynth, load 0x04C00, leaf
 * LS 0x90C4, one of the ten AVX-512 leaves) as native code. The game's sound is mixed by ONE SPU host thread that runs out of
 * time on 6-core CPUs without AVX-512 (sound stutter).
 *
 * What the lifted leaf does (entered from 0x9098, which sets r11 = 0, r12 = 0, r15 = 1024, r19 = 4095): 256 output samples, one
 * per iteration i (r11 = 4 i), from a float stream with a 12-bit fractional read position:
 *     p   = r17 + r12                         (r12 += r21 each iteration: r17 start position, r21 step, 32-bit wrap)
 *     f   = (p & 4095) >> 2                   (0 .. 1023, the interpolation phase)
 *     n   = p >>a 14, k = (p >> 12) & 3       (the 4-float group and the word inside it)
 *     taps  X = the 8 consecutive floats at the 16-aligned address (r14 + 16 n) + 4 k   (three quads r35 r36 r38 read, two shufb
 *             with the control LS[r20 + 16 k] pick words k..k+3 -> r44 and k+4..k+7 -> r63)
 *     table T = LS[r16 + 16 f] (r62) and LS[r16 + 16 (1024 - f)] (r67, then shufb with the control r18 -> r64)
 *     z = fma(r44, r62, fm(r63, r64));  y = (z0 + z2) + (z1 + z3)     (shlqbyi 8 / 4 and two fa)
 *     the word at (r13 + 4 i) & ~3 <- y   (cwx + shufb + quad store: a read-modify-write of one word)
 * After the loop the same leaf (r12 = r14 + 4 * ((r17 + 256 r21) >>a 12)) either leaves for 0xA058 (r5 | r23 != 0, an unaligned
 * source) or saves the next 8 source floats, the quads at r14 + r3 and r12 + 16, to LS r22 and leaves for 0x9180.
 *
 * aud_try_90c4(ctx) returns 0 (a guard failed or a value left the plain range: LS and registers untouched, the lifted leaf runs),
 * 1 (the whole leaf was done, registers as at the exit to 0xA058) or 2 (the same for the exit 0x9180).
 * Design: "speculate and commit". Iterations 0 .. 254 are done natively (4-lane FMA on the real data, the 8 tap floats by one 32-byte
 * unaligned load, nothing written), the 255 outputs go to the LS only after every guard passed. The LAST iteration and the tail run
 * through the very spu_* helpers of the lifted code on quads rebuilt from the registers (r11 + 4 * 255, r12 + 255 r21 in every
 * lane), so every register the leaf writes (all of them, not a liveness guess) and the garbage lanes are the lifted ones.
 * Exactness of the 255 native samples:
 *  - the host op in MXCSR round-toward-zero / FTZ / DAZ (the SPU float mode, spu__x8_rz) equals the SPU op for every result below
 *    FLT_MAX in magnitude with no extended-range operand. All 16 input floats and every product, fma, partial sum and sum of every
 *    sample are tracked (largest |bits| < 0x7F7FFFFF); any hit declines the whole call.
 *  - a zero's sign never changes a nonzero value; the stored y is cleaned (a host -0 or flushed zero -> +0, the SPU's only zero).
 *  - the control quads must be the plain forms: LS[r20 + 16 k] = bytes 4k .. 4k+15 (a window of the 12 floats), r18 a lane
 *    permutation (word-aligned bytes < 32). Otherwise declined.
 *  - the lifted loop reads each sample after the earlier ones were written; the native one reads everything first, so the
 *    output quads must not meet the data windows read, the 1025-quad table, or the four control quads (disjoint, else declined).
 * Guards, all declining: not the SPU float mode, LS diagnostics armed, r11 / r15 / r19 (word 0) not 0 / 1024 / 4095, r18 or the
 * control table not plain, the table, a data window or the output not inside the LS without wrap, the output meeting what is
 * read, a resident code page under the output, a value out of range.
 *
 * The call sits at the top of the leaf's dispatcher in spu_audio/gt6_socisynth_04c00/spu_recomp.c (generated; put back by
 * tools/native_aud90c4_hook.py after a new lift); the lifted AVX2 / AVX-512 clones stay behind it. On by default;
 * GT6_NATIVE_AUD90C4=0 off. "[aud90c4]" lines: at the start, then after 4,096 calls and every 2^20 calls. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native, exit 0xA058; 1 native, exit 0x9180; 2 mode / diagnostics; 3 loop constants; 4 r18 / control table; 5 address range;
 * 6 output meets what is read; 7 code page; 8 value out of range */
unsigned long long g_aud90c4_stat[10];
#define A9_STAT(i) (g_aud90c4_stat[i]++)

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && !defined(SPU_SCALAR_HELPERS)

#define A9_NS 255u                              /* samples done natively; the 256th is the helper iteration */
#define A9_LIM ((uint32_t)SPU_LS_SIZE - 48u)    /* the last data quad group start: 3 quads must fit */

static inline void a9_st_be32(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }

#define A9_STORE_ALL() do { \
        ctx->gpr[5] = gpr_5; ctx->gpr[8] = gpr_8; ctx->gpr[11] = gpr_11; ctx->gpr[12] = gpr_12; ctx->gpr[13] = gpr_13; \
        ctx->gpr[14] = gpr_14; ctx->gpr[15] = gpr_15; ctx->gpr[16] = gpr_16; ctx->gpr[21] = gpr_21; ctx->gpr[24] = gpr_24; \
        ctx->gpr[26] = gpr_26; ctx->gpr[28] = gpr_28; ctx->gpr[29] = gpr_29; ctx->gpr[30] = gpr_30; ctx->gpr[33] = gpr_33; \
        ctx->gpr[35] = gpr_35; ctx->gpr[36] = gpr_36; ctx->gpr[37] = gpr_37; ctx->gpr[38] = gpr_38; ctx->gpr[44] = gpr_44; \
        ctx->gpr[53] = gpr_53; ctx->gpr[54] = gpr_54; ctx->gpr[55] = gpr_55; ctx->gpr[56] = gpr_56; ctx->gpr[57] = gpr_57; \
        ctx->gpr[58] = gpr_58; ctx->gpr[59] = gpr_59; ctx->gpr[60] = gpr_60; ctx->gpr[61] = gpr_61; ctx->gpr[62] = gpr_62; \
        ctx->gpr[63] = gpr_63; ctx->gpr[64] = gpr_64; ctx->gpr[65] = gpr_65; ctx->gpr[67] = gpr_67; ctx->gpr[68] = gpr_68; \
        ctx->gpr[69] = gpr_69; ctx->gpr[70] = gpr_70; ctx->gpr[71] = gpr_71; } while (0)

/* the last iteration (i = 255) and the tail of the lifted leaf, op for op, on the state after the 255 native samples. 1 / 2 = exit. */
static int a9_last_and_tail(spu_context* ctx)
{
    u128 gpr_5 = ctx->gpr[5], gpr_8 = ctx->gpr[8], gpr_11 = ctx->gpr[11], gpr_12 = ctx->gpr[12], gpr_13 = ctx->gpr[13];
    u128 gpr_14 = ctx->gpr[14], gpr_15 = ctx->gpr[15], gpr_16 = ctx->gpr[16], gpr_17 = ctx->gpr[17], gpr_18 = ctx->gpr[18];
    u128 gpr_19 = ctx->gpr[19], gpr_20 = ctx->gpr[20], gpr_21 = ctx->gpr[21], gpr_22 = ctx->gpr[22], gpr_23 = ctx->gpr[23];
    u128 gpr_24 = ctx->gpr[24], gpr_26 = ctx->gpr[26], gpr_28 = ctx->gpr[28], gpr_29 = ctx->gpr[29], gpr_30 = ctx->gpr[30];
    u128 gpr_33 = ctx->gpr[33], gpr_35 = ctx->gpr[35], gpr_36 = ctx->gpr[36], gpr_37 = ctx->gpr[37], gpr_38 = ctx->gpr[38];
    u128 gpr_44 = ctx->gpr[44], gpr_53 = ctx->gpr[53], gpr_54 = ctx->gpr[54], gpr_55 = ctx->gpr[55], gpr_56 = ctx->gpr[56];
    u128 gpr_57 = ctx->gpr[57], gpr_58 = ctx->gpr[58], gpr_59 = ctx->gpr[59], gpr_60 = ctx->gpr[60], gpr_61 = ctx->gpr[61];
    u128 gpr_62 = ctx->gpr[62], gpr_63 = ctx->gpr[63], gpr_64 = ctx->gpr[64], gpr_65 = ctx->gpr[65], gpr_67 = ctx->gpr[67];
    u128 gpr_68 = ctx->gpr[68], gpr_69 = ctx->gpr[69], gpr_70 = ctx->gpr[70], gpr_71 = ctx->gpr[71];
    for (int l = 0; l < 4; l++) {                                           /* the loop-carried quads after 255 iterations */
        gpr_11._u32[l] += 4u * A9_NS;
        gpr_12._u32[l] += A9_NS * gpr_21._u32[l];
    }
    gpr_26 = spu_a(gpr_17, gpr_12);
    gpr_12 = spu_a(gpr_12, gpr_21);
    gpr_54 = spu_ls_read128(ctx, gpr_11._u32[0] + gpr_13._u32[0]);
    gpr_33 = spu_and(gpr_26, gpr_19);
    gpr_56 = spu_cwx(gpr_11, gpr_13);
    gpr_24 = spu_rotmai(gpr_26, -14);
    gpr_68 = spu_rotmai(gpr_33, -2);
    gpr_71 = spu_rotmi(gpr_26, -8);
    gpr_28 = spu_shli(gpr_24, 4);
    gpr_70 = spu_sf(gpr_68, gpr_15);
    gpr_29 = spu_andi(gpr_71, 48);
    gpr_30 = spu_shli(gpr_70, 4);
    gpr_69 = spu_a(gpr_14, gpr_28);
    gpr_37 = spu_ls_read128(ctx, gpr_29._u32[0] + gpr_20._u32[0]);
    gpr_65 = spu_shli(gpr_68, 4);
    gpr_35 = spu_ls_read128(ctx, gpr_14._u32[0] + gpr_28._u32[0]);
    gpr_36 = spu_ls_read128(ctx, gpr_69._u32[0] + 0x10);
    gpr_67 = spu_ls_read128(ctx, gpr_30._u32[0] + gpr_16._u32[0]);
    gpr_38 = spu_ls_read128(ctx, gpr_69._u32[0] + 0x20);
    gpr_62 = spu_ls_read128(ctx, gpr_65._u32[0] + gpr_16._u32[0]);
    gpr_44 = spu_shufb(gpr_35, gpr_36, gpr_37);
    gpr_64 = spu_shufb(gpr_67, gpr_67, gpr_18);
    gpr_63 = spu_shufb(gpr_36, gpr_38, gpr_37);
    gpr_61 = spu_fm(gpr_63, gpr_64);
    gpr_59 = spu_fma(gpr_44, gpr_62, gpr_61);
    gpr_60 = spu_shlqbyi(gpr_59, 8);
    gpr_57 = spu_fa(gpr_59, gpr_60);
    gpr_58 = spu_shlqbyi(gpr_57, 4);
    gpr_55 = spu_fa(gpr_57, gpr_58);
    gpr_53 = spu_shufb(gpr_55, gpr_54, gpr_56);
    spu_ls_write128(ctx, gpr_11._u32[0] + gpr_13._u32[0], gpr_53);
    gpr_11 = spu_ai(gpr_11, 4);
    gpr_8 = spu_ceq(gpr_11, gpr_15);
    /* the 256th iteration ends the loop (r11 = r15 in word 0 by the constants guard) */
    gpr_12 = spu_shli(gpr_21, 8);
    gpr_15 = spu_a(gpr_17, gpr_12);
    gpr_13 = spu_rotmai(gpr_15, -12);
    ctx->gpr[3] = spu_shli(gpr_13, 2);
    gpr_12 = spu_a(gpr_14, ctx->gpr[3]);
    gpr_5 = spu_andi(gpr_12, 15);
    gpr_21 = spu_or(gpr_5, gpr_23);
    if (gpr_21._u32[0] != 0) { A9_STORE_ALL(); return 1; }
    gpr_16 = spu_ls_read128(ctx, gpr_14._u32[0] + ctx->gpr[3]._u32[0]);
    spu_ls_write128(ctx, gpr_22._u32[0] + 0x0, gpr_16);
    gpr_14 = spu_ls_read128(ctx, gpr_12._u32[0] + 0x10);
    spu_ls_write128(ctx, gpr_22._u32[0] + 0x10, gpr_14);
    A9_STORE_ALL();
    return 2;
}

int aud_try_90c4(spu_context* ctx)
{
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { A9_STAT(2); return 0; }
    if (__builtin_expect(ctx->gpr[11]._u32[0] != 0u || ctx->gpr[15]._u32[0] != 1024u || ctx->gpr[19]._u32[0] != 4095u, 0)) { A9_STAT(3); return 0; }

    /* r18: a lane permutation (word-aligned byte quartets from one operand: bytes b, b+1, b+2, b+3 with b < 32, b % 4 == 0) */
    int32_t pidx[4];
    for (int l = 0; l < 4; l++) {
        const uint32_t w = ctx->gpr[18]._u32[l], b = w >> 24;
        if (__builtin_expect(((w >> 16) & 0xFFu) != b + 1u || ((w >> 8) & 0xFFu) != b + 2u || (w & 0xFFu) != b + 3u || (b & 3u) || b >= 32u, 0)) {
            A9_STAT(4); return 0;
        }
        pidx[l] = (int32_t)((b >> 2) & 3u);
    }
    uint8_t* const ls = ctx->ls;
    /* the four control quads at r20 + 16 k: the windows k .. k+3 of the concatenated floats (bytes 4k .. 4k+15) */
    const uint32_t r20 = ctx->gpr[20]._u32[0];
    uint32_t clo = 0xFFFFFFFFu, chi = 0;
    for (uint32_t k = 0; k < 4; k++) {
        const uint32_t ca = (r20 + 16u * k) & SPU_LS_MASK & ~15u;
        uint8_t want[16];
        for (uint32_t j = 0; j < 16; j++) want[j] = (uint8_t)(4u * k + j);
        if (__builtin_expect(memcmp(ls + ca, want, 16) != 0, 0)) { A9_STAT(4); return 0; }
        if (ca < clo) clo = ca;
        if (ca + 16u > chi) chi = ca + 16u;
    }
    /* the table: 1025 quads from r16 (aligned down), no wrap */
    const uint32_t tbl = ctx->gpr[16]._u32[0] & SPU_LS_MASK & ~15u;
    if (__builtin_expect(tbl + 16u * 1025u > (uint32_t)SPU_LS_SIZE, 0)) { A9_STAT(5); return 0; }
    /* the output: 255 words from r13 (word aligned down), no wrap */
    const uint32_t ob = ctx->gpr[13]._u32[0] & SPU_LS_MASK & ~3u;
    if (__builtin_expect(ob + 4u * A9_NS > (uint32_t)SPU_LS_SIZE, 0)) { A9_STAT(5); return 0; }
    const uint32_t olo = ob & ~15u, ohi = ((ob + 4u * (A9_NS - 1u)) & ~15u) + 16u;
    for (uint32_t pg = olo >> SPU_CODE_PAGE_SHIFT, pe = (ohi - 1u) >> SPU_CODE_PAGE_SHIFT; pg <= pe; pg++)
        if (__builtin_expect((ctx->resident_code_pages[pg >> 6] >> (pg & 63)) & 1u, 0)) { A9_STAT(7); return 0; }
    /* the output meets neither the table nor the control quads */
    if (__builtin_expect(!(ohi <= tbl || olo >= tbl + 16u * 1025u) || !(ohi <= clo || olo >= chi), 0)) { A9_STAT(6); return 0; }

    uint32_t out[A9_NS];
    const uint32_t r14 = ctx->gpr[14]._u32[0], step = ctx->gpr[21]._u32[0];
    uint32_t p = ctx->gpr[17]._u32[0] + ctx->gpr[12]._u32[0];
    uint32_t amin = 0xFFFFFFFFu, amax = 0, bad = 0;
    const __m256i bsw = _mm256_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const __m128i absm = _mm_set1_epi32(0x7FFFFFFF);
    const __m256i absm2 = _mm256_set1_epi32(0x7FFFFFFF);
    const __m128i pv = _mm_setr_epi32(pidx[0], pidx[1], pidx[2], pidx[3]);
    const __m128 zero = _mm_setzero_ps();
    __m256i inacc1 = _mm256_setzero_si256(), inacc2 = _mm256_setzero_si256();
    __m128i resacc = _mm_setzero_si128();
    const uint8_t* const tp = ls + tbl;
    for (uint32_t i = 0; i < A9_NS; i++, p += step) {
        const uint32_t f = (p & 4095u) >> 2;
        const uint32_t n = (uint32_t)((int32_t)p >> 14);
        uint32_t a = (r14 + (n << 4)) & SPU_LS_MASK & ~15u;
        bad |= (uint32_t)(a > A9_LIM);
        a = a > A9_LIM ? A9_LIM : a;
        amin = a < amin ? a : amin;
        amax = a > amax ? a : amax;
        const uint32_t k = (p >> 12) & 3u;
        const __m256i D = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(ls + a + 4u * k)), bsw);        /* r44 | r63 */
        const __m256i T = _mm256_shuffle_epi8(_mm256_inserti128_si256(
                              _mm256_castsi128_si256(_mm_loadu_si128((const __m128i*)(tp + 16u * f))),             /* r62 */
                              _mm_loadu_si128((const __m128i*)(tp + 16u * (1024u - f))), 1), bsw);                  /* r67 */
        inacc1 = _mm256_max_epu32(inacc1, _mm256_and_si256(D, absm2));
        inacc2 = _mm256_max_epu32(inacc2, _mm256_and_si256(T, absm2));
        const __m128 Dlo = _mm_castsi128_ps(_mm256_castsi256_si128(D)), Dhi = _mm_castsi128_ps(_mm256_extracti128_si256(D, 1));
        const __m128 Tf = _mm_castsi128_ps(_mm256_castsi256_si128(T));
        const __m128 Tr = _mm_permutevar_ps(_mm_castsi128_ps(_mm256_extracti128_si256(T, 1)), pv);                 /* r64 */
        const __m128 m = _mm_mul_ps(Dhi, Tr);                                                                       /* r61 */
        const __m128 z = _mm_fmadd_ps(Dlo, Tf, m);                                                                  /* r59 */
        const __m128 s = _mm_add_ps(z, _mm_movehl_ps(zero, z));                                                     /* r57: z0+z2, z1+z3 */
        const __m128 r = _mm_add_ss(s, _mm_shuffle_ps(s, s, 0x55));                                                /* r55 word 0 */
        const __m128i mx = _mm_max_epu32(_mm_max_epu32(_mm_and_si128(_mm_castps_si128(m), absm), _mm_and_si128(_mm_castps_si128(z), absm)),
                                         _mm_max_epu32(_mm_and_si128(_mm_castps_si128(s), absm), _mm_and_si128(_mm_castps_si128(r), absm)));
        resacc = _mm_max_epu32(resacc, mx);
        const uint32_t y = (uint32_t)_mm_cvtsi128_si32(_mm_castps_si128(r));
        out[i] = (y & 0x7FFFFFFFu) ? y : 0u;
    }
    if (__builtin_expect(bad, 0)) { A9_STAT(5); return 0; }
    /* the data windows (3 quads from each start) must not meet the output */
    if (__builtin_expect(!(ohi <= amin || olo >= amax + 48u), 0)) { A9_STAT(6); return 0; }
    /* value range: every input float and every computed value below FLT_MAX in magnitude */
    {
        const __m256i lim = _mm256_set1_epi32(0x7F7FFFFE), flip = _mm256_set1_epi32((int)0x80000000u);
        __m256i all = _mm256_max_epu32(inacc1, inacc2);
        all = _mm256_max_epu32(all, _mm256_inserti128_si256(_mm256_castsi128_si256(resacc), resacc, 1));
        if (__builtin_expect(!_mm256_testz_si256(_mm256_cmpgt_epi32(_mm256_xor_si256(all, flip), _mm256_xor_si256(lim, flip)),
                                                 _mm256_set1_epi32(-1)), 0)) { A9_STAT(8); return 0; }
    }
    uint8_t* const o = ls + ob;
    for (uint32_t i = 0; i < A9_NS; i++) a9_st_be32(o + 4u * i, out[i]);
    const int e = a9_last_and_tail(ctx);
    A9_STAT(e == 1 ? 0 : 1);
    return e;
}

#else
int aud_try_90c4(spu_context* ctx) { (void)ctx; A9_STAT(2); return 0; }
#endif

static int s_aud90c4_env = -1;
static unsigned long long s_aud90c4_calls, s_aud90c4_next = 4096;

/* the hook's entry: the switch, the call, now and then a line. 0 = run the lifted leaf, 1 = go on at 0xA058, 2 = at 0x9180 */
int gt6_native_aud90c4(spu_context* ctx)
{
    int e = s_aud90c4_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUD90C4");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_aud90c4_env = e;
        fprintf(stderr, "[aud90c4] the engine-sound resampler (socisynth 0x90C4) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUD90C4=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_90c4(ctx);
    if (__builtin_expect(++s_aud90c4_calls >= s_aud90c4_next, 0)) {
        s_aud90c4_next = s_aud90c4_calls + (1ull << 20);
        fprintf(stderr, "[aud90c4] %llu calls: %llu native (exit A058 %llu, 9180 %llu); the lifted leaf for mode / gates %llu, loop constants %llu, "
                        "r18 / control table %llu, address range %llu, output meets input %llu, code page %llu, value range %llu\n",
                s_aud90c4_calls, g_aud90c4_stat[0] + g_aud90c4_stat[1], g_aud90c4_stat[0], g_aud90c4_stat[1], g_aud90c4_stat[2],
                g_aud90c4_stat[3], g_aud90c4_stat[4], g_aud90c4_stat[5], g_aud90c4_stat[6], g_aud90c4_stat[7], g_aud90c4_stat[8]);
    }
    return done;
}
