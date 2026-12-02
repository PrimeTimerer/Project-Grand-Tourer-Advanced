/* gt6_native_audeq5670.c - [GT6 0203] the equaliser module's block loop (SGX audio module socepdideq, loop LS 0x5670 in the
 * 04c00 image, 0x1CE70 in its twin 1c400 - the same code loaded 0x18000 higher) as native code. The sound of the whole game is
 * mixed by ONE SPU host thread that runs out of time on 6-core CPUs without AVX-512 (sound stutter); this module took about
 * 10 ms of that thread in slow race frames, the second heaviest after the engine-sound synthesiser.
 *
 * What the lifted loop does per iteration (it never writes the LS; r30 counts up to r81, r23 walks the LS by 32 bytes):
 *   x1 = LS[r23], x2 = LS[r23 + 16]  (two quads of 4 independent channels each; the two quads form two chains with the same
 *   coefficients in stages 1 and 2 and their own coefficients in stage 3). For each chain, with y / z / w the stage states
 *   (index 1 = the last value, 2 = the one before):
 *     stage 1  yn = (x - a85*y1) - a84*y2                                  (an IIR section)
 *              p7 = b88*yn + (b87*y1 + b86*y2)                             (its FIR part)
 *     stage 2  zn = (p7 - c83*z1) - c82*z2                                 (an IIR section on p7)
 *              p9 = zn + (d90*z1 + z2)
 *     stage 3  wn = (p9 - e*w1) - f*w2 ;  out = i*wn + (g*w1 + h*w2)       (coefficients e f g h i differ per chain)
 *   and accumulates: sum of squares of x, sum of x, min and max of x (fcgt + selb), sum of squares of out.
 *   The output samples themselves are not stored: the loop produces the state words, the accumulators and the min / max.
 * The registers it leaves behind (all of the loop's temporaries too - the harness compares all 128 registers, not a liveness
 * guess) are written from the last iteration's values.
 *
 * Native: both chains in one AVX2 vector (low half = the chain of x1 = the registers r22 / r13 / r20 / r26 / r19 / r27, high half
 * = x2's r21 / r12 / r18 / r24 / r16 / r25), the whole remaining loop (N = r81 - r30 iterations, a do-while) in one call,
 * "speculate and commit": nothing is written until the end. Exactness:
 *  - the host op in MXCSR round-toward-zero / FTZ / DAZ (the SPU float mode, spu__x8_rz) equals the SPU op for every result below
 *    FLT_MAX in magnitude with no extended-range operand. Every input (all 40 register quads the loop reads before writing),
 *    every x and every computed value is tracked (max / min trees; floats at FLT_MAX = an overflow the SPU would carry into its
 *    extended range); any hit declines the call with the registers untouched. fcgt / selb are the SPU's own key compare and a blend of raw
 *    bits, in the integer domain (a denormal x is copied raw, as selb does; a float compare would flush it).
 *  - the sign of a zero: a zero result of the SPU's fm / fma / fa is +0; the host's can be -0. A zero's sign never changes a
 *    nonzero value (x + -0 = x, products of zero are zero), so the loop runs on the host's zeros and the registers that hold
 *    computed values are cleaned (+ 0.0) when they are written. The copies of the last iteration's input state (r13 r12 r26 r24
 *    r27 r25) are the computed values of the iteration before, cleaned too - or, after ONE iteration, the raw entry words.
 *  - the loop counter is word 0 only (r14 = ceq(r81, r30) tested at word 0), r30 / r23 advance in all four lanes.
 * Guards, all declining with LS and registers untouched: not the SPU float mode, LS read diagnostics armed, N = 0 (2^32 iterations)
 * or the walk not inside the LS (a wrap) or N > 4096, an input quad at or above FLT_MAX in magnitude, a value out of range
 * during the run (then the lifted loop runs the rest of this call: a per-thread counter makes the next N-1 hook calls
 * return at once instead of trying again).
 *
 * aud_try_eq5670(ctx) returns 1: the whole loop was done, registers as at the exit (the hook then goes to 0x57A0 / 0x1CFA0,
 * what the lifted exit does); 0: nothing was done, the lifted code runs the iteration.
 * On by default; GT6_NATIVE_AUDEQ5670=0 off. "[audeq5670]" lines: at the start, then after 4,096 and every 2^20 attempts. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <float.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 calls finished natively, 1 mode / gates, 2 range (N, LS walk), 3 input out of range, 4 value out of range during the run,
 * 5 attempts, 6 iterations done natively, 7 hook calls skipped after a decline */
unsigned long long g_audeq5670_stat[10];
#define EQ_STAT(i) (g_audeq5670_stat[i]++)

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && !defined(SPU_SCALAR_HELPERS)

static SPU_THREAD_LOCAL unsigned s_eq_skip;

typedef struct { __m256 A85, A84, B88, B87, B86, C83, C82, D90, E, F, G, H, I; } EqK;
typedef struct { __m256 Y1, Y2, Z1, Z2, W1, W2, accsq, accs, accout; __m256i Mn, Mx, kMn, kMx; } EqS;   /* Mn / Mx: raw bits + their compare keys */
typedef struct { __m256 P1, P2, P3, P4, YA, YN, P6, P7, P8, ZN, P9, P10, WN, OUT; __m256i mnm, mxm; } EqO;

#define EQ_INL static inline __attribute__((always_inline))

EQ_INL __m128i eq_ld(const spu_context* c, int r) { return _mm_loadu_si128((const __m128i*)c->gpr[r]._u32); }
EQ_INL __m256 eq_pair(const spu_context* c, int lo, int hi)
{
    return _mm256_castsi256_ps(_mm256_inserti128_si256(_mm256_castsi128_si256(eq_ld(c, lo)), eq_ld(c, hi), 1));
}
EQ_INL __m256 eq_both(const spu_context* c, int r) { return _mm256_castsi256_ps(_mm256_broadcastsi128_si256(eq_ld(c, r))); }
EQ_INL void eq_st(spu_context* c, int r, __m128 v) { _mm_storeu_si128((__m128i*)c->gpr[r]._u32, _mm_castps_si128(v)); }
/* the SPU's float compare key (spu__sf_key): biased exponent 0 is zero of any sign, else sign-magnitude as a signed integer.
 * The compare is done in the integer domain on purpose: a float compare + blend is turned into maxps / minps by the compiler,
 * and those flush a denormal x to zero where the SPU's selb copies its raw bits. */
EQ_INL __m256i eq_key(__m256i x)
{
    const __m256i neg = _mm256_srai_epi32(x, 31);
    const __m256i m = _mm256_and_si256(x, _mm256_set1_epi32(0x7FFFFFFF));
    const __m256i den = _mm256_cmpeq_epi32(_mm256_and_si256(x, _mm256_set1_epi32(0x7F800000)), _mm256_setzero_si256());
    return _mm256_sub_epi32(_mm256_xor_si256(_mm256_andnot_si256(den, m), neg), neg);
}
EQ_INL __m128 eq_lo(__m256 v) { return _mm256_castps256_ps128(v); }
EQ_INL __m128 eq_hi(__m256 v) { return _mm256_extractf128_ps(v, 1); }

/* one iteration of both chains. x = [x1 | x2]. The tracked max / min of every computed value go to *mx / *mn. */
EQ_INL void eq_iter(const EqK* K, EqS* s, __m256 x, __m256* mx, __m256* mn, EqO* o)
{
    const __m256 P1 = _mm256_mul_ps(K->B86, s->Y2);
    const __m256 P2 = _mm256_fmadd_ps(K->D90, s->Z1, s->Z2);
    const __m256 P3 = _mm256_mul_ps(K->H, s->W2);
    const __m256 P4 = _mm256_fmadd_ps(K->B87, s->Y1, P1);
    const __m256 YA = _mm256_fnmadd_ps(K->A85, s->Y1, x);
    const __m256 P6 = _mm256_fmadd_ps(K->G, s->W1, P3);
    const __m256 YN = _mm256_fnmadd_ps(K->A84, s->Y2, YA);
    const __m256 accsq = _mm256_fmadd_ps(x, x, s->accsq);
    const __m256 accs = _mm256_add_ps(s->accs, x);
    const __m256 P7 = _mm256_fmadd_ps(K->B88, YN, P4);
    const __m256i xb = _mm256_castps_si256(x), kx = eq_key(xb);
    const __m256i mnm = _mm256_cmpgt_epi32(s->kMn, kx);
    const __m256i mxm = _mm256_cmpgt_epi32(kx, s->kMx);
    const __m256 P8 = _mm256_fnmadd_ps(K->C83, s->Z1, P7);
    const __m256 ZN = _mm256_fnmadd_ps(K->C82, s->Z2, P8);
    const __m256 P9 = _mm256_add_ps(ZN, P2);
    const __m256 P10 = _mm256_fnmadd_ps(K->E, s->W1, P9);
    const __m256 WN = _mm256_fnmadd_ps(K->F, s->W2, P10);
    const __m256 OUT = _mm256_fmadd_ps(K->I, WN, P6);
    const __m256 accout = _mm256_fmadd_ps(OUT, OUT, s->accout);
    /* range: trees (a serial max chain would cost 4 cycles a value) */
#define T2(f, a, b) f(a, b)
    const __m256 h0 = _mm256_max_ps(_mm256_max_ps(P1, P2), _mm256_max_ps(P3, P4));
    const __m256 h1 = _mm256_max_ps(_mm256_max_ps(YA, P6), _mm256_max_ps(YN, accsq));
    const __m256 h2 = _mm256_max_ps(_mm256_max_ps(accs, P7), _mm256_max_ps(P8, ZN));
    const __m256 h3 = _mm256_max_ps(_mm256_max_ps(P9, P10), _mm256_max_ps(WN, OUT));
    const __m256 hh = _mm256_max_ps(_mm256_max_ps(h0, h1), _mm256_max_ps(_mm256_max_ps(h2, h3), accout));
    *mx = _mm256_max_ps(*mx, hh);
    const __m256 l0 = _mm256_min_ps(_mm256_min_ps(P1, P2), _mm256_min_ps(P3, P4));
    const __m256 l1 = _mm256_min_ps(_mm256_min_ps(YA, P6), _mm256_min_ps(YN, accsq));
    const __m256 l2 = _mm256_min_ps(_mm256_min_ps(accs, P7), _mm256_min_ps(P8, ZN));
    const __m256 l3 = _mm256_min_ps(_mm256_min_ps(P9, P10), _mm256_min_ps(WN, OUT));
    const __m256 ll = _mm256_min_ps(_mm256_min_ps(l0, l1), _mm256_min_ps(_mm256_min_ps(l2, l3), accout));
    *mn = _mm256_min_ps(*mn, ll);
#undef T2
    o->P1 = P1; o->P2 = P2; o->P3 = P3; o->P4 = P4; o->YA = YA; o->YN = YN; o->P6 = P6; o->P7 = P7; o->P8 = P8; o->ZN = ZN;
    o->P9 = P9; o->P10 = P10; o->WN = WN; o->OUT = OUT; o->mnm = mnm; o->mxm = mxm;
    s->Mn = _mm256_blendv_epi8(s->Mn, xb, mnm); s->kMn = _mm256_blendv_epi8(s->kMn, kx, mnm);
    s->Mx = _mm256_blendv_epi8(s->Mx, xb, mxm); s->kMx = _mm256_blendv_epi8(s->kMx, kx, mxm);
    s->accsq = accsq; s->accs = accs; s->accout = accout;
    s->Y2 = s->Y1; s->Y1 = YN; s->Z2 = s->Z1; s->Z1 = ZN; s->W2 = s->W1; s->W1 = WN;
}

int aud_try_eq5670(spu_context* ctx)
{
    EQ_STAT(5);
    if (__builtin_expect(s_eq_skip != 0, 0)) { s_eq_skip--; EQ_STAT(7); return 0; }
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0, 0)) { EQ_STAT(1); return 0; }
    const uint32_t N = ctx->gpr[81]._u32[0] - ctx->gpr[30]._u32[0];            /* the do-while's iterations */
    const uint32_t base = ctx->gpr[23]._u32[0] & SPU_LS_MASK & ~0xFu;           /* x1 of the first iteration (r23 before its ai) */
    if (__builtin_expect(N == 0 || N > 4096u || (uint64_t)base + 32ull * N > (uint64_t)SPU_LS_SIZE, 0)) { EQ_STAT(2); return 0; }

    /* every register quad the loop reads before it writes: none at or above FLT_MAX in magnitude */
    static const uint8_t qr[40] = { 85, 84, 88, 87, 86, 83, 82, 90, 41, 42, 46, 47, 40, 37, 43, 44, 45, 48,
                                    22, 21, 13, 12, 20, 18, 26, 24, 19, 16, 27, 25, 39, 32, 38, 34, 33, 31, 36, 28, 35, 29 };
    const __m256i absm = _mm256_set1_epi32(0x7FFFFFFF);
    __m256i xm = _mm256_setzero_si256();
    for (int i = 0; i < 40; i += 2) {
        const __m256i q = _mm256_inserti128_si256(_mm256_castsi128_si256(eq_ld(ctx, qr[i])), eq_ld(ctx, qr[i + 1]), 1);
        xm = _mm256_max_epu32(xm, _mm256_and_si256(q, absm));
    }
    const __m256i lim = _mm256_set1_epi32(0x7F7FFFFE);
    if (__builtin_expect(!_mm256_testz_si256(_mm256_cmpgt_epi32(_mm256_xor_si256(xm, _mm256_set1_epi32((int)0x80000000u)),
                                                             _mm256_xor_si256(lim, _mm256_set1_epi32((int)0x80000000u))),
                                             _mm256_set1_epi32(-1)), 0)) {
        EQ_STAT(3); s_eq_skip = N - 1u; return 0;
    }

    EqK K;
    K.A85 = eq_both(ctx, 85); K.A84 = eq_both(ctx, 84); K.B88 = eq_both(ctx, 88); K.B87 = eq_both(ctx, 87);
    K.B86 = eq_both(ctx, 86); K.C83 = eq_both(ctx, 83); K.C82 = eq_both(ctx, 82); K.D90 = eq_both(ctx, 90);
    K.E = eq_pair(ctx, 41, 42); K.F = eq_pair(ctx, 46, 47); K.G = eq_pair(ctx, 40, 37);
    K.H = eq_pair(ctx, 43, 44); K.I = eq_pair(ctx, 45, 48);
    EqS s;
    s.Y1 = eq_pair(ctx, 22, 21); s.Y2 = eq_pair(ctx, 13, 12); s.Z1 = eq_pair(ctx, 20, 18); s.Z2 = eq_pair(ctx, 26, 24);
    s.W1 = eq_pair(ctx, 19, 16); s.W2 = eq_pair(ctx, 27, 25);
    s.accsq = eq_pair(ctx, 39, 32); s.accs = eq_pair(ctx, 38, 34); s.accout = eq_pair(ctx, 33, 31);
    s.Mn = _mm256_castps_si256(eq_pair(ctx, 36, 28)); s.Mx = _mm256_castps_si256(eq_pair(ctx, 35, 29));
    s.kMn = eq_key(s.Mn); s.kMx = eq_key(s.Mx);

    const __m256i bs = _mm256_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12, 3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    const uint8_t* src = ctx->ls + base;
    __m256 mx = _mm256_set1_ps(-FLT_MAX), mn = _mm256_set1_ps(FLT_MAX);
    __m256i xmax = _mm256_setzero_si256();
    EqO o;
    __m256i xi = _mm256_setzero_si256();
    uint32_t i = 0;
    for (; i + 1 < N; i++) {                                                    /* all but the last iteration */
        xi = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(src + 32u * i)), bs);
        xmax = _mm256_max_epu32(xmax, _mm256_and_si256(xi, absm));
        eq_iter(&K, &s, _mm256_castsi256_ps(xi), &mx, &mn, &o);
    }
    const __m256 Y1top = s.Y1, Z1top = s.Z1, W1top = s.W1;                     /* the last iteration's input state (r22 r20 r19 ...) */
    xi = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i*)(src + 32u * i)), bs);
    xmax = _mm256_max_epu32(xmax, _mm256_and_si256(xi, absm));
    const __m256 xl = _mm256_castsi256_ps(xi);
    eq_iter(&K, &s, xl, &mx, &mn, &o);

    /* range verdict: x words and every computed value below FLT_MAX in magnitude */
    const __m256 fmx = _mm256_set1_ps(FLT_MAX);
    const int bad = _mm256_movemask_ps(_mm256_cmp_ps(mx, fmx, _CMP_GE_OQ)) | _mm256_movemask_ps(_mm256_cmp_ps(mn, _mm256_set1_ps(-FLT_MAX), _CMP_LE_OQ))
                  | (int)!_mm256_testz_si256(_mm256_cmpgt_epi32(_mm256_xor_si256(xmax, _mm256_set1_epi32((int)0x80000000u)),
                                                                 _mm256_xor_si256(lim, _mm256_set1_epi32((int)0x80000000u))),
                                             _mm256_set1_epi32(-1));
    if (__builtin_expect(bad != 0, 0)) { EQ_STAT(4); s_eq_skip = N - 1u; return 0; }

    /* commit */
    const __m256 zero = _mm256_setzero_ps();
#define CL(v) _mm256_add_ps((v), zero)                                          /* a zero result is +0 on the SPU */
    eq_st(ctx, 76, eq_lo(CL(o.P1))); eq_st(ctx, 75, eq_hi(CL(o.P1)));
    eq_st(ctx, 62, eq_lo(CL(o.P2))); eq_st(ctx, 61, eq_hi(CL(o.P2)));
    eq_st(ctx, 74, eq_lo(CL(o.P3))); eq_st(ctx, 73, eq_hi(CL(o.P3)));
    eq_st(ctx, 72, eq_lo(CL(o.P4))); eq_st(ctx, 71, eq_hi(CL(o.P4)));
    const __m256 YNc = CL(o.YN), ZNc = CL(o.ZN), WNc = CL(o.WN);
    eq_st(ctx, 17, eq_lo(YNc)); eq_st(ctx, 15, eq_hi(YNc));
    eq_st(ctx, 57, eq_lo(CL(o.P6))); eq_st(ctx, 56, eq_hi(CL(o.P6)));
    eq_st(ctx, 39, eq_lo(CL(s.accsq))); eq_st(ctx, 32, eq_hi(CL(s.accsq)));
    eq_st(ctx, 38, eq_lo(CL(s.accs))); eq_st(ctx, 34, eq_hi(CL(s.accs)));
    eq_st(ctx, 70, eq_lo(CL(o.P7))); eq_st(ctx, 69, eq_hi(CL(o.P7)));
    eq_st(ctx, 68, eq_lo(_mm256_castsi256_ps(o.mnm))); eq_st(ctx, 64, eq_lo(_mm256_castsi256_ps(o.mxm)));
    eq_st(ctx, 67, eq_lo(CL(o.P8))); eq_st(ctx, 66, eq_hi(CL(o.P8)));
    eq_st(ctx, 5, eq_lo(ZNc)); eq_st(ctx, 2, eq_hi(ZNc));
    { const __m256 Mn = _mm256_castsi256_ps(s.Mn), Mx = _mm256_castsi256_ps(s.Mx);
      eq_st(ctx, 36, eq_lo(Mn)); eq_st(ctx, 28, eq_hi(Mn)); eq_st(ctx, 35, eq_lo(Mx)); eq_st(ctx, 29, eq_hi(Mx)); }
    {   /* the copies of the input state: computed by the iteration before (cleaned), or the raw entry words after one iteration */
        const __m256 Yt = N > 1 ? CL(Y1top) : Y1top, Zt = N > 1 ? CL(Z1top) : Z1top, Wt = N > 1 ? CL(W1top) : W1top;
        eq_st(ctx, 13, eq_lo(Yt)); eq_st(ctx, 12, eq_hi(Yt));
        eq_st(ctx, 26, eq_lo(Zt)); eq_st(ctx, 24, eq_hi(Zt));
        eq_st(ctx, 27, eq_lo(Wt)); eq_st(ctx, 25, eq_hi(Wt));
    }
    eq_st(ctx, 60, eq_lo(CL(o.P9))); eq_st(ctx, 59, eq_hi(CL(o.P9)));
    eq_st(ctx, 58, eq_lo(CL(o.P10)));
    eq_st(ctx, 10, eq_lo(WNc)); eq_st(ctx, 11, eq_hi(WNc));
    eq_st(ctx, 55, eq_lo(CL(o.OUT))); eq_st(ctx, 54, eq_hi(CL(o.OUT)));
    eq_st(ctx, 33, eq_lo(CL(s.accout))); eq_st(ctx, 31, eq_hi(CL(s.accout)));
    eq_st(ctx, 21, eq_hi(YNc)); eq_st(ctx, 22, eq_lo(YNc));
    eq_st(ctx, 18, eq_hi(ZNc)); eq_st(ctx, 20, eq_lo(ZNc));
    eq_st(ctx, 16, eq_hi(WNc)); eq_st(ctx, 19, eq_lo(WNc));
    eq_st(ctx, 65, eq_lo(xl)); eq_st(ctx, 63, eq_hi(xl));
#undef CL
    for (int l = 0; l < 4; l++) {
        ctx->gpr[23]._u32[l] += 32u * N;
        ctx->gpr[30]._u32[l] += N;
        ctx->gpr[14]._u32[l] = ctx->gpr[81]._u32[l] == ctx->gpr[30]._u32[l] ? 0xFFFFFFFFu : 0u;
    }
    g_audeq5670_stat[6] += N;
    EQ_STAT(0);
    return 1;
}

#else
int aud_try_eq5670(spu_context* ctx) { (void)ctx; EQ_STAT(1); return 0; }
#endif

static int s_audeq5670_env = -1;
static unsigned long long s_audeq5670_calls, s_audeq5670_next = 4096;

static void audeq5670_log(void)
{
    fprintf(stderr, "[audeq5670] %llu attempts: %llu finished the loop natively (%llu iterations); skipped after a decline %llu; "
                    "mode / gates %llu, range %llu, input out of range %llu, value out of range %llu\n",
            g_audeq5670_stat[5], g_audeq5670_stat[0], g_audeq5670_stat[6], g_audeq5670_stat[7], g_audeq5670_stat[1],
            g_audeq5670_stat[2], g_audeq5670_stat[3], g_audeq5670_stat[4]);
}

/* the hook's entry (top of the lifted loop, behind its label): the switch, the call, now and then a line */
int gt6_native_audeq5670(spu_context* ctx)
{
    int e = s_audeq5670_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUDEQ5670");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_audeq5670_env = e;
        fprintf(stderr, "[audeq5670] the equaliser block loop (socepdideq 0x5670 / 0x1CE70) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUDEQ5670=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_eq5670(ctx);
    if (__builtin_expect(++s_audeq5670_calls >= s_audeq5670_next, 0)) {
        s_audeq5670_next = s_audeq5670_calls + (1ull << 20);
        audeq5670_log();
    }
    return done;
}
