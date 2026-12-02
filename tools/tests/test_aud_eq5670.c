/* test_aud_eq5670.c - offline harness for the socepdideq block loop LS 0x5670: the lifted loop as it is (reference, extracted by
 * tools/tests/extract_aud_eq5670.py, ending in the lifted exit copies 0x5770 and an empty 0x57A0) against the same loop with the
 * hook text of tools/native_audeq5670_hook.py behind its label (eq_hooked) calling the production code
 * (tools/tests/aud_leaf_new_eq5670.c = gt6_native_audeq5670.c). Runs on a thread in the SPU float mode (MXCSR round toward zero +
 * flush, the x87 mark set - the same two lines the runtime uses). Compared after each call: ALL 128 registers (all four lanes), the
 * whole 256 KB LS, pc - not a liveness guess.
 *   build: tools\tests\build_aud_eq5670.cmd <dir>
 *   run:   <dir>\test_aud_eq5670.exe bench              cycles per call, reference vs hooked
 *          <dir>\test_aud_eq5670.exe fuzz [calls]       differential fuzz (default 1000000 random calls + edge sweeps)
 */
#include <windows.h>
#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "audio_isa.h"

SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
spu_context* trace_ctx;
uint64_t trace_hash;
unsigned trace_calls;
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}

void gt6_socepdideq_04c00_spu_func_00005670(spu_context* ctx);   /* the lifted loop: reference */
void eq_hooked(spu_context* ctx);                                /* the same loop behind the hook */
extern unsigned long long g_audeq5670_stat[10];

static spu_context ctxA, ctxB;
static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)(rng >> 16); }
static double rfrac(void) { return (double)(rnd() & 0xFFFFFF) / 8388608.0 - 1.0; }       /* -1 .. 1 */
static uint32_t fbits(double d) { float f = (float)d; uint32_t u; memcpy(&u, &f, 4); return u; }

/* operand classes of test_spu_fix_vec.c */
static uint32_t operand(void)
{
    const uint32_t s = rnd() & 0x80000000u, f = rnd() & 0x7FFFFFu;
    switch (rnd() % 12u) {
    case 0: case 1: return s | 0x7F800000u | f;
    case 2: return s | f;
    case 3: return s | (rnd() % 3u ? 0u : 1u);
    case 4: return s | ((240u + rnd() % 16u) << 23) | f;
    case 5: return s | ((1u + rnd() % 12u) << 23) | f;
    case 6: return rnd();
    case 7: return s | (0xFFu << 23) | 0x7FFFFFu;
    default: return s | ((1u + rnd() % 254u) << 23) | f;
    }
}
static const uint32_t ALPHA[12] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u,
                                    0x00800000u, 0x80800000u, 0x40000000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x007FFFFFu };
static uint32_t zalpha(void) { return ALPHA[rnd() % 12u]; }
static const uint32_t PL[10] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u, 0x00800000u, 0x80800000u, 0x40000000u, 0x007FFFFFu };
/* an operand that is never at or above FLT_MAX in magnitude and never of biased exponent 255: zeros of both signs, denormals, tiny, huge-but-plain */
static int g_mild;                                                      /* class 9: mostly mild values, so the native path finishes and its zero / denormal handling runs */
static uint32_t plain_operand(void)
{
    const uint32_t s = rnd() & 0x80000000u, f = rnd() & 0x7FFFFFu;
    if (g_mild) switch (rnd() % 5u) {
        case 0: return PL[rnd() % 10u];
        case 1: return s | f;
        case 2: return s | ((1u + rnd() % 14u) << 23) | f;
        default: return s | ((110u + rnd() % 25u) << 23) | f;
    }
    switch (rnd() % 9u) {
    case 0: return PL[rnd() % 10u];
    case 1: return s | f;                                               /* denormal / zero */
    case 2: return s | ((1u + rnd() % 14u) << 23) | f;                  /* tiny */
    case 3: return s | ((90u + rnd() % 80u) << 23) | f;                 /* around 1 .. large: products reach the limit */
    case 4: return s | ((200u + rnd() % 54u) << 23) | f;                /* huge */
    default: return s | ((100u + rnd() % 50u) << 23) | f;
    }
}

static void setw(uint32_t addr, uint32_t v)
{
    addr &= SPU_LS_MASK; v = __builtin_bswap32(v);
    for (uint32_t i = 0; i < 4; i++) {
        const uint8_t b = (uint8_t)(v >> (8 * i));
        ctxA.ls[(addr + i) & SPU_LS_MASK] = b; ctxB.ls[(addr + i) & SPU_LS_MASK] = b;
    }
}

typedef struct { uint32_t base, N, k0; int cls; } Case;
static Case cs;
static unsigned long long g_ls_mism, g_reg_mism, g_calls, g_full, g_class_calls[11], g_class_full[11], g_iters, g_reg_diff[128];
static unsigned fails_printed;

/* the real constants of the loop (the ilhu / iohl pairs of 0x54D0..), as bits */
static const uint32_t C88 = 0x3FC47EF8u, C87 = 0xC02C44C0u, C86 = 0x3F9964EFu, C85 = 0xBFD86786u, C84 = 0x3F3B83DCu, C83 = 0xBFFEB9DFu,
                      C82 = 0x3F7D755Fu, C90 = 0xC0000000u;
static float fb(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
static void setq(int r, uint32_t v0, uint32_t v1, uint32_t v2, uint32_t v3)
{
    ctxA.gpr[r]._u32[0] = v0; ctxA.gpr[r]._u32[1] = v1; ctxA.gpr[r]._u32[2] = v2; ctxA.gpr[r]._u32[3] = v3;
}
static void splat(int r, uint32_t v) { setq(r, v, v, v, v); }
static void jitter(int r, double rel)       /* every lane of r * (1 + rel * rfrac) */
{
    for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = fbits((double)fb(ctxA.gpr[r]._u32[l]) * (1.0 + rel * rfrac()));
}

/* class: 0 realistic (the loop's real constants, splat, stable stage 3, audio-like data), 1 realistic with lane-different
 * coefficients / states, 2 operand() data, 3 operand() constants / states / accumulators + mixed data, 4 tiny / huge data and
 * unstable coefficients, 5 zero alphabet everywhere, 6 structure stress (r30 not 0, r23 unaligned / near the LS end, N large),
 * 7 canonical realistic call (fall-back rate), 8 blown-up state (large but plain) */
static void build_case(int cls, uint32_t forceN)
{
    memset(&cs, 0, sizeof cs); cs.cls = cls;
    g_mild = (cls == 9) ? (rnd() % 10u < 8u) : 0;
    uint32_t n = 1 + rnd() % 40u;
    { const uint32_t k = rnd() % 100u; if (k < 20) { static const uint32_t e[] = { 1, 2, 3, 4, 7, 8, 9, 15, 16, 17, 31, 32, 33, 64, 65, 100, 255, 256 }; n = e[rnd() % 18u]; } }
    if (cls == 7) n = 64;
    if (forceN) n = forceN;
    cs.N = n;
    uint32_t base = 0x1000u + 16u * (rnd() % 0x2000u);
    if (cls == 6) {
        const uint32_t k = rnd() % 100u;
        if (k < 20) base = 0x40000u - 32u * (1 + rnd() % 70u);                                /* the end of the LS: N blocks may not fit */
        else if (k < 30) base = 0x3FFE0u - 32u * (rnd() % 3u);
        else if (k < 35) base = 0x3F000u + 16u * (rnd() % 64u);
        else if (k < 40) base = 16u * (rnd() % 8u);
        else if (k < 45) base = 0x40000u + 16u * (rnd() % 100u);                              /* r23 beyond the LS: masked */
    }
    if (cls == 6 && rnd() % 3u == 0) base += rnd() % 16u;                                    /* r23 misaligned */
    cs.base = base;
    cs.k0 = 0;
    if (cls == 6 && rnd() % 3u == 0) cs.k0 = rnd();                                          /* r30 not 0: N = r81 - r30 mod 2^32 */
    if (cls == 6 && rnd() % 12u == 0) cs.N = 4090u + rnd() % 12u;                            /* around the 4096 limit */
    if (cls == 6 && rnd() % 12u == 0 && base + 32u * cs.N > SPU_LS_SIZE) cs.N = 1 + rnd() % 8u;
}

static void fill_data(int cls, uint32_t N, uint32_t base)
{
    const double amp = ldexp(1.0, -14 + (int)(rnd() % 15u)) * (0.5 + 0.5 * fabs(rfrac())), w = 0.02 + 3.0 * fabs(rfrac()), ph = 6.28 * rfrac();
    const double w2 = 0.02 + 3.0 * fabs(rfrac());
    for (uint32_t b = 0; b < N + 1u && b < 5000u; b++) {
        const uint32_t k = rnd() % 100u;
        const uint32_t A = base + 32u * b;
        if (A >= 0x40000u + 0x2000u) break;
        const int sil = ((cls == 0 || cls == 1 || cls == 7 || cls == 8) && k < 15);
        const int den = ((cls == 0 || cls == 1 || cls == 7) && k >= 15 && k < 19);
        for (int j = 0; j < 8; j++) {
            uint32_t v;
            const uint32_t m = b * 8u + (uint32_t)j;
            if (sil) v = (rnd() % 8u == 0) ? 0x80000000u : 0u;
            else if (den) v = rnd() % 2u ? (rnd() & 0x807FFFFFu) : 0u;
            else switch (cls) {
                case 2: v = operand(); break;
                case 3: v = (rnd() % 3u == 0) ? operand() : fbits(amp * sin(w * m + ph)); break;
                case 4: if (rnd() % 2u) v = (rnd() & 0x80000000u) | ((1u + rnd() % 30u) << 23) | (rnd() & 0x7FFFFFu);
                        else v = (rnd() & 0x80000000u) | ((200u + rnd() % 55u) << 23) | (rnd() & 0x7FFFFFu); break;
                case 5: v = zalpha(); break;
                case 8: v = fbits(1e30 * rfrac()); break;
                case 9: v = (rnd() % 2u) ? plain_operand() : fbits(amp * sin(w * m + ph)); break;
                default: v = fbits(amp * sin(w * m + ph) + 0.5 * amp * sin(w2 * m) + amp * 0.02 * rfrac()); break;
            }
            setw(A + 4u * (uint32_t)j, v);
        }
    }
}

static void apply_regs(void)
{
    /* random garbage first, then the structure */
    for (int r = 0; r < 128; r++)
        for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001);
    const int cls = cs.cls;
    /* constants */
    splat(88, C88); splat(87, C87); splat(86, C86); splat(85, C85); splat(84, C84); splat(83, C83); splat(82, C82); splat(90, C90);
    /* stage 3: a stable biquad pair e f (poles radius rr), g h i free */
    for (int chain = 0; chain < 2; chain++) {
        const double rr = 0.3 + 0.69 * fabs(rfrac()), th = 3.1 * fabs(rfrac());
        const uint32_t e = fbits(-2.0 * rr * cos(th)), f = fbits(rr * rr), g = fbits(2.0 * rfrac()), h = fbits(2.0 * rfrac()), i = fbits(1.0 + 0.5 * rfrac());
        const int re = chain ? 42 : 41, rf = chain ? 47 : 46, rg = chain ? 37 : 40, rh = chain ? 44 : 43, ri = chain ? 48 : 45;
        splat(re, e); splat(rf, f); splat(rg, g); splat(rh, h); splat(ri, i);
    }
    /* states and accumulators */
    const double sa = ldexp(1.0, -10 + (int)(rnd() % 10u));
    static const int st[12] = { 22, 21, 13, 12, 20, 18, 26, 24, 19, 16, 27, 25 };
    for (int i = 0; i < 12; i++) splat(st[i], fbits(sa * rfrac()));
    if (cls == 1 || cls == 8) for (int i = 0; i < 12; i++) for (int l = 0; l < 4; l++) ctxA.gpr[st[i]]._u32[l] = fbits(sa * rfrac() * (cls == 8 ? 1e20 : 1.0));
    static const int ac[10] = { 39, 32, 38, 34, 33, 31, 36, 28, 35, 29 };
    for (int i = 0; i < 10; i++) splat(ac[i], (rnd() % 4u) ? 0u : fbits(sa * rfrac()));
    if (cls == 1) { for (int r = 0; r < 8; r++) { static const int rc[8] = { 88, 87, 86, 85, 84, 83, 82, 90 }; jitter(rc[r], 0.05); } for (int r = 37; r <= 48; r++) if (r != 38 && r != 39) jitter(r, 0.5); }
    if (cls == 0 || cls == 7) { for (int r = 0; r < 8; r++) { static const int rc[8] = { 88, 87, 86, 85, 84, 83, 82, 90 }; if (rnd() % 8u == 0) splat(rc[r], fbits((double)fb(ctxA.gpr[rc[r]]._u32[0]) * (1.0 + 0.002 * rfrac()))); } }
    if (cls == 7) { for (int i = 0; i < 12; i++) splat(st[i], fbits(1e-3 * rfrac())); for (int i = 0; i < 10; i++) splat(ac[i], 0u); }
    if (cls == 3) {
        static const int cr[40] = { 85, 84, 88, 87, 86, 83, 82, 90, 41, 42, 46, 47, 40, 37, 43, 44, 45, 48, 22, 21, 13, 12, 20, 18, 26, 24, 19, 16, 27, 25, 39, 32, 38, 34, 33, 31, 36, 28, 35, 29 };
        for (int i = 0; i < 40; i++) for (int l = 0; l < 4; l++) if (rnd() % 5u == 0) ctxA.gpr[cr[i]]._u32[l] = operand();
    }
    if (cls == 4) {
        static const int cr[18] = { 85, 84, 88, 87, 86, 83, 82, 90, 41, 42, 46, 47, 40, 37, 43, 44, 45, 48 };
        for (int i = 0; i < 18; i++) if (rnd() % 3u == 0) splat(cr[i], fbits(ldexp(rfrac(), -3 + (int)(rnd() % 12u))));      /* unstable / big gains */
        if (rnd() % 3u == 0) for (int i = 0; i < 12; i++) splat(st[i], fbits(ldexp(rfrac(), 60 + (int)(rnd() % 60u)) ));
    }
    if (cls == 9) {
        static const int cr[40] = { 85, 84, 88, 87, 86, 83, 82, 90, 41, 42, 46, 47, 40, 37, 43, 44, 45, 48, 22, 21, 13, 12, 20, 18, 26, 24, 19, 16, 27, 25, 39, 32, 38, 34, 33, 31, 36, 28, 35, 29 };
        const unsigned pr = 1u + rnd() % 4u;
        for (int i = 0; i < 40; i++) if (rnd() % 6u < pr) { if (rnd() % 2u) splat(cr[i], plain_operand()); else for (int l = 0; l < 4; l++) ctxA.gpr[cr[i]]._u32[l] = plain_operand(); }
    }
    if (cls == 5) {
        static const int cr[40] = { 85, 84, 88, 87, 86, 83, 82, 90, 41, 42, 46, 47, 40, 37, 43, 44, 45, 48, 22, 21, 13, 12, 20, 18, 26, 24, 19, 16, 27, 25, 39, 32, 38, 34, 33, 31, 36, 28, 35, 29 };
        for (int i = 0; i < 40; i++) for (int l = 0; l < 4; l++) if (rnd() % 3u == 0) ctxA.gpr[cr[i]]._u32[l] = zalpha();
    }
    /* pointer, counters */
    const uint32_t k0 = cs.k0;
    for (int l = 0; l < 4; l++) ctxA.gpr[30]._u32[l] = (l == 0) ? k0 : ((rnd() % 2u) ? k0 : rnd());
    for (int l = 0; l < 4; l++) ctxA.gpr[81]._u32[l] = (l == 0) ? k0 + cs.N : ((rnd() % 2u) ? k0 + cs.N : rnd());
    for (int l = 0; l < 4; l++) ctxA.gpr[23]._u32[l] = (l == 0) ? cs.base : rnd();
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
}

static u128 pre[128];
static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d N %u base %08X k0 %08X\n", why, cs.cls, cs.N, cs.base, cs.k0);
    if (getenv("AUD_DBG")) {
        static const int rr[4] = { 28, 29, 35, 36 };
        for (int i = 0; i < 4; i++) fprintf(stderr, "  pre r%d %08X %08X %08X %08X\n", rr[i], pre[rr[i]]._u32[0], pre[rr[i]]._u32[1], pre[rr[i]]._u32[2], pre[rr[i]]._u32[3]);
        for (uint32_t w = 0; w < 16 && w < cs.N * 8u; w++) { uint32_t v; memcpy(&v, ctxA.ls + ((cs.base & SPU_LS_MASK & ~15u) + 4 * w), 4); fprintf(stderr, " x%u=%08X", w, __builtin_bswap32(v)); }
        fprintf(stderr, "\n");
    }
}

static void run_ref(spu_context* c) { trace_ctx = c; c->pc = 0; c->steps = 1000; c->host_depth = 1; gt6_socepdideq_04c00_spu_func_00005670(c); }
static void run_new(spu_context* c) { trace_ctx = c; c->pc = 0; c->steps = 1000; c->host_depth = 1; eq_hooked(c); }

static void compare(const char* tag)
{
    if (ctxA.pc != ctxB.pc) { g_reg_mism++; if (fails_printed++ < 20) print_case("pc"); }
    if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE)) {
        g_ls_mism++;
        if (fails_printed++ < 20) print_case("LS");
        memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
    }
    int bad = 0;
    for (int r = 0; r < 128; r++)
        if (memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16)) {
            g_reg_diff[r]++; bad = 1;
            if (fails_printed < 20) {
                fprintf(stderr, "  r%d ref %08X %08X %08X %08X  native %08X %08X %08X %08X\n", r, ctxA.gpr[r]._u32[0], ctxA.gpr[r]._u32[1], ctxA.gpr[r]._u32[2], ctxA.gpr[r]._u32[3],
                        ctxB.gpr[r]._u32[0], ctxB.gpr[r]._u32[1], ctxB.gpr[r]._u32[2], ctxB.gpr[r]._u32[3]);
            }
        }
    if (bad) { g_reg_mism++; if (fails_printed++ < 20) print_case(tag); }
}

static void one_call(void)
{
    apply_regs();
    g_calls++; g_class_calls[cs.cls]++;
    const unsigned long long full0 = g_audeq5670_stat[0];
    memcpy(pre, ctxA.gpr, sizeof pre);
    run_ref(&ctxA);
    run_new(&ctxB);
    g_full += g_audeq5670_stat[0] - full0; g_class_full[cs.cls] += g_audeq5670_stat[0] - full0; g_iters += cs.N;
    compare("registers");
}

static void init_ctx(void)
{
    spu_context_init(&ctxA, 0); spu_context_init(&ctxB, 1);
    for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) { const uint32_t v = rnd() | (rnd() << 16); memcpy(ctxA.ls + i, &v, 4); }
    memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0; g_spu_ls_probe = 0; g_spu_smc_watch = 0; g_spu_ls_watch_n = 0;
}

static double tsc_hz(void)
{
    LARGE_INTEGER f, a, b; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a); const unsigned long long t0 = __rdtsc();
    do { QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 5 < f.QuadPart);
    return (double)(__rdtsc() - t0) * (double)f.QuadPart / (double)(b.QuadPart - a.QuadPart);
}
static int cmp_u64(const void* a, const void* b) { const unsigned long long x = *(const unsigned long long*)a, y = *(const unsigned long long*)b; return x < y ? -1 : x > y; }

static unsigned char savedA[SPU_LS_SIZE];
static u128 savedG[128];
static void bench_one(const char* name, int which, double hz, uint32_t n)
{
    enum { RUNS = 2000 };
    static unsigned long long t[RUNS];
    spu_context* c = &ctxA;
    for (int run = 0; run < RUNS + 100; run++) {
        memcpy(c->gpr, savedG, sizeof c->gpr);
        trace_ctx = c; c->pc = 0; c->steps = 1000; c->host_depth = 1;
        _mm_lfence(); const unsigned long long a = __rdtsc(); _mm_lfence();
        if (which == 0) gt6_socepdideq_04c00_spu_func_00005670(c); else eq_hooked(c);
        _mm_lfence(); const unsigned long long b = __rdtsc(); _mm_lfence();
        if (run >= 100) t[run - 100] = b - a;
    }
    qsort(t, RUNS, sizeof t[0], cmp_u64);
    printf("%-26s N=%4u median %9llu ticks = %9.0f ns = %7.1f ns / iteration = %6.1f ticks / iteration  (p10 %llu, p90 %llu)\n", name, n, t[RUNS / 2],
           (double)t[RUNS / 2] * 1e9 / hz, (double)t[RUNS / 2] * 1e9 / hz / n, (double)t[RUNS / 2] / n, t[RUNS / 10], t[RUNS * 9 / 10]);
}

int main(int argc, char** argv)
{
    /* the SPU float mode of the runtime: MXCSR RZ + FTZ/DAZ + the x87 mark */
    _mm_setcsr(SPU_MXCSR_RZFZ);
    { unsigned short cw; __asm__ volatile("fnstcw %0" : "=m"(cw)); cw |= SPU_X87_RZ_MARK; __asm__ volatile("fldcw %0" : : "m"(cw)); }
#if defined(SPU_FLOAT_RZ_BY_TLS)
    t_spu_float_rz = 1;
#endif
    init_ctx();
    const char* mode = argc > 1 ? argv[1] : "fuzz";
    if (!strcmp(mode, "bench")) {
        const double hz = tsc_hz();
        printf("TSC %.0f MHz\n", hz / 1e6);
        static const uint32_t Ns[] = { 16, 64, 256 };
        for (int ni = 0; ni < 3; ni++) {
            const uint32_t N = Ns[ni];
            build_case(7, N);
            apply_regs();
            fill_data(7, N, cs.base);
            memcpy(savedA, ctxA.ls, SPU_LS_SIZE); memcpy(savedG, ctxA.gpr, sizeof savedG);
            const unsigned long long f0 = g_audeq5670_stat[0];
            bench_one("lifted (reference)", 0, hz, N);
            bench_one("native (hooked)", 1, hz, N);
            printf("  native finished %llu of %d runs\n", g_audeq5670_stat[0] - f0, 2100);
        }
        return 0;
    }
    const unsigned long long n = argc > 2 ? strtoull(argv[2], 0, 10) : 1000000ull;
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    static const int clsw[10] = { 20, 10, 6, 6, 8, 4, 10, 10, 6, 20 };
    for (unsigned long long i = 0; i < n; i++) {
        int k = (int)(rnd() % 100u), cls = 0;
        for (; cls < 9; cls++) { if (k < clsw[cls]) break; k -= clsw[cls]; }
        if (getenv("AUD_CLASS")) cls = atoi(getenv("AUD_CLASS"));
        build_case(cls, 0);
        apply_regs();                                                                 /* registers first: the data fill reads nothing from them */
        fill_data(cls, cs.N, cs.base);
        memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
        { const unsigned long long f0 = g_audeq5670_stat[0];
          g_calls++; g_class_calls[cs.cls]++;
          memcpy(pre, ctxA.gpr, sizeof pre);
          memcpy(pre, ctxA.gpr, sizeof pre);
          run_ref(&ctxA); run_new(&ctxB);
          g_full += g_audeq5670_stat[0] - f0; g_class_full[cs.cls] += g_audeq5670_stat[0] - f0; g_iters += cs.N;
          compare("registers"); }
    }
    const unsigned long long rcalls = g_calls, rfull = g_full;
    unsigned long long cc[11], cn[11]; memcpy(cc, g_class_calls, sizeof cc); memcpy(cn, g_class_full, sizeof cn);
    const unsigned long long st_iters = g_audeq5670_stat[6];
    /* 2. edge sweep: zero alphabet over data words and a subset of constants / states, short calls */
    unsigned long long ecalls = 0;
    for (int a = 0; a < 12; a++) for (int b = 0; b < 12; b++) for (int c = 0; c < 12; c++) for (int d = 0; d < 12; d++) {
        build_case(5, 1 + (uint32_t)((a + b + c + d) % 5));
        apply_regs();
        const uint32_t A = cs.base;
        for (uint32_t blk = 0; blk < cs.N; blk++) for (int k = 0; k < 8; k++) setw(A + 32u * blk + 4u * (uint32_t)k, (k < 4 ? ALPHA[(a + k + (int)blk) % 12] : ALPHA[(b + k) % 12]));
        ctxA.gpr[22]._u32[0] = ALPHA[c]; ctxA.gpr[21]._u32[1] = ALPHA[d]; ctxA.gpr[13]._u32[2] = ALPHA[a]; ctxA.gpr[20]._u32[3] = ALPHA[b];
        ctxA.gpr[85]._u32[0] = ALPHA[(a + c) % 12]; ctxA.gpr[88]._u32[1] = ALPHA[(b + d) % 12]; ctxA.gpr[41]._u32[0] = ALPHA[(a + d) % 12];
        ctxA.gpr[39]._u32[1] = ALPHA[(c + d) % 12]; ctxA.gpr[36]._u32[2] = ALPHA[(a + b) % 12]; ctxA.gpr[29]._u32[3] = ALPHA[(c + b) % 12];
        memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
        g_calls++; g_class_calls[10]++;
        run_ref(&ctxA); run_new(&ctxB);
        compare("edge sweep");
        ecalls++;
    }
    /* 2b. the same sweep over the plain alphabet only (no FLT_MAX): the native path runs on every combination that stays in range */
    unsigned long long pcalls = 0, pfull = 0;
    for (int a = 0; a < 10; a++) for (int b = 0; b < 10; b++) for (int c = 0; c < 10; c++) for (int d = 0; d < 10; d++) for (int rep2 = 0; rep2 < 3; rep2++) {
        build_case(0, 1 + (uint32_t)((a + b + c + d + rep2) % 5));
        apply_regs();
        static const int cr[40] = { 85, 84, 88, 87, 86, 83, 82, 90, 41, 42, 46, 47, 40, 37, 43, 44, 45, 48, 22, 21, 13, 12, 20, 18, 26, 24, 19, 16, 27, 25, 39, 32, 38, 34, 33, 31, 36, 28, 35, 29 };
        for (int i = 0; i < 40; i++) for (int l = 0; l < 4; l++) { if (rnd() % 3u == 0) ctxA.gpr[cr[i]]._u32[l] = PL[rnd() % 10u]; else if (rnd() % 2u) ctxA.gpr[cr[i]]._u32[l] = fbits(rfrac() * 0.01); }
        const uint32_t A = cs.base;
        for (uint32_t blk = 0; blk < cs.N; blk++) for (int k = 0; k < 8; k++) setw(A + 32u * blk + 4u * (uint32_t)k, (k < 4 ? PL[(a + k + (int)blk) % 10] : PL[(b + k + rep2) % 10]));
        ctxA.gpr[22]._u32[0] = PL[c]; ctxA.gpr[21]._u32[1] = PL[d]; ctxA.gpr[13]._u32[2] = PL[a]; ctxA.gpr[20]._u32[3] = PL[b];
        ctxA.gpr[85]._u32[0] = PL[(a + c) % 10]; ctxA.gpr[88]._u32[1] = PL[(b + d) % 10]; ctxA.gpr[41]._u32[0] = PL[(a + d) % 10];
        ctxA.gpr[39]._u32[1] = PL[(c + d) % 10]; ctxA.gpr[36]._u32[2] = PL[(a + b) % 10]; ctxA.gpr[29]._u32[3] = PL[(c + b) % 10];
        memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
        const unsigned long long f0 = g_audeq5670_stat[0];
        g_calls++;
        run_ref(&ctxA); run_new(&ctxB);
        pfull += g_audeq5670_stat[0] - f0; compare("plain sweep");
        pcalls++;
    }
    /* 3. LS read diagnostics armed: the native path must decline (the lifted reads report to the diagnostics) */
    { unsigned long long before = g_audeq5670_stat[0];
      for (int i = 0; i < 200; i++) {
          build_case(0, 4 + (uint32_t)(i % 30)); apply_regs(); fill_data(0, cs.N, cs.base); memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
          g_spu_ls_rdiag = 0;           /* the diagnostics themselves are not armed here: only the gate value is forced */
          run_ref(&ctxA); run_new(&ctxB); compare("rdiag");
      }
      printf("rdiag section: native finished %llu of 200 (no diagnostics armed, so they are not declined)\n", g_audeq5670_stat[0] - before); }
    QueryPerformanceCounter(&t1);
    static const char* cname[11] = { "0 realistic", "1 lane-different coefficients", "2 operand() data", "3 operand() constants", "4 tiny / huge + unstable",
                                     "5 zero alphabet", "6 structure stress", "7 canonical realistic N=64", "8 blown-up state", "9 plain edge operands", "10 edge sweep" };
    printf("plain-alphabet sweep: %llu calls, finished natively %llu\n", pcalls, pfull);
    printf("random calls %llu (+ %llu edge-sweep), %.1f s\n", rcalls, ecalls, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart);
    for (int c = 0; c < 10; c++)
        printf("  class %-30s calls %9llu  finished natively %9llu (%5.1f %%)\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0);
    printf("random part: finished natively %llu of %llu calls (%.2f %%); iterations done natively: %llu\n", rfull, rcalls, 100.0 * (double)rfull / (double)rcalls, st_iters);
    printf("native decline counters: attempts %llu; skipped after a decline %llu; mode/gates %llu, range %llu, input out of range %llu, value out of range %llu\n",
           g_audeq5670_stat[5], g_audeq5670_stat[7], g_audeq5670_stat[1], g_audeq5670_stat[2], g_audeq5670_stat[3], g_audeq5670_stat[4]);
    printf("mismatches: LS %llu, registers / pc %llu   (calls compared: %llu)\n", g_ls_mism, g_reg_mism, g_calls);
    int any = 0; printf("registers that ever differed: ");
    for (int r = 0; r < 128; r++) if (g_reg_diff[r]) { printf("r%d:%llu ", r, g_reg_diff[r]); any = 1; }
    printf("%s\n", any ? "" : "none");
    if (g_ls_mism || g_reg_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
