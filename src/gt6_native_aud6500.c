/* gt6_native_aud6500.c - [GT6 0205] the engine-sound synthesiser's voice decode (SGX audio module socisynth, load 0x04C00, leaf
 * LS 0x6500, the first half of the loop 0x6500 -> 0x6A80 -> 0x6500 / 0x6BE0; its second half is [GT6 0204] gt6_native_aud6a80.c)
 * as native code. The game's sound is mixed by ONE SPU host thread that runs out of time on 6-core CPUs without AVX-512.
 *
 * What the leaf is: the start of an ADPCM-like block decode. A 16-byte block at LS r66 (byte 0 = filter << 4 | shift, byte 1 =
 * flags, bytes 2..15 = 28 signed 4-bit samples, low nibble first) becomes 28 floats at LS r62 (112 bytes). This leaf
 *   1. unpacks the nibbles with roti / shli / rotma and csflt (scale 2^-31, so sample = nibble * 2^(-3 - shift), exact),
 *      loads the filter row r58 = LS[r70 + 16 * filter] and its lane-swapped copy r16 = shufb(r58, r58, LS[0xD8A0]);
 *   2. runs the recursion for samples 0..20 (21 stages), per stage with the state quad Q (lanes 0 and 1 = the two previous
 *      outputs; r10 at the start) and the coefficient quad C (r58 for even stages, r16 for odd ones):
 *          P = fm(Q, C); t = fa(fa(in, P.l0), P.l1); y = max(min(t, 1.0), -1.0)        [fcgt / selb against r63, r64]
 *          even stage: Q.l1 = y (r69), odd stage: Q.l0 = y (r68);  y_k goes into the word at r62 + 4 k (read-modify-write)
 *      samples 0..19 are stored; sample 20's word is only merged into the quad at r62 + 0x50 (that quad stays in r43 and is stored
 *      by 0x6A80);
 *   3. leaves the seven stage inputs of 0x6A80 (lane 3 of the decoded vectors) rotated into r57 r56 r30 r15 r12 r91 r92, the
 *      stored-offset constants r55 r31 r71 r80 r35 r88, the cwd patterns r60 r59 r33 r86, r66 += r65, r67 -= 1, and goes to 0x6A80.
 * Stage k takes its input from the decoded vectors (V = csflt results): k 0..3 lane 0 of r11 r12 r13 r14; 4..7 lane 1 of
 * r55 r19 r80 r7; 8..11 lane 1 of r11..r14; 12..15 lane 2 of r55 r19 r80 r7; 16..19 lane 2 of r11..r14; 20 lane 3 of r55.
 *
 * Live-out of the leaf (scratch/aud_v/liveloop.py, register liveness over the loop): of the registers the leaf writes
 * r4 r12 r15 r16 r30 r31 r33 r35 r43 r55 r56 r57 r58 r59 r60 r66 r67 r71 r80 r86 r88 r91 r92 are read afterwards; the others
 * (r2 r3 r5-r11 r13 r14 r17-r29 ...) are redefined before they are read by 0x6A80 and by the later iterations.
 *
 * aud_try_6500(ctx) returns 1 when it did the call (LS and the live registers committed exactly as the lifted leaf leaves
 * them; the lifted code goes on at 0x6A80) and 0 when a guard failed or a value left the plain single range (LS and registers
 * untouched: the lifted leaf runs). Exactness: the unpacking runs through the SAME spu_* helpers as the lifted code; only the
 * recursion is scalar. Its argument is the one of gt6_native_aud6a80.c: the host scalar ops in the SPU float mode (MXCSR RZ +
 * FTZ + DAZ) equal the SPU ops for every result below FLT_MAX in magnitude; each product and sum is checked (largest |bits| <
 * 0x7F7FFFFF) and anything else declines; the stage inputs are csflt of 4-bit values (+0 or normal, never -0), a stored y has
 * its -0 (a flushed denormal sum) cleared, the min / max clamp equals fcgt + selb for finite t. Guards (decline): SPU float
 * mode, LS diagnostics armed, r63 / r64 not +-1.0, r68 / r69 not the word-0 / word-1 insert patterns, a resident code page under
 * a quad written.
 *
 * The call sits at the top of the leaf's dispatcher in spu_audio/gt6_socisynth_04c00/spu_recomp.c (generated; put back by
 * tools/native_aud6500_hook.py after a new lift). On by default; GT6_NATIVE_AUD6500=0 off. The first line "[aud6500]" after
 * 4,096 calls and then every 2^20 calls gives how many calls ran native and why the others did not. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native, 1 mode / gates, 2 constants, 3 code page, 4 range (one thread: plain) */
unsigned long long g_aud6500_stat[8];
#define AUD_STAT(i) (g_aud6500_stat[i]++)

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && !defined(SPU_SCALAR_HELPERS)

static inline void aud_st_be32(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static inline int aud_page_watched(const spu_context* ctx, uint32_t lsa)
{
    const uint32_t pg = lsa >> SPU_CODE_PAGE_SHIFT;                     /* a 16-byte aligned quad never crosses a page */
    return (ctx->resident_code_pages[pg >> 6] >> (pg & 63)) & 1u;
}
static inline __m128 aud_f(uint32_t bits) { return _mm_castsi128_ps(_mm_cvtsi32_si128((int)bits)); }
/* a stored y: the host keeps the sign of a flushed denormal sum (-0), the SPU's only zero is +0 */
static inline uint32_t aud_b(__m128 x) { const uint32_t b = (uint32_t)_mm_cvtsi128_si32(_mm_castps_si128(x)); return b == 0x80000000u ? 0u : b; }
static inline int aud_eq4(u128 a, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    return a._u32[0] == w0 && a._u32[1] == w1 && a._u32[2] == w2 && a._u32[3] == w3;
}

int aud_try_6500(spu_context* ctx)
{
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { AUD_STAT(1); return 0; }
    const u128* g = ctx->gpr;
    if (__builtin_expect(g[63]._u32[0] != 0x3F800000u || g[64]._u32[0] != 0xBF800000u ||
                         !aud_eq4(g[68], 0x00010203u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu) ||
                         !aud_eq4(g[69], 0x10111213u, 0x00010203u, 0x18191A1Bu, 0x1C1D1E1Fu), 0)) { AUD_STAT(2); return 0; }
    const uint32_t r62 = g[62]._u32[0];
    /* the quads the twenty stores touch (the read-modify-writes of the lifted leaf), each checked once */
    uint32_t wa[20];
    {
        uint32_t last = 0xFFFFFFFFu;
        for (int k = 0; k < 20; k++) {
            wa[k] = (r62 + 4u * (uint32_t)k) & SPU_LS_MASK & ~3u;
            const uint32_t q = wa[k] & ~0xFu;
            if (q != last) { last = q; if (__builtin_expect(aud_page_watched(ctx, q), 0)) { AUD_STAT(3); return 0; } }
        }
    }

    /* the unpacking: the lifted ops, through the same helpers */
    const u128 H = spu_ls_read128(ctx, g[66]._u32[0] + 0x0);
    const u128 r47 = spu_roti(H, 24), r28 = spu_roti(H, 20), r27 = spu_roti(H, 32), r42 = spu_roti(H, 28);
    const u128 r53 = spu_roti(H, 8), r50 = spu_roti(H, 4), r39 = spu_roti(H, 16), r92 = spu_roti(H, 12);
    const u128 r6 = spu_rotqbyi(H, 13);
    const u128 r3 = spu_andi(r6, 255), r8 = spu_andi(r6, 15);
    const u128 r32 = spu_rothmi(r3, -4), r34 = spu_sfhi(r8, 0);
    const u128 r73 = spu_andi(r34, 255), r41 = spu_andi(r32, 255);
    const u128 r36 = spu_shufb(r73, r73, spu_ila(0x10203));
    const u128 idx = spu_shli(r41, 4);
    const u128 r58 = spu_ls_read128(ctx, idx._u32[0] + g[70]._u32[0]);
    const u128 r16 = spu_shufb(r58, r58, spu_ls_read128(ctx, 0xD8A0));
    const u128 r11 = spu_csflt(spu_rotma(spu_shli(r47, 28), r36), 124);
    const u128 r12 = spu_csflt(spu_rotma(spu_shli(r28, 28), r36), 124);
    const u128 r13 = spu_csflt(spu_rotma(spu_shli(r27, 28), r36), 124);
    const u128 r14 = spu_csflt(spu_rotma(spu_shli(r42, 28), r36), 124);
    const u128 r55 = spu_csflt(spu_rotma(spu_shli(r53, 28), r36), 124);
    const u128 r19 = spu_csflt(spu_rotma(spu_shli(r50, 28), r36), 124);
    const u128 r80 = spu_csflt(spu_rotma(spu_shli(r39, 28), r36), 124);
    const u128 r7 = spu_csflt(spu_rotma(spu_shli(r92, 28), r36), 124);

    /* the 21 stage inputs (lane words of the decoded vectors) */
    uint32_t inw[21];
    {
        const u128* A[4] = { &r11, &r12, &r13, &r14 };
        const u128* B[4] = { &r55, &r19, &r80, &r7 };
        for (int j = 0; j < 4; j++) {
            inw[j] = A[j]->_u32[0];
            inw[4 + j] = B[j]->_u32[1];  inw[8 + j] = A[j]->_u32[1];
            inw[12 + j] = B[j]->_u32[2]; inw[16 + j] = A[j]->_u32[2];
        }
        inw[20] = r55._u32[3];
    }

    /* the recursion, scalar lane 0 / lane 1 chain, speculating */
    const __m128 one = aud_f(0x3F800000u), mone = aud_f(0xBF800000u);
    const __m128i absm = _mm_set1_epi32(0x7FFFFFFF);
    const __m128 c58a = aud_f(r58._u32[0]), c58b = aud_f(r58._u32[1]), c16a = aud_f(r16._u32[0]), c16b = aud_f(r16._u32[1]);
    __m128i acc = _mm_setzero_si128();
    __m128 s0 = aud_f(g[10]._u32[0]), s1 = aud_f(g[10]._u32[1]);
    uint32_t y[21];
#define AUD_MAXABS(x) (acc = _mm_max_epu32(acc, _mm_and_si128(_mm_castps_si128(x), absm)))
#define AUD_STAGE(k, ca, cb) do {                                                         \
        const __m128 p0_ = _mm_mul_ss(s0, (ca)), p1_ = _mm_mul_ss(s1, (cb));              \
        const __m128 a_ = _mm_add_ss(aud_f(inw[k]), p0_), t_ = _mm_add_ss(a_, p1_);       \
        AUD_MAXABS(p0_); AUD_MAXABS(p1_); AUD_MAXABS(a_); AUD_MAXABS(t_);                 \
        const __m128 y_ = _mm_max_ss(_mm_min_ss(t_, one), mone);                          \
        y[k] = aud_b(y_);                                                                 \
        if ((k) & 1) s0 = y_; else s1 = y_;                                               \
    } while (0)
    AUD_STAGE(0, c58a, c58b);  AUD_STAGE(1, c16a, c16b);  AUD_STAGE(2, c58a, c58b);  AUD_STAGE(3, c16a, c16b);
    AUD_STAGE(4, c58a, c58b);  AUD_STAGE(5, c16a, c16b);  AUD_STAGE(6, c58a, c58b);  AUD_STAGE(7, c16a, c16b);
    AUD_STAGE(8, c58a, c58b);  AUD_STAGE(9, c16a, c16b);  AUD_STAGE(10, c58a, c58b); AUD_STAGE(11, c16a, c16b);
    AUD_STAGE(12, c58a, c58b); AUD_STAGE(13, c16a, c16b); AUD_STAGE(14, c58a, c58b); AUD_STAGE(15, c16a, c16b);
    AUD_STAGE(16, c58a, c58b); AUD_STAGE(17, c16a, c16b); AUD_STAGE(18, c58a, c58b); AUD_STAGE(19, c16a, c16b);
    AUD_STAGE(20, c58a, c58b);
#undef AUD_STAGE
#undef AUD_MAXABS
    {   /* the largest magnitude of any product / sum: the plain single range only */
        __m128i m = _mm_max_epu32(acc, _mm_shuffle_epi32(acc, 0x4E));
        m = _mm_max_epu32(m, _mm_shuffle_epi32(m, 0xB1));
        if (__builtin_expect((uint32_t)_mm_cvtsi128_si32(m) >= 0x7F7FFFFFu, 0)) { AUD_STAT(4); return 0; }
    }

    /* commit: the twenty words in order, then the quad at r62 + 0x50 with the word of stage 20 merged (the lifted read-modify-writes) */
    uint8_t* const ls = ctx->ls;
    for (int k = 0; k < 20; k++) aud_st_be32(ls + wa[k], y[k]);
    u128 r43 = spu_ls_read128(ctx, r62 + 0x50u);
    r43._u32[((r62 + 0x50u) >> 2) & 3u] = y[20];
    u128 r4; r4._u32[0] = y[19]; r4._u32[1] = y[20]; r4._u32[2] = g[10]._u32[2]; r4._u32[3] = g[10]._u32[3];
    /* the other registers live at 0x6A80 / the next iteration, as the lifted ops leave them */
    ctx->gpr[4] = r4;
    ctx->gpr[43] = r43;
    ctx->gpr[16] = r16;
    ctx->gpr[58] = r58;
    ctx->gpr[57] = spu_rotqbyi(r19, 12);
    ctx->gpr[56] = spu_rotqbyi(r80, 12);
    ctx->gpr[30] = spu_rotqbyi(r7, 12);
    ctx->gpr[15] = spu_rotqbyi(r11, 12);
    ctx->gpr[12] = spu_rotqbyi(r12, 12);
    ctx->gpr[91] = spu_rotqbyi(r13, 12);
    ctx->gpr[92] = spu_rotqbyi(r14, 12);
    ctx->gpr[55] = spu_il(84);
    ctx->gpr[31] = spu_il(88);
    ctx->gpr[71] = spu_il(92);
    ctx->gpr[80] = spu_il(100);
    ctx->gpr[35] = spu_il(104);
    ctx->gpr[88] = spu_il(108);
    ctx->gpr[60] = spu_cwd(g[62], 0);
    ctx->gpr[59] = spu_cwd(g[62], 4);
    ctx->gpr[33] = spu_cwd(g[62], 8);
    ctx->gpr[86] = spu_cwd(g[62], 12);
    ctx->gpr[66] = spu_a(g[66], g[65]);
    ctx->gpr[67] = spu_ai(g[67], -1);
    AUD_STAT(0);
    return 1;
}

#else
int aud_try_6500(spu_context* ctx) { (void)ctx; AUD_STAT(1); return 0; }
#endif

static int s_aud6500_env = -1;
static unsigned long long s_aud6500_calls, s_aud6500_next = 4096;

/* the hook's entry: the switch, the call, now and then a line. 0 = run the lifted leaf, 1 = go on at 0x6A80 */
int gt6_native_aud6500(spu_context* ctx)
{
    int e = s_aud6500_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUD6500");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_aud6500_env = e;
        fprintf(stderr, "[aud6500] the engine-sound voice decode (socisynth 0x6500) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUD6500=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_6500(ctx);
    if (__builtin_expect(++s_aud6500_calls >= s_aud6500_next, 0)) {
        s_aud6500_next = s_aud6500_calls + (1ull << 20);
        fprintf(stderr, "[aud6500] %llu calls: %llu native; the lifted leaf for mode / gates %llu, constants %llu, code page %llu, range %llu\n",
                s_aud6500_calls, g_aud6500_stat[0], g_aud6500_stat[1], g_aud6500_stat[2], g_aud6500_stat[3], g_aud6500_stat[4]);
    }
    return done;
}
