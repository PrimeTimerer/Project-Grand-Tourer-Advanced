/* test_spu_assume_rz.c - bit-exact fuzzer of the SPU float helpers on a thread in the SPU float mode, for the
 * SPU_ASSUME_RZ change of runtime/spu/spu_helpers.h (spu__x8_rz() / spu__xv_rz() constant 1).
 *
 * WHAT IT PROVES (on this host, with the headers it is built against):
 *  - single precision: spu_fa, spu_fs, spu_fm, spu_fma, spu_fms, spu_fnms, on a thread with MXCSR = SPU_MXCSR_RZFZ
 *    and the x87 mark set (exactly what spu_float_mode_enter does), give for every lane the same bits as the exact
 *    per-lane reference forms of the header (spu_fa_ref / spu_fs_ref / spu_fm_ref / spu_fma_ref / spu_fms_ref /
 *    spu_fnms_ref = spu__fa_lane / spu__fm_lane / spu__fma_lane: integer arithmetic, one truncation - the same
 *    references test_spu_float_exact.c uses; no reference of its own). Operands: ordinary numbers, exponent 0 with
 *    and without a fraction, +-0, biased exponent 255 (zero / non-zero fraction), the extremes and the
 *    neighbourhood of FLT_MAX, exact cancellation, a*b+c on / next to a 24-bit rounding boundary, raw random bits.
 *  - double precision: spu_dfa, spu_dfs, spu_dfm, spu_dfma, spu_frds under MXCSR 0xFFC0 give the same bits as the
 *    same helper on a thread with MXCSR 0x1F80 (IEEE round to nearest, where the wrapper takes its direct path),
 *    and the MXCSR reads exactly 0xFFC0 after every call (flags cleared before the call). A power self-check counts
 *    the vectors for which the BARE op (*_h_) under 0xFFC0 differs from the reference: that count must be > 0,
 *    otherwise these vectors could not detect a missing mode switch.
 *  - with -DSPU_ASSUME_RZ=1 (and a header that supports it): with the x87 mark CLEARED and MXCSR still 0xFFC0,
 *    spu__x8_rz() and spu__xv_rz() still return 1. That check is only compiled when SPU_ASSUME_RZ is non-zero; it
 *    cannot pass on headers without the macro.
 *
 * WHAT IT DOES NOT PROVE: it does not run lifted modules, other SPU instructions (conversions, estimates,
 * compares, spu_dfnms / dfms ... beyond the five listed), threads that are NOT in the float mode, or the NEON
 * forms. A pass says: in the SPU float mode these helpers are bit-identical to the references for the sampled
 * operands (a fixed-seed sample, not a proof over all inputs).
 *
 *   build: tools\tests\build_spu_assume_rz.cmd <outdir> [noassume] [extra clang-cl flags]
 *          (env SPU_RT_DIR = directory with spu_helpers.h / spu_context.h; default ps3recomp\runtime\spu)
 *   run:   <outdir>\test_spu_assume_rz.exe [sp_vectors=1000000] [dp_vectors=100000]
 * Exit code 0 only with zero mismatches and every check passed. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"

SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
spu_context* trace_ctx;
uint64_t trace_hash;
unsigned trace_calls;
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}

#define SEED 0x9E3779B97F4A7C15ull
static uint64_t rng = SEED;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)(rng >> 16); }
static uint64_t rnd64(void) { return ((uint64_t)rnd() << 40) ^ ((uint64_t)rnd() << 20) ^ rnd(); }

/* ---------------------------------------------------------------- single-precision operands */
static uint32_t sp_operand(void)
{
    const uint32_t s = rnd() & 0x80000000u, f = rnd() & 0x7FFFFFu;
    switch (rnd() % 20u) {
    case 0: case 1: return s | ((1u + rnd() % 254u) << 23) | f;            /* ordinary */
    case 2: return s | ((100u + rnd() % 56u) << 23) | f;                   /* ordinary, middle of the range */
    case 3: return s | f;                                                  /* exponent 0 with a fraction (SPU zero) */
    case 4: return s;                                                      /* +-0 */
    case 5: return s | (rnd() % 4u ? 0u : 1u);                             /* exponent 0, fraction 0 or 1 */
    case 6: return s | 0x7F800000u;                                        /* exponent 255, fraction 0 (host Inf) */
    case 7: case 8: return s | 0x7F800000u | (f ? f : 1u);                 /* exponent 255, fraction != 0 (host NaN) */
    case 9: return s | 0x7FFFFFFFu;                                        /* the largest magnitude */
    case 10: return s | ((253u + rnd() % 3u) << 23) | (0x7FFFF0u | (rnd() & 15u)); /* around FLT_MAX */
    case 11: return s | ((253u + rnd() % 3u) << 23) | f;                   /* top exponents */
    case 12: return s | 0x00800000u | (rnd() % 3u);                        /* the smallest magnitudes (exponent 1) */
    case 13: return s | ((1u + rnd() % 8u) << 23) | f;                     /* bottom of the range */
    case 14: return s | ((rnd() % 3u ? 126u : 127u + rnd() % 3u) << 23) | f; /* around 1.0 */
    case 15: return rnd() ^ (rnd() << 16);                                 /* raw bits */
    case 16: return s | ((120u + rnd() % 14u) << 23) | (rnd() % 2u ? 0u : 0x7FFFFFu); /* sparse fraction */
    default: return rnd() ^ (rnd() << 16);
    }
}
static int bitlen64(uint64_t v) { int n = 0; while (v) { n++; v >>= 1; } return n; }
static uint32_t clampe(int e) { return e < 0 ? 0u : e > 255 ? 255u : (uint32_t)e; }

/* one lane: a, b, c with the relations that matter */
static void sp_lane(uint32_t* a, uint32_t* b, uint32_t* c)
{
    *a = sp_operand(); *b = sp_operand(); *c = sp_operand();
    switch (rnd() % 14u) {
    case 0: *b = *a ^ 0x80000000u; break;                                           /* exact cancellation in fa/fs */
    case 1: *c = *a ^ (rnd() & 0x80000001u); break;                                 /* equal magnitude (+-1 ulp) */
    case 2: *b = (*a & 0xFF800000u) | (rnd() & 0x7FFFFFu); break;                   /* equal exponents */
    case 3: { const uint32_t e = (*a >> 23) & 0xFFu, g = rnd() % 64u;               /* near exponent gaps */
              if (e > g) *b = (rnd() & 0x80000000u) | ((e - g) << 23) | (rnd() & 0x7FFFFFu); } break;
    case 4: { const uint32_t e = (*a >> 23) & 0xFFu, g = 22u + rnd() % 5u;          /* gap 22..26: the 24-bit boundary */
              if (e > g) *b = (rnd() & 0x80000000u) | ((e - g) << 23) | (rnd() & 0x7FFFFFu); } break;
    case 5: case 6: case 7: case 8: {                                               /* a*b + c at a rounding boundary */
        const int sparse = (rnd() % 3u) == 0;
        const int ea = 60 + (int)(rnd() % 130u), eb = 60 + (int)(rnd() % 130u);
        uint32_t fa = rnd() & 0x7FFFFFu, fb = rnd() & 0x7FFFFFu;
        if (sparse) { fa &= 0x7FF000u; fb &= 0x7FF000u; }                           /* product exact in 24 bits */
        const uint64_t ma = 0x800000u | fa, mb = 0x800000u | fb, P = ma * mb;
        const int top = bitlen64(P);
        const uint64_t T = P >> (top - 24);                                          /* truncated product, 24 bits */
        const int be = top + ea + eb - 174;
        const uint32_t sa = rnd() & 0x80000000u, sb = rnd() & 0x80000000u, sp = sa ^ sb;
        *a = sa | ((uint32_t)ea << 23) | fa; *b = sb | ((uint32_t)eb << 23) | fb;
        switch (rnd() % 5u) {
        case 0: *c = (sp ^ 0x80000000u) | (clampe(be) << 23) | (uint32_t)(T & 0x7FFFFFu); break;       /* c = -trunc(p) */
        case 1: *c = ((sp ^ 0x80000000u) | (clampe(be) << 23) | (uint32_t)(T & 0x7FFFFFu)) + (rnd() % 5u) - 2u; break;
        case 2: *c = (rnd() & 0x80000000u) | (clampe(be - 24) << 23); break;                           /* half an ulp */
        case 3: *c = (rnd() & 0x80000000u) | (clampe(be - 23 - (int)(rnd() % 3u)) << 23) | (rnd() & 0x7FFFFFu); break;
        default: *c = sp | (clampe(be) << 23) | (uint32_t)(T & 0x7FFFFFu); break;                       /* c = +trunc(p) */
        }
    } break;
    default: break;
    }
}

/* ---------------------------------------------------------------- bookkeeping */
static unsigned long long g_total_lanes, g_total_bad;
static int g_failed_checks;
#define SHOW 5
static const char* k_sp[6] = { "spu_fa", "spu_fs", "spu_fm", "spu_fma", "spu_fms", "spu_fnms" };

static u128 sp_helper(int op, u128 a, u128 b, u128 c)
{
    switch (op) {
    case 0: return spu_fa(a, b);
    case 1: return spu_fs(a, b);
    case 2: return spu_fm(a, b);
    case 3: return spu_fma(a, b, c);
    case 4: return spu_fms(a, b, c);
    default: return spu_fnms(a, b, c);
    }
}
static u128 sp_ref(int op, u128 a, u128 b, u128 c)
{
    switch (op) {
    case 0: return spu_fa_ref(a, b);
    case 1: return spu_fs_ref(a, b);
    case 2: return spu_fm_ref(a, b);
    case 3: return spu_fma_ref(a, b, c);
    case 4: return spu_fms_ref(a, b, c);
    default: return spu_fnms_ref(a, b, c);
    }
}

static void run_sp(int op, unsigned long long n)
{
    unsigned long long bad = 0;
    rng = SEED ^ (0x1000193ull * (uint64_t)(op + 1));
    for (unsigned long long i = 0; i < n; i++) {
        u128 a, b, c;
        for (int k = 0; k < 4; k++) sp_lane(&a._u32[k], &b._u32[k], &c._u32[k]);
        const u128 got = sp_helper(op, a, b, c);
        const u128 want = sp_ref(op, a, b, c);
        for (int k = 0; k < 4; k++)
            if (got._u32[k] != want._u32[k] && bad++ < SHOW)
                printf("  MISMATCH %s vec %llu lane %d: a=%08X b=%08X c=%08X got=%08X expected=%08X\n", k_sp[op], i, k,
                       a._u32[k], b._u32[k], c._u32[k], got._u32[k], want._u32[k]);
    }
    printf("%s: %llu vectors, %llu lanes, mismatches %llu\n", k_sp[op], n, 4 * n, bad);
    g_total_lanes += 4 * n; g_total_bad += bad;
}

/* ---------------------------------------------------------------- double precision */
static uint64_t dp_operand(void)
{
    const uint64_t s = (uint64_t)(rnd() & 1u) << 63, f = rnd64() & 0xFFFFFFFFFFFFFull;
    switch (rnd() % 14u) {
    case 0: case 1: return s | ((uint64_t)(1u + rnd() % 2045u) << 52) | f;          /* ordinary */
    case 2: return s | ((uint64_t)(900u + rnd() % 250u) << 52) | f;                 /* around the float range */
    case 3: return s | (f ? f : 1u);                                                /* double denormal */
    case 4: return s;                                                               /* +-0 */
    case 5: return s | ((uint64_t)(1u + rnd() % 3u) << 52) | f;                     /* bottom exponents */
    case 6: return s | ((uint64_t)(2044u + rnd() % 3u) << 52) | f;                  /* top exponents (incl. 2046/2047) */
    case 7: return s | ((uint64_t)(rnd() % 2 ? 1022u : 1023u + rnd() % 2u) << 52) | f;
    case 8: {                                                                       /* float tie / near-tie: low 29 bits */
        const uint64_t e = 874u + rnd() % 300u, hi = rnd64() & 0xFFFFFFull;          /* float denormals .. float overflow */
        static const uint64_t low[] = { 0x10000000ull, 0x0FFFFFFFull, 0x10000001ull, 0x00000000ull, 0x1FFFFFFFull, 0x00000001ull };
        return s | (e << 52) | (hi << 29) | low[rnd() % 6u]; }
    case 9: {                                                                       /* float exponent range, exact ties */
        const uint64_t e = 897u + rnd() % 254u, hi = rnd64() & 0x7FFFFFull;
        return s | (e << 52) | (hi << 29) | 0x10000000ull; }
    case 10: return rnd64();                                                        /* raw bits */
    case 11: return s | ((uint64_t)(0x380u + rnd() % 3u) << 52) | f;                /* float-denormal boundary (2^-127 .. ) */
    case 12: return s | ((uint64_t)(0x47Eu + rnd() % 3u) << 52) | (rnd() & 1 ? 0xFFFFFFFE0000000ull & 0xFFFFFFFFFFFFFull : f); /* float max edge */
    default: return s | ((uint64_t)(1023u - 60u + rnd() % 120u) << 52) | f;
    }
}
static void dp_set(u128* v, int lane, uint64_t d) { v->_u32[lane * 2] = (uint32_t)(d >> 32); v->_u32[lane * 2 + 1] = (uint32_t)d; }
static uint64_t dp_get(u128 v, int lane) { return ((uint64_t)v._u32[lane * 2] << 32) | v._u32[lane * 2 + 1]; }

static const char* k_dp[5] = { "spu_dfa", "spu_dfs", "spu_dfm", "spu_dfma", "spu_frds" };
/* mode 0: the wrapper; mode 1: the bare op (*_h_) */
static __declspec(noinline) u128 dp_call(int op, int bare, u128 a, u128 b, u128 c)
{
    __asm__ volatile("" : "+m"(a), "+m"(b), "+m"(c) :: "memory");
    u128 r;
    switch (op) {
    case 0: r = bare ? spu_dfa_h_(a, b) : spu_dfa(a, b); break;
    case 1: r = bare ? spu_dfs_h_(a, b) : spu_dfs(a, b); break;
    case 2: r = bare ? spu_dfm_h_(a, b) : spu_dfm(a, b); break;
    case 3: r = bare ? spu_dfma_h_(a, b, c) : spu_dfma(a, b, c); break;
    default: r = bare ? spu_frds_h_(a) : spu_frds(a); break;
    }
    __asm__ volatile("" : "+m"(r) :: "memory");
    return r;
}
static unsigned long long g_power_diff, g_power_vecs;

static void run_dp(int op, unsigned long long n)
{
    unsigned long long bad = 0, csr_bad = 0, power = 0;
    rng = SEED ^ (0x2000193ull * (uint64_t)(op + 11));
    for (unsigned long long i = 0; i < n; i++) {
        u128 a, b, c;
        for (int k = 0; k < 2; k++) {
            uint64_t x = dp_operand(), y = dp_operand(), z = dp_operand();
            switch (rnd() % 8u) {
            case 0: y = x ^ (1ull << 63); break;                                   /* cancellation */
            case 1: z = x ^ (rnd() & 1u ? 1ull << 63 : (1ull << 63) | 1u); break;
            case 2: y = (x & 0xFFF0000000000000ull) | (rnd64() & 0xFFFFFFFFFFFFFull); break;  /* equal exponents */
            case 3: { const uint64_t e = (x >> 52) & 0x7FFu, g = rnd() % 70u;
                      if (e > g) y = (rnd64() & (1ull << 63)) | ((e - g) << 52) | (rnd64() & 0xFFFFFFFFFFFFFull); } break;
            default: break;
            }
            dp_set(&a, k, x); dp_set(&b, k, y); dp_set(&c, k, z);
        }
        /* reference: the same helper on a thread with MXCSR 0x1F80 (the mark cleared, as on a thread outside the mode) */
        _mm_setcsr(0x1F80u); spu__rz_mark(0);
        const u128 want = dp_call(op, 0, a, b, c);
        const u128 bare_rn = want;
        (void)bare_rn;
        /* under the SPU float mode: the wrapper, flags cleared first, MXCSR read straight after */
        _mm_setcsr(SPU_MXCSR_RZFZ); spu__rz_mark(1);
        const u128 got = dp_call(op, 0, a, b, c);
        const unsigned after = _mm_getcsr();
        if (after != SPU_MXCSR_RZFZ) {
            if (csr_bad++ < SHOW) printf("  MXCSR after %s vec %llu: 0x%04X, expected 0xFFC0\n", k_dp[op], i, after);
            _mm_setcsr(SPU_MXCSR_RZFZ);
        }
        /* power check: the bare op under 0xFFC0 */
        const u128 bare = dp_call(op, 1, a, b, c);
        _mm_setcsr(SPU_MXCSR_RZFZ);
        g_power_vecs++;
        if (memcmp(&bare, &want, 16) != 0) { power++; g_power_diff++; }
        for (int k = 0; k < 2; k++)
            if (dp_get(got, k) != dp_get(want, k) && bad++ < SHOW)
                printf("  MISMATCH %s vec %llu dword %d: a=%016llX b=%016llX c=%016llX got=%016llX expected=%016llX\n", k_dp[op], i, k,
                       (unsigned long long)dp_get(a, k), (unsigned long long)dp_get(b, k), (unsigned long long)dp_get(c, k),
                       (unsigned long long)dp_get(got, k), (unsigned long long)dp_get(want, k));
    }
    printf("%s: %llu vectors, mismatches %llu, MXCSR != 0xFFC0 after the call: %llu, bare op differs under 0xFFC0: %llu\n",
           k_dp[op], n, bad, csr_bad, power);
    g_total_lanes += 2 * n; g_total_bad += bad + csr_bad;
}

int main(int argc, char** argv)
{
    const unsigned long long nsp = argc > 1 ? strtoull(argv[1], 0, 10) : 1000000ull;
    const unsigned long long ndp = argc > 2 ? strtoull(argv[2], 0, 10) : 100000ull;
    unsigned short cw0; __asm__ volatile("fnstcw %0" : "=m"(cw0));
    const unsigned csr0 = _mm_getcsr();
    const int mark0 = (cw0 & SPU_X87_RZ_MARK) != 0;
    printf("test_spu_assume_rz: seed 0x%016llX, SPU_ASSUME_RZ=%s, sp vectors/op %llu, dp vectors/op %llu\n",
           (unsigned long long)SEED,
#if defined(SPU_ASSUME_RZ) && SPU_ASSUME_RZ
           "1",
#else
           "off",
#endif
           nsp, ndp);
    /* enter the mode the way spu_float_mode_enter / spu_float_flag_sync do */
    _mm_setcsr(SPU_MXCSR_RZFZ);
    spu__rz_mark(1);
    if (!spu__xv_rz() || !spu__x8_rz()) { fprintf(stderr, "not in the SPU float mode\n"); return 1; }
    for (int op = 0; op < 6; op++) run_sp(op, nsp);
    for (int op = 0; op < 5; op++) run_dp(op, ndp);
    /* the dp runs switch the mode per vector; leave it set the way it was entered */
    _mm_setcsr(SPU_MXCSR_RZFZ); spu__rz_mark(1);
    printf("power check: %llu of %llu double-precision vectors give different bits from the bare op under MXCSR 0xFFC0\n",
           g_power_diff, g_power_vecs);
    if (g_power_diff == 0) { printf("FAIL: power check - the double-precision vectors cannot detect a missing mode switch\n"); g_failed_checks++; }
#if defined(SPU_ASSUME_RZ) && SPU_ASSUME_RZ
    {   /* with the mark cleared (and MXCSR still 0xFFC0) the helpers still answer "in the mode" */
        spu__rz_mark(0);
        const int x8 = spu__x8_rz(), xv = spu__xv_rz();
        const unsigned csr = _mm_getcsr() & 0xFFC0u;
        spu__rz_mark(1);
        printf("SPU_ASSUME_RZ direct check (mark cleared, MXCSR 0x%04X): spu__x8_rz()=%d spu__xv_rz()=%d -> %s\n", csr, x8, xv,
               (x8 == 1 && xv == 1) ? "ok" : "FAIL");
        if (!(x8 == 1 && xv == 1)) g_failed_checks++;
    }
#else
    printf("SPU_ASSUME_RZ direct check: not compiled (built without -DSPU_ASSUME_RZ=1)\n");
#endif
    const unsigned csr_end = _mm_getcsr() & 0xFFC0u;
    printf("total: %llu lanes checked, mismatches %llu, failed checks %d\n", g_total_lanes, g_total_bad, g_failed_checks);
    printf("MXCSR after: 0x%04X\n", csr_end);
    if (csr_end != SPU_MXCSR_RZFZ) g_failed_checks++;
    /* leave: restore MXCSR and the x87 mark as found */
    spu__rz_mark(mark0);
    _mm_setcsr(csr0);
    if (g_total_bad || g_failed_checks) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
