/* test_eb57.c - offline harness for the graphics curve loop LS 0x4958 of job module eb5784355e56 ([GT6 0210]): the lifted
 * chain 0x4958 -> 0x4218 -> 0x49A4 -> ... -> exit 0x49AC (extracted by tools/tests/extract_eb57.py) against the production
 * hook gt6_native_eb57_4958 (gt6_native_eb57_4958.c, via eb57_new.c) followed by the same lifted chain. The whole context
 * is compared at the exit: the local store, all 128 registers, pc, the call depth, the image id, the trampoline.
 * Runs on a thread in the SPU float mode (MXCSR round toward zero + flush, the x87 mark set).
 *   build: tools\tests\build_eb57.cmd <dir>
 *   run:   <dir>\test_eb57.exe bench               lifted chain vs hook + chain by step count
 *          <dir>\test_eb57.exe fuzz [calls]        differential fuzz (default 1000000 random calls + edge sweep)
 */
#include <windows.h>
#include <intrin.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"

SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
uint32_t g_spu_depth_guard_limit = 4096;
spu_context* trace_ctx;
uint64_t trace_hash;
unsigned trace_calls;
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}
#undef spu_drain_call
void spu_drain_call(spu_context* ctx, uint32_t return_pc) { (void)ctx; (void)return_pc; }

void jobmod_eb5784355e56_e0030_spu_func_00004958(spu_context* ctx);
int gt6_native_eb57_4958(spu_context* ctx);
unsigned long long gt6_eb57_stat_get(int i);
void gt6_eb57_stat_clear(void);

static int exit_hits;
void jobmod_eb5784355e56_e0030_spu_func_000049AC(spu_context* ctx) { (void)ctx; exit_hits++; }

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
static uint32_t zalpha(void)
{
    static const uint32_t a[10] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u,
                                    0x00800000u, 0x80800000u, 0x40000000u, 0x7F7FFFFFu };
    return a[rnd() % 10u];
}
static uint32_t gval(void) { return (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001); }       /* garbage lane */

static unsigned long long g_ls_mism, g_reg_mism, g_misc_mism, g_calls, g_native, g_steps_native;
static unsigned long long g_reg_hist[128], g_class_calls[8], g_class_native[8];
static int g_cls, g_fixvec;
static unsigned fails_printed;

static uint32_t rcoef(int cls)
{
    switch (cls) {
    case 0: case 1: case 6: case 7: return fbits(rfrac() * (rnd() % 4u ? 64.0 : 0.01));
    case 2: return (rnd() % 2u) ? operand() : zalpha();
    case 3: return operand();
    case 4: return (rnd() & 0x80000000u) | (((rnd() % 3u == 0) ? 200u + rnd() % 54u : (rnd() % 2u ? 1u + rnd() % 40u : 110u + rnd() % 30u)) << 23) | (rnd() & 0x7FFFFFu);
    default: return (rnd() % 3u) ? fbits(rfrac() * 8.0) : zalpha();
    }
}

/* build ctxA's registers for one case, copy to ctxB. cls: 0 realistic, 1 realistic + fractional / nonzero start,
 * 2 edge coefficients, 3 operand() everywhere, 4 tiny / huge magnitudes, 5 structure stress, 6 garbage lanes extended-range
 * with realistic lanes 0 / 1 (the game's case), 7 canonical (bench-like) */
static void build_case(int cls, int forceN)
{
    g_cls = cls;
    for (int r = 0; r < 128; r++) for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = gval();
    int N = 2 + (int)(rnd() % 40u);
    { const uint32_t k = rnd() % 100u;
      if (k < 10) { static const int e[] = { 1, 2, 3, 8, 9, 10, 16, 17, 33, 64, 65, 100, 255, 257 }; N = e[rnd() % 14u]; }
      else if (k < 12) N = 1000 + (int)(rnd() % 40u); }
    if (forceN) N = forceN;
    uint32_t w = fbits((double)N);
    if (cls == 1 || (cls == 5 && rnd() % 3u == 0)) w = fbits((double)N + (rnd() % 2u ? 0.5 : (rfrac() + 1.0)));
    if (cls == 5) { const uint32_t k = rnd() % 30u;
        if (k == 0) w = fbits(-(double)N); else if (k == 1) w = 0x7F800000u; else if (k == 2) w = 0x7FFFFFFFu; else if (k == 3) w = fbits(5000.0);
        else if (k == 4) w = 0u; else if (k == 5) w = 0x00000007u; else if (k == 6) w = fbits(1e30); else if (k == 7) w = 0x80000000u; }
    if (cls == 3) w = operand();
    /* the lifted loop must end: r80 stops growing at 2^24, so a positive count above that (Inf, NaN, extended range) never ends */
    if (!((w & 0x80000000u) || ((w >> 23) & 0xFFu) == 0 || (((w >> 23) & 0xFFu) < 150 && w < 0x46000000u))) w = fbits(5000.0);
    /* ... and the loop-carried counter must be able to reach it */
    ctxA.gpr[89]._u32[0] = w;
    if (cls == 7 || rnd() % 3u == 0) for (int l = 1; l < 4; l++) ctxA.gpr[89]._u32[l] = 0;     /* lanes 1-3 zero: frest(0) = extended range */
    if (cls == 6) for (int l = 1; l < 4; l++) ctxA.gpr[89]._u32[l] = (rnd() % 2u) ? 0u : operand();
    uint32_t s = 0;                                                                              /* r80 start */
    if ((cls == 1 || cls == 5) && rnd() % 2u) s = fbits((double)(rnd() % 6u));
    if (cls == 5 && rnd() % 12u == 0) s = fbits((double)(rnd() % 6u) + 0.5);
    if (cls == 5 && rnd() % 20u == 0) s = fbits(2000000.0);
    if (cls == 5 && rnd() % 20u == 0) s = 0x80000000u;
    for (int l = 0; l < 4; l++) ctxA.gpr[80]._u32[l] = (rnd() % 8u == 0 && cls != 7) ? (s ? s : fbits((double)(rnd() % 3u))) : s;
    for (int l = 0; l < 4; l++) ctxA.gpr[82]._u32[l] = 0x3F800000u;
    for (int l = 0; l < 4; l++) ctxA.gpr[81]._u32[l] = 0x00010203u;
    if (cls == 5) { const uint32_t k = rnd() % 25u;
        if (k == 0) ctxA.gpr[82]._u32[rnd() % 4u] = fbits(2.0); else if (k == 1) ctxA.gpr[81]._u32[rnd() % 4u] = 0x04050607u;
        else if (k == 2) for (int l = 0; l < 4; l++) ctxA.gpr[82]._u32[l] = 0x3F800001u; }
    /* the curve data: csflt-like small values in the Bezier points */
    for (int l = 0; l < 4; l++) {
        const int sm = (cls == 0 || cls == 1 || cls == 5 || cls == 6 || cls == 7);
        ctxA.gpr[83]._u32[l] = sm ? fbits((double)(int32_t)(rnd() % 400000u - 200000u) / 262144.0) : rcoef(cls);
        ctxA.gpr[84]._u32[l] = sm ? fbits((double)(int32_t)(rnd() % 400000u - 200000u) / 262144.0) : rcoef(cls);
        ctxA.gpr[91]._u32[l] = rcoef(cls); ctxA.gpr[93]._u32[l] = rcoef(cls); ctxA.gpr[95]._u32[l] = rcoef(cls);
    }
    if (cls == 6) for (int l = 2; l < 4; l++) { ctxA.gpr[83]._u32[l] = operand(); ctxA.gpr[84]._u32[l] = operand(); ctxA.gpr[91]._u32[l] = operand();
                                              ctxA.gpr[93]._u32[l] = operand(); ctxA.gpr[95]._u32[l] = operand(); }
    /* the pointer */
    uint32_t p = 0x1000u + 16u * (rnd() % 0x2800u);
    if (cls == 5) { const uint32_t k = rnd() % 100u;
        if (k < 15) p += 1u + rnd() % 3u; else if (k < 30) p += 4u * (rnd() % 4u);
        else if (k < 40) p = 0x40000u - 8u * (1u + rnd() % 60u) + 4u * (rnd() % 2u);
        else if (k < 45) p = 0xFFFFF000u + 8u * (rnd() % 100u); }
    else if (rnd() % 8u == 0) p += 8u;
    ctxA.gpr[85]._u32[0] = p;
    for (int l = 1; l < 4; l++) if (rnd() % 2u) ctxA.gpr[85]._u32[l] = ctxA.gpr[85]._u32[0];
    ctxA.host_depth = rnd() % 4u; ctxA.image_id = (int32_t)(rnd() % 3u); ctxA.module_img_a00 = 0; ctxA.irq_frame = 0;
    ctxA.int_enable = 0; ctxA.event_status = 0; ctxA.event_mask = 0;
    if (cls == 5 && rnd() % 25u == 0) { ctxA.int_enable = 1; ctxA.event_status = 1; ctxA.event_mask = 1; }
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
    ctxB.host_depth = ctxA.host_depth; ctxB.image_id = ctxA.image_id; ctxB.module_img_a00 = 0; ctxB.irq_frame = 0;
    ctxB.int_enable = ctxA.int_enable; ctxB.event_status = ctxA.event_status; ctxB.event_mask = ctxA.event_mask;
}

static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d fixvec %d r80 %08X r89 %08X %08X r82 %08X r85 %08X r83 %08X %08X r84 %08X %08X r91 %08X %08X r93 %08X %08X r95 %08X %08X\n",
            why, g_cls, g_fixvec, ctxA.gpr[80]._u32[0], ctxA.gpr[89]._u32[0], ctxA.gpr[89]._u32[1], ctxA.gpr[82]._u32[0], ctxA.gpr[85]._u32[0],
            ctxA.gpr[83]._u32[0], ctxA.gpr[83]._u32[1], ctxA.gpr[84]._u32[0], ctxA.gpr[84]._u32[1], ctxA.gpr[91]._u32[0], ctxA.gpr[91]._u32[1],
            ctxA.gpr[93]._u32[0], ctxA.gpr[93]._u32[1], ctxA.gpr[95]._u32[0], ctxA.gpr[95]._u32[1]);
}

static uintptr_t trampA, trampB;
static void run_ref(spu_context* c)
{
    exit_hits = 0; trace_ctx = c; c->pc = 0x4958; c->steps = 1000; g_spu_trampoline_fn = 0;
    jobmod_eb5784355e56_e0030_spu_func_00004958(c);
    trampA = (uintptr_t)g_spu_trampoline_fn; g_spu_trampoline_fn = 0;
}
static int run_new(spu_context* c)
{
    exit_hits = 0; trace_ctx = c; c->pc = 0x4958; c->steps = 1000; g_spu_trampoline_fn = 0;
    const int done = gt6_native_eb57_4958(c);
    jobmod_eb5784355e56_e0030_spu_func_00004958(c);
    trampB = (uintptr_t)g_spu_trampoline_fn; g_spu_trampoline_fn = 0;
    return done;
}

static void one_call(void)
{
    g_calls++; g_class_calls[g_cls]++;
    g_spu_fix_vec = g_fixvec;
    run_ref(&ctxA); const int hitsA = exit_hits;
    const int nat = run_new(&ctxB); const int hitsB = exit_hits;
    if (nat) { g_native++; g_steps_native += (unsigned long long)nat; g_class_native[g_cls]++; }
    if (hitsA != hitsB || ctxA.pc != ctxB.pc || ctxA.host_depth != ctxB.host_depth || ctxA.image_id != ctxB.image_id || trampA != trampB) {
        g_misc_mism++;
        if (fails_printed++ < 20) { print_case("exit/pc/depth"); fprintf(stderr, "  hits %d %d pc %X %X depth %u %u tramp %p %p\n", hitsA, hitsB, (unsigned)ctxA.pc, (unsigned)ctxB.pc, ctxA.host_depth, ctxB.host_depth, (void*)trampA, (void*)trampB); }
    }
    if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE)) {
        g_ls_mism++;
        if (fails_printed++ < 20) {
            print_case("LS");
            unsigned shown = 0, cnt = 0;
            for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) cnt++;
            fprintf(stderr, "  differing words %u, native steps %d\n", cnt, nat);
            for (uint32_t i = 0; i < SPU_LS_SIZE && shown < 6; i += 4)
                if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) { uint32_t a, b; memcpy(&a, ctxA.ls + i, 4); memcpy(&b, ctxB.ls + i, 4);
                    fprintf(stderr, "  LS %05X: ref %08X native %08X\n", i, __builtin_bswap32(a), __builtin_bswap32(b)); shown++; }
        }
        memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
    }
    for (int r = 0; r < 128; r++)
        if (memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16)) {
            g_reg_mism++; g_reg_hist[r]++;
            if (fails_printed++ < 20) {
                print_case("register");
                fprintf(stderr, "  r%d ref %08X %08X %08X %08X native %08X %08X %08X %08X (native steps %d)\n", r,
                        ctxA.gpr[r]._u32[0], ctxA.gpr[r]._u32[1], ctxA.gpr[r]._u32[2], ctxA.gpr[r]._u32[3],
                        ctxB.gpr[r]._u32[0], ctxB.gpr[r]._u32[1], ctxB.gpr[r]._u32[2], ctxB.gpr[r]._u32[3], nat);
            }
        }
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

static u128 savedG[128];
static void bench_one(const char* name, int which, double hz, int N)
{
    enum { RUNS = 4000 };
    static unsigned long long t[RUNS];
    spu_context* c = &ctxA;
    for (int run = 0; run < RUNS + 100; run++) {
        memcpy(c->gpr, savedG, sizeof c->gpr);
        exit_hits = 0; trace_ctx = c; c->pc = 0x4958; c->steps = 1000; g_spu_trampoline_fn = 0;
        _mm_lfence(); const unsigned long long a = __rdtsc(); _mm_lfence();
        if (which == 0) jobmod_eb5784355e56_e0030_spu_func_00004958(c);
        else { gt6_native_eb57_4958(c); jobmod_eb5784355e56_e0030_spu_func_00004958(c); }
        _mm_lfence(); const unsigned long long b = __rdtsc(); _mm_lfence();
        if (run >= 100) t[run - 100] = b - a;
        if (exit_hits != 1) { printf("bench: exit not reached\n"); return; }
    }
    qsort(t, RUNS, sizeof t[0], cmp_u64);
    printf("  N=%-4d %-26s median %7llu ticks = %8.0f ns   (p10 %llu, p90 %llu)\n", N, name, t[RUNS / 2], (double)t[RUNS / 2] * 1e9 / hz, t[RUNS / 10], t[RUNS * 9 / 10]);
}

static void bench(void)
{
    const double hz = tsc_hz();
    printf("bench: realistic loop calls; time of the whole chain (hook + loop up to the exit recorder), TSC %.0f MHz\n", hz / 1e6);
    static const int Ns[] = { 2, 3, 4, 6, 8, 12, 16, 32, 64, 128 };
    for (int fv = 1; fv >= 0; fv--) for (int variant = 0; variant < 2; variant++) {
        printf("--- fix_vec %d, r89 lanes 1-3: %s ---\n", fv, variant ? "zero (extended-range reciprocal lanes)" : "valid floats");
        for (unsigned i = 0; i < sizeof Ns / sizeof Ns[0]; i++) {
            const int N = Ns[i];
            build_case(7, N);
            if (!variant) for (int l = 1; l < 4; l++) ctxA.gpr[89]._u32[l] = fbits((double)N);
            for (int l = 0; l < 4; l++) {
                ctxA.gpr[83]._u32[l] = fbits((double)(int)(rnd() % 4000u) / 262144.0 - 0.003 * l);
                ctxA.gpr[84]._u32[l] = fbits((double)(int)(rnd() % 4000u) / 262144.0);
                ctxA.gpr[91]._u32[l] = fbits(rfrac() * 100.0); ctxA.gpr[93]._u32[l] = fbits(rfrac() * 10.0); ctxA.gpr[95]._u32[l] = fbits(0.5 + 0.1 * rfrac());
            }
            ctxA.gpr[85]._u32[0] = 0x10000u;
            memcpy(savedG, ctxA.gpr, sizeof savedG);
            g_spu_fix_vec = fv;
            gt6_eb57_stat_clear();
            memcpy(ctxB.gpr, savedG, sizeof savedG);
            const int nat = gt6_native_eb57_4958(&ctxB);
            printf("  (fixture N=%d: native steps %d)\n", N, nat);
            memcpy(ctxA.gpr, savedG, sizeof savedG);
            bench_one("lifted chain", 0, hz, N);
            bench_one("hook + lifted last step", 1, hz, N);
        }
    }
}

int main(int argc, char** argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const char* mode = argc > 1 ? argv[1] : "fuzz";
    _mm_setcsr(SPU_MXCSR_RZFZ);
    spu__rz_mark(1);
    if (!spu__xv_rz() || !spu__x8_rz()) { fprintf(stderr, "not in the SPU float mode\n"); return 1; }
    init_ctx();
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    if (!strcmp(mode, "bench")) { bench(); return 0; }

    const unsigned long long n = argc > 2 ? strtoull(argv[2], 0, 10) : 1000000ull;
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    static const int clsw[8] = { 22, 14, 10, 8, 8, 14, 14, 10 };
    for (unsigned long long i = 0; i < n; i++) {
        int k = (int)(rnd() % 100u), cls = 0;
        for (; cls < 7; cls++) { if (k < clsw[cls]) break; k -= clsw[cls]; }
        build_case(cls, 0);
        g_fixvec = (int)(rnd() & 1u);
        one_call();
    }
    const unsigned long long rcalls = g_calls, rnat = g_native;
    unsigned long long cc[8], cn[8]; memcpy(cc, g_class_calls, sizeof cc); memcpy(cn, g_class_native, sizeof cn);
    unsigned long long st[8]; for (int i = 0; i < 7; i++) st[i] = gt6_eb57_stat_get(i);

    /* the edge sweep: Bezier data from the zero alphabet, short and long loops */
    static const uint32_t alpha[10] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u, 0x00800000u, 0x80800000u, 0x40000000u, 0x7F7FFFFFu };
    unsigned long long ecalls = 0; const unsigned long long enat0 = g_native;
    for (int a = 0; a < 10; a++) for (int b = 0; b < 10; b++) for (int c = 0; c < 10; c++) for (int d = 0; d < 10; d++) for (int e = 0; e < 10; e++) {
        static const int Ns[4] = { 2, 3, 9, 20 };
        build_case(7, Ns[(a + b + c + d + e) & 3]);
        for (int l = 0; l < 2; l++) {
            ctxA.gpr[83]._u32[l] = alpha[(a + l) % 10]; ctxA.gpr[84]._u32[l] = alpha[(b + l) % 10]; ctxA.gpr[91]._u32[l] = alpha[(c + l) % 10];
            ctxA.gpr[93]._u32[l] = alpha[(d + l) % 10]; ctxA.gpr[95]._u32[l] = alpha[(e + l) % 10];
        }
        memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
        g_fixvec = (a + b) & 1;
        one_call(); ecalls++;
    }
    const unsigned long long enat = g_native - enat0;
    /* the resident-code-page case: native must decline when a page of the output is watched */
    unsigned long long wc = 0, wn = 0;
    for (int i = 0; i < 4000; i++) {
        build_case(0, 8 + (int)(rnd() % 30u));
        const uint32_t a0 = ctxA.gpr[85]._u32[0] & SPU_LS_MASK;
        const uint32_t off = (rnd() % 3u == 0) ? 0u : 8u * (rnd() % 8u);
        const uint32_t pg = ((a0 + off) & SPU_LS_MASK) >> SPU_CODE_PAGE_SHIFT;
        ctxA.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63); ctxB.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63);
        g_fixvec = 1; const unsigned long long before = g_native; one_call(); wc++; wn += g_native - before;
        ctxA.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63)); ctxB.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63));
    }
    QueryPerformanceCounter(&t1);
    static const char* cname[8] = { "0 realistic", "1 realistic frac / start", "2 edge coefficients", "3 operand() everywhere", "4 tiny / huge", "5 structure stress", "6 extended garbage lanes", "7 canonical" };
    printf("random calls %llu (+ %llu edge-sweep, + %llu code-page), %.1f s\n", rcalls, ecalls, wc, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart);
    for (int c = 0; c < 8; c++)
        printf("  class %-26s calls %9llu  native %9llu (%5.1f %%)  fell back %9llu\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0, cc[c] - cn[c]);
    printf("random part: native %llu of %llu (%.2f %%); edge sweep native %llu of %llu; code-page calls native in %llu of %llu\n", rnat, rcalls, 100.0 * (double)rnat / (double)rcalls, enat, ecalls, wn, wc);
    printf("native steps total %llu\n", g_steps_native);
    printf("decline counters (random part): gates %llu, interrupt %llu, inputs %llu, step count %llu, address/page %llu, range %llu\n", st[1], st[2], st[3], st[4], st[5], st[6]);
    printf("mismatches: LS %llu, registers %llu, exit/pc/depth/trampoline %llu\n", g_ls_mism, g_reg_mism, g_misc_mism);
    if (g_reg_mism) { printf("registers differing: "); for (int r = 0; r < 128; r++) if (g_reg_hist[r]) printf("r%d:%llu ", r, g_reg_hist[r]); printf("\n"); }
    if (g_ls_mism || g_reg_mism || g_misc_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
