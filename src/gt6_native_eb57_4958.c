/* gt6_native_eb57_4958.c - [GT6 0210] the quadratic-curve step loop of the graphics job module eb5784355e56 (load 0x4000,
 * lifted loop 0x4958 -> 0x49A4 -> 0x4958, with the call 0x4218) as native code. It was the largest graphics site of the
 * exact SPU float fix-ups: 11.1 % of all fix-up calls of a race ([GT6 0180]).
 *
 * What the lifted loop computes, per step k (r80 = the step counter as a float, r89 = the step count):
 *     t   = r80 / r89 through the estimate pair frest / fi (r66, a loop invariant) refined once:
 *           p = fm(r80, r66); e = fnms(p, r89, r80); t = fma(e, r66, p)
 *     sq  = t * t;  b = (t + t) * (1 - t)                  (r62, r61; splat of word 0)
 *     q   = fma(r83, sq, fma(r84, b, r91))                 (a quadratic Bezier point, 4 lanes)
 *     out = fma(q, r95, r93)                               (r12 in the callee 0x4218)
 *     LS words at (r85 & ~3) and (r85 & ~3) + 4 <- out lanes 0 and 1; r85 += 8; r80 += r82 (1.0)
 * and the loop goes on while r89 > r80 (lane 0). Only lane 0 of r80 / r89 / t and lanes 0 and 1 of q and out are used;
 * the lifted code also computes the other lanes, and they run into the SPU's extended range (garbage lanes), which is
 * what costs the fix-ups.
 *
 * The native form does every step but the last one and leaves the machine in the exact state the lifted code has at
 * the start of the last step (r80 + n - 1, r85 + 8 (n - 1) in every lane, the LS words stored); the lifted code then
 * runs that last step itself (it sets every register of the step, dead lanes included, and ends the loop). So the
 * registers and the local store after the loop are exactly the lifted ones - no liveness argument is needed.
 *
 * Exactness: the host op in MXCSR round-toward-zero / FTZ / DAZ equals the SPU op for every result below FLT_MAX in
 * magnitude (spu_helpers.h). The steps are computed eight at a time into local buffers with the largest |bits| of
 * every intermediate and result tracked; the LS is written only when all are < 0x7F7FFFFF (no extended-range operand
 * reached an op, no overflow). A -0 can only reach a zero result, so only the stored words are cleared of it.
 *
 * gt6_native_eb57_4958(ctx) returns the number of steps it did (0 = the lifted loop runs untouched: nothing was
 * written). Declines: switch off; thread not in the SPU float mode; LS diagnostics armed; direct calls off, a
 * stack-reset hint at 0x4958 / 0x49A4 / 0x49AC, a pending interrupt or an interrupt frame, the call bracket's depth
 * (the lifted call would not take the fast path); r80 not small non-negative integer-valued floats in all lanes, r82
 * not 1.0, r81 not the word-0 splat pattern; r89 negative or not finite; fewer than 2 or more than 1024 steps; an
 * operand of the lanes used or the reciprocal outside the plain range; the stored words would wrap the LS or touch a
 * page of resident code (the lifted stores note those); any value reaching the extended range.
 *
 * The call sits at the top of 0x4958 of spu_jobs/jobmod_eb5784355e56_e0030/spu_recomp.c (generated; put back by
 * tools/native_eb57_hook.py after a new lift). On by default; GT6_NATIVE_EB57=0 off. The five PDI threads run it in
 * parallel: all counters are thread-local. Log lines "[eb57]": the state at the first use, the first call that ran
 * native, and every 2^20 calls of a thread a count of what ran native and why the others did not.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native, 1 mode / gates, 2 interrupt, 3 inputs, 4 step count, 5 address / page, 6 range */
static SPU_THREAD_LOCAL unsigned long long t_eb57_stat[8];
static SPU_THREAD_LOCAL unsigned long long t_eb57_calls, t_eb57_next, t_eb57_steps;
#define EB_STAT(i) (t_eb57_stat[i]++)
unsigned long long gt6_eb57_stat_get(int i) { return t_eb57_stat[i & 7]; }   /* the calling thread's (the offline test) */
void gt6_eb57_stat_clear(void) { memset(t_eb57_stat, 0, sizeof t_eb57_stat); t_eb57_calls = t_eb57_steps = 0; t_eb57_next = 0; }

static int s_eb57_env = -1;

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && !defined(SPU_SCALAR_HELPERS)

#define EB_MAXN 1024

static inline float eb_f(uint32_t bits) { float f; memcpy(&f, &bits, 4); return f; }
static inline uint32_t eb_u(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static inline int eb_inrange(uint32_t b) { return (b & 0x7FFFFFFFu) < 0x7F7FFFFFu; }
static inline uint32_t eb_hmax(__m256i v)
{
    __m128i m = _mm_max_epu32(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1));
    m = _mm_max_epu32(m, _mm_shuffle_epi32(m, 0x4E));
    m = _mm_max_epu32(m, _mm_shuffle_epi32(m, 0xB1));
    return (uint32_t)_mm_cvtsi128_si32(m);
}
static inline int eb_all(const u128* r, uint32_t w)
{
    return r->_u32[0] == w && r->_u32[1] == w && r->_u32[2] == w && r->_u32[3] == w;
}
static int eb_pages_watched(const spu_context* ctx, uint32_t lsa, uint32_t size)
{
    const uint32_t a = lsa & ~0xFu, b = (lsa + size - 1) | 0xFu;      /* the quadwords the lifted stores touch */
    for (uint32_t p = a >> SPU_CODE_PAGE_SHIFT; p <= (b >> SPU_CODE_PAGE_SHIFT); p++)
        if (ctx->resident_code_pages[p >> 6] & (UINT64_C(1) << (p & 63))) return 1;
    return 0;
}

static int eb57_try(spu_context* ctx)
{
    if (__builtin_expect(!spu__x8_rz() || g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { EB_STAT(1); return 0; }
#ifdef SPU_DIRECT_TAILCALLS
    if (__builtin_expect(!(g_spu_direct > 0) || !ctx->steps || g_spu_stack_reset_hint[(0x4958u >> 2) & 1023u] ||
                         g_spu_stack_reset_hint[(0x49A4u >> 2) & 1023u] || g_spu_stack_reset_hint[(0x49ACu >> 2) & 1023u], 0)) {
        EB_STAT(1); return 0;
    }
#endif
    {   /* the lifted call bracket takes spu_drain_call's fast exit only when nothing is pending and the depth is low */
        const uint32_t limit = g_spu_depth_guard_limit;
        if (__builtin_expect(!limit || ctx->host_depth >= limit / 2 || ctx->irq_frame || g_spu_trampoline_fn, 0)) { EB_STAT(1); return 0; }
    }
    if (__builtin_expect(ctx->int_enable && (ctx->event_status & ctx->event_mask), 0)) { EB_STAT(2); return 0; }

    /* structure and loop-carried state */
    const u128 r80 = ctx->gpr[80];
    float v[4];
    for (int l = 0; l < 4; l++) {
        v[l] = eb_f(r80._u32[l]);
        if (__builtin_expect(!(v[l] >= 0.0f && v[l] < 1048576.0f) || (float)(int32_t)v[l] != v[l], 0)) { EB_STAT(3); return 0; }
    }
    if (__builtin_expect(!eb_all(&ctx->gpr[82], 0x3F800000u) || !eb_all(&ctx->gpr[81], 0x00010203u), 0)) { EB_STAT(3); return 0; }
    const uint32_t wb = ctx->gpr[89]._u32[0];
    if (__builtin_expect(wb > 0x7F7FFFFFu, 0)) { EB_STAT(3); return 0; }                    /* negative, Inf, NaN, extended range */
    const float W = eb_f(wb);
    int n = 1;
    {
        float vv = v[0] + 1.0f;                                                             /* r80 after the first step */
        while (W > vv) { if (++n > EB_MAXN) { EB_STAT(4); return 0; } vv += 1.0f; }
    }
    if (__builtin_expect(n < 2, 0)) { EB_STAT(4); return 0; }
    const int nn = n - 1;                                                                   /* the steps done here */

    /* r66 = fi(r89, frest(r89)): lane 0 is all that is used; the helpers are the lifted ones */
    const uint32_t r66b = spu_fi(ctx->gpr[89], spu_frest(ctx->gpr[89]))._u32[0];
    const uint32_t i83[2] = { ctx->gpr[83]._u32[0], ctx->gpr[83]._u32[1] }, i84[2] = { ctx->gpr[84]._u32[0], ctx->gpr[84]._u32[1] };
    const uint32_t i91[2] = { ctx->gpr[91]._u32[0], ctx->gpr[91]._u32[1] }, i93[2] = { ctx->gpr[93]._u32[0], ctx->gpr[93]._u32[1] };
    const uint32_t i95[2] = { ctx->gpr[95]._u32[0], ctx->gpr[95]._u32[1] };
    if (__builtin_expect(!eb_inrange(r66b) || !eb_inrange(i83[0]) || !eb_inrange(i83[1]) || !eb_inrange(i84[0]) || !eb_inrange(i84[1]) ||
                         !eb_inrange(i91[0]) || !eb_inrange(i91[1]) || !eb_inrange(i93[0]) || !eb_inrange(i93[1]) ||
                         !eb_inrange(i95[0]) || !eb_inrange(i95[1]), 0)) { EB_STAT(3); return 0; }

    const uint32_t r85 = ctx->gpr[85]._u32[0];
    const uint32_t a0 = (r85 & SPU_LS_MASK) & ~3u;
    const uint32_t bytes = 8u * (uint32_t)nn;
    if (__builtin_expect(a0 + bytes > (uint32_t)SPU_LS_SIZE || eb_pages_watched(ctx, a0, bytes), 0)) { EB_STAT(5); return 0; }

    _Alignas(32) uint32_t Wd[2 * EB_MAXN + 16];
    const __m256 R66 = _mm256_set1_ps(eb_f(r66b)), R89 = _mm256_set1_ps(W), ONE = _mm256_set1_ps(1.0f), V0 = _mm256_set1_ps(v[0]);
    const __m256 K83a = _mm256_set1_ps(eb_f(i83[0])), K83b = _mm256_set1_ps(eb_f(i83[1]));
    const __m256 K84a = _mm256_set1_ps(eb_f(i84[0])), K84b = _mm256_set1_ps(eb_f(i84[1]));
    const __m256 K91a = _mm256_set1_ps(eb_f(i91[0])), K91b = _mm256_set1_ps(eb_f(i91[1]));
    const __m256 K93a = _mm256_set1_ps(eb_f(i93[0])), K93b = _mm256_set1_ps(eb_f(i93[1]));
    const __m256 K95a = _mm256_set1_ps(eb_f(i95[0])), K95b = _mm256_set1_ps(eb_f(i95[1]));
    const __m256i absm = _mm256_set1_epi32(0x7FFFFFFF), neg0 = _mm256_set1_epi32((int)0x80000000u);
    const __m256i bs = _mm256_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12, 3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    const __m256 idx0 = _mm256_setr_ps(0, 1, 2, 3, 4, 5, 6, 7);
    __m256i mx = _mm256_setzero_si256();
    for (int k0 = 0; k0 < nn; k0 += 8) {
        __m256 V = _mm256_add_ps(V0, _mm256_add_ps(_mm256_set1_ps((float)k0), idx0));        /* r80 of step k0 + lane (exact integers) */
        __m256i lane = _mm256_set1_epi32(-1);
        const int tail = k0 + 8 > nn;
        if (tail) {                                                                         /* padding lanes: not steps of the loop */
            lane = _mm256_cmpgt_epi32(_mm256_set1_epi32(nn - k0), _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7));
            V = _mm256_and_ps(V, _mm256_castsi256_ps(lane));
        }
        const __m256 P = _mm256_mul_ps(V, R66);                                             /* r59 */
        const __m256 E = _mm256_fnmadd_ps(P, R89, V);                                       /* r56 = fnms(r59, r89, r80) */
        const __m256 T = _mm256_fmadd_ps(E, R66, P);                                        /* r65 */
        const __m256 T2 = _mm256_add_ps(T, T);                                              /* r63 */
        const __m256 OM = _mm256_sub_ps(ONE, T);                                            /* r64 */
        const __m256 SQ = _mm256_mul_ps(T, T);                                              /* r62 */
        const __m256 B = _mm256_mul_ps(T2, OM);                                             /* r61 */
        const __m256 Sa = _mm256_fmadd_ps(K84a, B, K91a), Sb = _mm256_fmadd_ps(K84b, B, K91b);   /* r58 */
        const __m256 Qa = _mm256_fmadd_ps(K83a, SQ, Sa), Qb = _mm256_fmadd_ps(K83b, SQ, Sb);     /* r4 */
        const __m256 Oa = _mm256_fmadd_ps(Qa, K95a, K93a), Ob = _mm256_fmadd_ps(Qb, K95b, K93b); /* r12 words 0 and 1 */
#define EB_ABS(x) _mm256_and_si256(_mm256_castps_si256(x), absm)
        __m256i m = _mm256_max_epu32(_mm256_max_epu32(EB_ABS(P), EB_ABS(E)), _mm256_max_epu32(EB_ABS(T), EB_ABS(T2)));
        m = _mm256_max_epu32(m, _mm256_max_epu32(_mm256_max_epu32(EB_ABS(OM), EB_ABS(SQ)), EB_ABS(B)));
        m = _mm256_max_epu32(m, _mm256_max_epu32(_mm256_max_epu32(EB_ABS(Sa), EB_ABS(Sb)), _mm256_max_epu32(EB_ABS(Qa), EB_ABS(Qb))));
        __m256i oa = _mm256_castps_si256(Oa), ob = _mm256_castps_si256(Ob);
        m = _mm256_max_epu32(m, _mm256_max_epu32(_mm256_and_si256(oa, absm), _mm256_and_si256(ob, absm)));
        if (tail) m = _mm256_and_si256(m, lane);
        mx = _mm256_max_epu32(mx, m);
#undef EB_ABS
        oa = _mm256_andnot_si256(_mm256_cmpeq_epi32(oa, neg0), oa);                         /* -0 -> +0 */
        ob = _mm256_andnot_si256(_mm256_cmpeq_epi32(ob, neg0), ob);
        const __m256 lo = _mm256_unpacklo_ps(_mm256_castsi256_ps(oa), _mm256_castsi256_ps(ob));
        const __m256 hi = _mm256_unpackhi_ps(_mm256_castsi256_ps(oa), _mm256_castsi256_ps(ob));
        _mm256_storeu_si256((__m256i*)(Wd + 2 * k0), _mm256_shuffle_epi8(_mm256_castps_si256(_mm256_permute2f128_ps(lo, hi, 0x20)), bs));
        _mm256_storeu_si256((__m256i*)(Wd + 2 * k0 + 8), _mm256_shuffle_epi8(_mm256_castps_si256(_mm256_permute2f128_ps(lo, hi, 0x31)), bs));
    }
    if (__builtin_expect(eb_hmax(mx) >= 0x7F7FFFFFu, 0)) { EB_STAT(6); return 0; }

    /* commit: the words in order (the steps do not overlap), then the loop-carried registers of every lane */
    memcpy(ctx->ls + a0, Wd, bytes);
    for (int l = 0; l < 4; l++) {
        ctx->gpr[80]._u32[l] = eb_u((float)((int32_t)v[l] + nn));
        ctx->gpr[85]._u32[l] += bytes;
    }
    t_eb57_steps += (unsigned long long)nn;
    EB_STAT(0);
    return nn;
}
#else
static int eb57_try(spu_context* ctx) { (void)ctx; EB_STAT(1); return 0; }
#endif

/* the hook's entry: the switch, the call, now and then a line */
int gt6_native_eb57_4958(spu_context* ctx)
{
    int e = s_eb57_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_EB57");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_eb57_env = e;
        fprintf(stderr, "[eb57] the curve step loop of graphics job module eb57 (0x4958) as native code: %s\n",
                e ? "on (GT6_NATIVE_EB57=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = eb57_try(ctx);
    if (__builtin_expect(t_eb57_calls++ == 0, 0)) {
        t_eb57_next = 1ull << 20;
        fprintf(stderr, "[eb57] thread %p: first call: %s%s\n", (void*)ctx, done ? "native, steps done natively: " : "the lifted loop",
                done ? (done > 99 ? ">99" : (done > 9 ? "10-99" : "<10")) : "");
    }
    if (__builtin_expect(t_eb57_calls >= t_eb57_next, 0)) {
        t_eb57_next = t_eb57_calls + (1ull << 20);
        fprintf(stderr, "[eb57] thread %p: %llu calls: %llu native (%llu steps); lifted for mode / gates %llu, interrupt %llu, "
                        "inputs %llu, step count %llu, address / page %llu, range %llu\n",
                (void*)ctx, t_eb57_calls, t_eb57_stat[0], t_eb57_steps, t_eb57_stat[1], t_eb57_stat[2], t_eb57_stat[3],
                t_eb57_stat[4], t_eb57_stat[5], t_eb57_stat[6]);
    }
    return done;
}
