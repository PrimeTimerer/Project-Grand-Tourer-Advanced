/* gt6_native_aud6a80.c - [GT6 0204] the engine-sound synthesiser's voice-decode output stage (SGX audio module socisynth,
 * load 0x04C00, leaf LS 0x6A80, the second half of the loop 0x6500 -> 0x6A80 -> 0x6500 / 0x6BE0) as native code. Fifth audio
 * leaf after 0x9318 / 0x12DC0 / 0xB468 / 0x9878 / 0x19CE4; the game's sound is mixed by ONE SPU host thread that runs out of time
 * on 6-core CPUs without AVX-512.
 *
 * What the leaf is: the tail of an ADPCM-like block decode (28 samples = 112 bytes per call of 0x6500 + 0x6A80). Samples 0..20
 * are finished by 0x6500; this leaf finishes the recursion for samples 21..27 (seven stages) and stores them. Per stage, with
 * the state quad Q (lanes 0 and 1 hold the two previous outputs) and a coefficient quad C (r16 or r58, alternating):
 *     P = fm(Q, C); t = fa(fa(in, P.l0), P.l1); y = max(min(t, 1.0), -1.0)   [fcgt / selb against r63 = 1.0, r64 = -1.0]
 *     Q = shufb(y, Q, r68 | r69)       [r68 replaces lane 0, r69 replaces lane 1, so they alternate]
 *     the word y is inserted (read-modify-write of the quad) into the LS at r62 + off, off = r55 r31 r71 0x60 r80 r35 r88
 * with the stage inputs in = lane 0 of r57 r56 r30 r15 r12 r91 r92 and the coefficient quads r16 r58 r16 r58 r16 r58 r16.
 * Before the stages the pending quad r43 (the end of 0x6500's last read-modify-write) goes whole to the LS at r62 + 0x50; after
 * them r62 += 112 and the leaf goes to 0x6500 when r67 != 0, else to 0x6BE0.
 * Only lanes 0 and 1 of Q and C and lane 0 of the inputs ever reach a result: the rest of every quad is dead (garbage lanes that
 * the lifted code paid exact fix-ups on). Live-out of the leaf (scratch/aud_v/liveloop.py: register liveness over the loop
 * 0x6500 -> 0x6A80 with the exits 0x6500 and 0x6BE0): of the registers the leaf writes only r10 (the new state quad
 * [y6, y5, Q0.l2, Q0.l3]) and r62 (+= 112, all four lanes). All the temporaries are redefined before they are read by both
 * successors.
 *
 * aud_try_6a80(ctx) returns 1 / 2 when it did the call (LS and r10 / r62 committed exactly as the lifted leaf leaves them;
 * the lifted code goes on at 0x6500 / 0x6BE0) and 0 when a guard failed or a value left the plain single range (LS and
 * registers untouched: the lifted leaf runs). Exactness: speculate into locals, the same fm / fa / clamp sequence, the host
 * scalar ops in the SPU float mode (MXCSR round toward zero + flush + DAZ) equal the SPU ops for every result below FLT_MAX in
 * magnitude; every product and sum is checked (largest |bits| < 0x7F7FFFFF) and anything else (extended range, overflow, NaN
 * of a host Inf) declines. A -0 or denormal input of a sum is cleared first (the SPU has only +0 and no denormals; the host's DAZ keeps the sign), every other zero the host makes is +0
 * already or harmless: a -0 product only meets a clean +0 / nonzero partner, a sum of two zeros or an exact cancellation is
 * +0 under round toward zero, and a sum that flushes a denormal can be -0 on the host: every stored y is cleared (an intermediate
 * -0 sum only ever meets another zero or a nonzero addend, so it changes no other bit). The clamp min / max equal fcgt + selb for any finite t. Guards (decline): SPU float mode, LS
 * diagnostics armed, the constants r63 / r64 (+-1.0), r68 / r69 (word insert patterns), r59 / r33 / r86 / r60 (the cwd patterns
 * of r62 + 4, 8, 12, 0) and the offset registers r55 r31 r71 r80 r35 r88 (84 88 92 100 104 108) not as the caller sets them,
 * a resident code page under any quad written.
 *
 * The call sits at the top of the leaf's dispatcher in spu_audio/gt6_socisynth_04c00/spu_recomp.c (generated; put back by
 * tools/native_aud6a80_hook.py after a new lift). On by default; GT6_NATIVE_AUD6A80=0 off. The first line "[aud6a80]" after
 * 4,096 calls and then every 2^20 calls gives how many calls ran native and why the others did not. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native (exit 0x6500), 1 mode / gates, 2 constants, 3 code page, 4 range, 5 native (exit 0x6BE0) (one thread: plain) */
unsigned long long g_aud6a80_stat[8];
#define AUD_STAT(i) (g_aud6a80_stat[i]++)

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
static inline uint32_t aud_clean(uint32_t bits) { return (bits & 0x7F800000u) == 0u ? 0u : bits; }   /* the SPU has no -0, no denormal */
static inline int aud_eq4(u128 a, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    return a._u32[0] == w0 && a._u32[1] == w1 && a._u32[2] == w2 && a._u32[3] == w3;
}

int aud_try_6a80(spu_context* ctx)
{
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { AUD_STAT(1); return 0; }
    const u128* g = ctx->gpr;
    const uint32_t r62 = g[62]._u32[0];
    if (__builtin_expect(g[63]._u32[0] != 0x3F800000u || g[64]._u32[0] != 0xBF800000u ||
                         !aud_eq4(g[68], 0x00010203u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu) ||
                         !aud_eq4(g[69], 0x10111213u, 0x00010203u, 0x18191A1Bu, 0x1C1D1E1Fu) ||
                         g[55]._u32[0] != 84u || g[31]._u32[0] != 88u || g[71]._u32[0] != 92u ||
                         g[80]._u32[0] != 100u || g[35]._u32[0] != 104u || g[88]._u32[0] != 108u, 0)) { AUD_STAT(2); return 0; }
    {   /* r60 r59 r33 r86 = cwd(r62, 0 / 4 / 8 / 12): insert the word at ((r62 + off) >> 2) & 3 of the quad at (r62 + off) & ~15 */
        const u128 c0 = spu_cwd(g[62], 0), c1 = spu_cwd(g[62], 4), c2 = spu_cwd(g[62], 8), c3 = spu_cwd(g[62], 12);
        if (__builtin_expect(memcmp(&g[60], &c0, 16) | memcmp(&g[59], &c1, 16) | memcmp(&g[33], &c2, 16) | memcmp(&g[86], &c3, 16), 0)) {
            AUD_STAT(2); return 0;
        }
    }
    static const uint8_t k_off[7] = { 84, 88, 92, 96, 100, 104, 108 };
    uint32_t qa[8], wi[7];
    qa[0] = (r62 + 0x50u) & SPU_LS_MASK & ~0xFu;
    for (int k = 0; k < 7; k++) { const uint32_t a = r62 + k_off[k]; qa[k + 1] = a & SPU_LS_MASK & ~0xFu; wi[k] = (a >> 2) & 3u; }
    for (int k = 0; k < 8; k++)
        if (__builtin_expect(aud_page_watched(ctx, qa[k]), 0)) { AUD_STAT(3); return 0; }

    /* the seven stages: scalar lane 0 / lane 1 chain, speculating */
    const __m128 one = aud_f(0x3F800000u), mone = aud_f(0xBF800000u);
    const __m128i absm = _mm_set1_epi32(0x7FFFFFFF);
    const u128 q0 = g[4];
    const __m128 c16a = aud_f(g[16]._u32[0]), c16b = aud_f(g[16]._u32[1]), c58a = aud_f(g[58]._u32[0]), c58b = aud_f(g[58]._u32[1]);
    const __m128 in0 = aud_f(aud_clean(g[57]._u32[0])), in1 = aud_f(aud_clean(g[56]._u32[0])), in2 = aud_f(aud_clean(g[30]._u32[0])),
                 in3 = aud_f(aud_clean(g[15]._u32[0])), in4 = aud_f(aud_clean(g[12]._u32[0])), in5 = aud_f(aud_clean(g[91]._u32[0])),
                 in6 = aud_f(aud_clean(g[92]._u32[0]));
    __m128i acc = _mm_setzero_si128();
#define AUD_MAXABS(x) (acc = _mm_max_epu32(acc, _mm_and_si128(_mm_castps_si128(x), absm)))
#define AUD_STAGE(y, p, q, c0, c1, in) do {                                               \
        const __m128 p0_ = _mm_mul_ss((p), (c0)), p1_ = _mm_mul_ss((q), (c1));            \
        const __m128 s_ = _mm_add_ss((in), p0_), t_ = _mm_add_ss(s_, p1_);                \
        AUD_MAXABS(p0_); AUD_MAXABS(p1_); AUD_MAXABS(s_); AUD_MAXABS(t_);                 \
        (y) = _mm_max_ss(_mm_min_ss(t_, one), mone);                                      \
    } while (0)
    __m128 s0 = aud_f(q0._u32[0]), s1 = aud_f(q0._u32[1]);
    __m128 yA, yB, yC, yD, yE, yF, yG;
    AUD_STAGE(yA, s0, s1, c16a, c16b, in0);     /* Q = [a0 a1]      r16, then lane 0 := y */
    s0 = yA;
    AUD_STAGE(yB, s0, s1, c58a, c58b, in1);     /* Q = [yA a1]      r58, then lane 1 := y */
    s1 = yB;
    AUD_STAGE(yC, s0, s1, c16a, c16b, in2);     /* Q = [yA yB]      r16, lane 0 */
    s0 = yC;
    AUD_STAGE(yD, s0, s1, c58a, c58b, in3);     /* Q = [yC yB]      r58, lane 1 */
    s1 = yD;
    AUD_STAGE(yE, s0, s1, c16a, c16b, in4);     /* Q = [yC yD]      r16, lane 0 */
    s0 = yE;
    AUD_STAGE(yF, s0, s1, c58a, c58b, in5);     /* Q = [yE yD]      r58, lane 1 */
    s1 = yF;
    AUD_STAGE(yG, s0, s1, c16a, c16b, in6);     /* Q = [yE yF]      r16, lane 0 */
#undef AUD_STAGE
#undef AUD_MAXABS
    {   /* the largest magnitude of any product / sum: the plain single range only */
        __m128i m = _mm_max_epu32(acc, _mm_shuffle_epi32(acc, 0x4E));
        m = _mm_max_epu32(m, _mm_shuffle_epi32(m, 0xB1));
        if (__builtin_expect((uint32_t)_mm_cvtsi128_si32(m) >= 0x7F7FFFFFu, 0)) { AUD_STAT(4); return 0; }
    }
    /* commit: the pending quad r43, then the seven words in order (the lifted read-modify-writes, same quads, same order) */
    uint8_t* const ls = ctx->ls;
    for (int l = 0; l < 4; l++) aud_st_be32(ls + qa[0] + 4u * (unsigned)l, g[43]._u32[l]);
    const uint32_t y[7] = { aud_b(yA), aud_b(yB), aud_b(yC), aud_b(yD), aud_b(yE), aud_b(yF), aud_b(yG) };
    for (int k = 0; k < 7; k++) aud_st_be32(ls + qa[k + 1] + 4u * wi[k], y[k]);
    /* registers live at the exits: r10 = [yG, yF, Q0.l2, Q0.l3], r62 += 112 (whole quad as spu_ai) */
    u128 r10; r10._u32[0] = y[6]; r10._u32[1] = y[5]; r10._u32[2] = q0._u32[2]; r10._u32[3] = q0._u32[3];
    ctx->gpr[10] = r10;
    for (int l = 0; l < 4; l++) ctx->gpr[62]._u32[l] += 112u;
    if (g[67]._u32[0] != 0) { AUD_STAT(0); return 1; }
    AUD_STAT(5);
    return 2;
}

#else
int aud_try_6a80(spu_context* ctx) { (void)ctx; AUD_STAT(1); return 0; }
#endif

static int s_aud6a80_env = -1;
static unsigned long long s_aud6a80_calls, s_aud6a80_next = 4096;

/* the hook's entry: the switch, the call, now and then a line. 0 = run the lifted leaf, 1 = go on at 0x6500, 2 = go on at 0x6BE0 */
int gt6_native_aud6a80(spu_context* ctx)
{
    int e = s_aud6a80_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUD6A80");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_aud6a80_env = e;
        fprintf(stderr, "[aud6a80] the engine-sound voice-decode output stage (socisynth 0x6A80) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUD6A80=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_6a80(ctx);
    if (__builtin_expect(++s_aud6a80_calls >= s_aud6a80_next, 0)) {
        s_aud6a80_next = s_aud6a80_calls + (1ull << 20);
        fprintf(stderr, "[aud6a80] %llu calls: %llu native (exit 0x6500) + %llu native (exit 0x6BE0); the lifted leaf for mode / gates "
                        "%llu, constants %llu, code page %llu, range %llu\n",
                s_aud6a80_calls, g_aud6a80_stat[0], g_aud6a80_stat[5], g_aud6a80_stat[1], g_aud6a80_stat[2], g_aud6a80_stat[3],
                g_aud6a80_stat[4]);
    }
    return done;
}
