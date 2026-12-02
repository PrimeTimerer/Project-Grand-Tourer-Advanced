/* test_aud_19ce4.c - offline harness for the socepdidist level loop LS 0x19CE4: the lifted loop as it is (reference, extracted
 * by tools/tests/extract_aud_19ce4.py) against the same loop with the hook text of tools/native_aud19ce4_hook.py behind its
 * label (aud19_hooked) calling the production code (tools/tests/aud_leaf_new_19ce4.c = gt6_native_aud19ce4.c). The loop's
 * constants come from the lifted prologue 0x19C38 itself (run with r4 = 0, which returns before the loop), so lanes 2 and 3
 * hold the extended-range garbage of the game. Runs on a thread in the SPU float mode (MXCSR round toward zero + flush, the
 * x87 mark set - the same two lines the runtime uses). Compared after each call: the whole 256 KB LS, pc, the registers live
 * after the loop (r0 r1 r81-r85 r87 r88 r126), and r12 / r29 (all four lanes).
 *   build: tools\tests\build_aud_19ce4.cmd <dir>
 *   run:   <dir>\test_aud_19ce4.exe bench              cycles per call, reference vs hooked
 *          <dir>\test_aud_19ce4.exe fuzz [calls]       differential fuzz (default 1000000 random calls + edge sweeps)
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

void gt6_socepdidist_18c00_spu_func_00019C38(spu_context* ctx);   /* the prologue */
void gt6_socepdidist_18c00_spu_func_00019CE4(spu_context* ctx);   /* the lifted loop: reference */
void aud19_hooked(spu_context* ctx);                              /* the same loop behind the hook */
extern unsigned long long g_aud19ce4_stat[10];
extern unsigned long long g_aud19ce4_why[3];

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
static const uint32_t ALPHA[10] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u,
                                    0x00800000u, 0x80800000u, 0x40000000u, 0x7F7FFFFFu };
static uint32_t zalpha(void) { return ALPHA[rnd() % 10u]; }

static void setw(uint32_t addr, uint32_t v)
{
    addr &= SPU_LS_MASK; v = __builtin_bswap32(v);
    for (uint32_t i = 0; i < 4; i++) {
        const uint8_t b = (uint8_t)(v >> (8 * i));
        ctxA.ls[(addr + i) & SPU_LS_MASK] = b; ctxB.ls[(addr + i) & SPU_LS_MASK] = b;
    }
}

typedef struct { uint32_t r1, r3, r5, r6, r7, X, E, n; int cls; } Case;
static Case cs;
static unsigned long long g_ls_mism, g_live_mism, g_calls, g_full, g_class_calls[9], g_class_full[9], g_iters_total;
static unsigned long long g_other_reg[128];
static unsigned fails_printed;

static const int LIVE[] = { 0, 1, 81, 82, 83, 84, 85, 87, 88, 126, 12, 29 };      /* the last two: set exactly (all four lanes) */

static void load_regs(void)
{
    for (int r = 0; r < 128; r++)
        for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001);
}

/* the data words of block b: class decides */
static void fill_block(int cls, uint32_t A, uint32_t b, double amp, double w, double ph)
{
    for (int k = 0; k < 8; k++) {
        uint32_t v;
        const uint32_t n = b * 8u + (uint32_t)k;
        switch (cls) {
        case 2: v = operand(); break;
        case 3: v = (rnd() % 3u == 0) ? operand() : fbits(amp * sin(w * n + ph)); break;
        case 4: if (rnd() % 2u) v = (rnd() & 0x80000000u) | ((1u + rnd() % 30u) << 23) | (rnd() & 0x7FFFFFu);
                else v = (rnd() & 0x80000000u) | ((200u + rnd() % 55u) << 23) | (rnd() & 0x7FFFFFu); break;
        case 5: v = zalpha(); break;
        default: v = fbits(amp * sin(w * n + ph) + amp * 0.02 * rfrac()); break;
        }
        setw(A + 32u * b + 4u * (uint32_t)k, v);
    }
}

/* class: 0 realistic, 1 realistic data + edge parameters, 2 operand() data, 3 operand() constants + mixed data, 4 tiny / huge,
 * 5 zero alphabet data + alphabet constants, 6 structure stress, 7 canonical realistic call (fallback-rate measure) */
static void build_case(int cls, uint32_t forceN)
{
    memset(&cs, 0, sizeof cs); cs.cls = cls;
    uint32_t n = 1 + rnd() % 40u;
    { const uint32_t k = rnd() % 100u; if (k < 15) { static const uint32_t e[] = { 1, 2, 7, 8, 9, 15, 16, 17, 31, 32, 33, 64, 65, 100 }; n = e[rnd() % 14u]; } }
    if (cls == 7) n = 64;
    if (forceN) n = forceN;
    cs.n = n;
    uint32_t A = 0x1000u + 16u * (rnd() % 0x2000u);
    if (cls == 6) {
        const uint32_t k = rnd() % 100u;
        if (k < 20) A = 0x40000u - 32u * (1 + rnd() % 70u);                                  /* the end of the LS: n blocks may not fit */
        else if (k < 30) A = 0x3FFE0u - 32u * (rnd() % 3u);
        else if (k < 35) A = 0x3F000u + 16u * (rnd() % 64u);                                   /* near the end: the last blocks wrap in the LS */
        else if (k < 40) A = 16u * (rnd() % 8u);
    }
    uint32_t X = A;
    if (cls == 6 || rnd() % 10u == 0) X = A + (rnd() % 16u);                                  /* r12 misaligned */
    cs.r3 = A; cs.X = X;
    cs.E = A + 32u * n;
    if (cls == 6) {
        const uint32_t k = rnd() % 100u;
        if (k < 15) cs.E = A + 32u * n - (rnd() % 32u);                                       /* r22 not a multiple of 32 away */
        else if (k < 25) cs.E = A + 32u * n + (rnd() % 32u);
        else if (k < 30) cs.E = X;                                                            /* empty: one iteration */
        else if (k < 35) cs.E = X >= 96u ? X - 32u * (rnd() % 3u) : X;                        /* r22 below r12 (not wrapping below 0: that loop would run 2^27 times) */
        else if (k < 38) cs.E = X + 0x3000u + 32u * (rnd() % 300u);                         /* more than fits: must decline */
    }
    cs.r1 = 0x3FF00u - 16u * (rnd() % 64u) + ((rnd() % 40u == 0) ? 4u * (1 + rnd() % 3u) : 0u);
    double p5 = 0.02 + 0.98 * fabs(rfrac()), p6 = p5 * (1.1 + 7.0 * fabs(rfrac())), p7 = 0.2 + 3.0 * fabs(rfrac());
    cs.r5 = fbits(p5); cs.r6 = fbits(p6); cs.r7 = fbits(p7);
    if (cls == 1) {
        uint32_t* q[3] = { &cs.r5, &cs.r6, &cs.r7 };
        for (int i = 0; i < 3; i++) if (rnd() % 3u == 0) *q[i] = (rnd() % 2u) ? operand() : zalpha();
        if (rnd() % 4u == 0) { cs.r6 = fbits(p5 * 0.5); }                                      /* r6 < r5 */
        if (rnd() % 6u == 0) { cs.r5 = fbits(-p5); }
    }
    /* data */
    const double amp = ldexp(1.0, -14 + (int)(rnd() % 16u)) * (0.5 + 0.5 * fabs(rfrac())), w = 0.05 + 3.0 * fabs(rfrac()), ph = 6.28 * rfrac();
    const uint32_t nb = cls == 6 ? 0 : n;                                                      /* structure stress: random LS content */
    for (uint32_t b = 0; b < nb + 1u && b < 300u; b++) {
        if (A + 32u * b + 32u > SPU_LS_SIZE && A < SPU_LS_SIZE) break;
        if (A >= SPU_LS_SIZE) break;
        const uint32_t k = rnd() % 100u;
        if ((cls == 0 || cls == 1 || cls == 7) && k < 18) { for (int j = 0; j < 8; j++) setw(A + 32u * b + 4u * (uint32_t)j, (rnd() % 8u == 0) ? 0x80000000u : 0u); }   /* silence */
        else if ((cls == 0 || cls == 7) && k < 22) { for (int j = 0; j < 8; j++) setw(A + 32u * b + 4u * (uint32_t)j, rnd() % 2u ? (rnd() & 0x807FFFFFu) : 0u); }  /* denormals / zeros */
        else fill_block(cls == 1 ? 0 : cls == 6 ? 0 : cls, A, b, amp, w, ph);
    }
    if (cls == 6) for (uint32_t b = 0; b < n + 1u && b < 300u && A < SPU_LS_SIZE && A + 32u * b + 32u <= SPU_LS_SIZE; b++) fill_block(0, A, b, amp, w, ph);
}

static void apply_constants(void)
{
    /* the loop's constants from the lifted prologue (r4 = 0 returns before the loop), then what the prologue sets after its early return */
    load_regs();
    ctxA.gpr[1]._u32[0] = cs.r1; ctxA.gpr[3]._u32[0] = cs.r3; ctxA.gpr[4]._u32[0] = 0;
    ctxA.gpr[5]._u32[0] = cs.r5; ctxA.gpr[6]._u32[0] = cs.r6; ctxA.gpr[7]._u32[0] = cs.r7;
    ctxA.host_depth = 1; ctxA.pc = 0; ctxA.steps = 1000;
    gt6_socepdidist_18c00_spu_func_00019C38(&ctxA);
    ctxA.gpr[28] = spu_ilhu(0x3F80);
    ctxA.gpr[23] = spu_ori(ctxA.gpr[10], 0);
    ctxA.gpr[17] = spu_ori(ctxA.gpr[28], 1);
    ctxA.gpr[14] = spu_ila(0x10203);
    ctxA.gpr[12]._u32[0] = cs.X;
    ctxA.gpr[22]._u32[0] = cs.E;
    if (cs.cls == 3 || cs.cls == 5) {
        static const int cr[9] = { 13, 15, 16, 17, 18, 19, 20, 21, 23 };
        for (int i = 0; i < 9; i++) for (int l = 0; l < 4; l++) {
            if (cs.cls == 5 || rnd() % 2u) ctxA.gpr[cr[i]]._u32[l] = (cs.cls == 5) ? ((rnd() % 3u) ? ctxA.gpr[cr[i]]._u32[l] : zalpha()) : operand();
        }
        if (cs.cls == 5 && rnd() % 2u) for (int i = 0; i < 9; i++) ctxA.gpr[cr[i]]._u32[rnd() % 2u] = zalpha();
    }
    if (rnd() % 60u == 0) ctxA.gpr[14]._u32[rnd() % 4u] = rnd();                                /* the shuffle guard */
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
}

static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d n %u r1 %05X r3 %08X X %08X E %08X r5 %08X r6 %08X r7 %08X\n", why, cs.cls, cs.n, cs.r1, cs.r3, cs.X, cs.E, cs.r5, cs.r6, cs.r7);
}

static void run_ref(spu_context* c) { trace_ctx = c; c->pc = 0; c->steps = 1000; c->host_depth = 1; gt6_socepdidist_18c00_spu_func_00019CE4(c); }
static void run_new(spu_context* c) { trace_ctx = c; c->pc = 0; c->steps = 1000; c->host_depth = 1; aud19_hooked(c); }

static void one_call(void)
{
    apply_constants();
    g_calls++; g_class_calls[cs.cls]++;
    const unsigned long long full0 = g_aud19ce4_stat[0], n0 = g_aud19ce4_stat[7];
    run_ref(&ctxA);
    run_new(&ctxB);
    g_full += g_aud19ce4_stat[0] - full0; g_class_full[cs.cls] += g_aud19ce4_stat[0] - full0; g_iters_total += cs.n;
    (void)n0;
    if (getenv("AUD_DBG") && cs.cls == 7 && g_aud19ce4_stat[0] == full0) {
        static int shown; float f5, f6, f7; memcpy(&f5, &cs.r5, 4); memcpy(&f6, &cs.r6, 4); memcpy(&f7, &cs.r7, 4);
        if (shown++ < 12) fprintf(stderr, "dbg: not finished: r5 %g r6 %g r7 %g  consts r13 %08X %08X r17 %08X %08X r18 %08X %08X r19 %08X %08X r20 %08X %08X r21 %08X %08X r23 %08X\n", f5, f6, f7,
            ctxB.gpr[13]._u32[0], ctxB.gpr[13]._u32[1], ctxB.gpr[17]._u32[0], ctxB.gpr[17]._u32[1], ctxB.gpr[18]._u32[0], ctxB.gpr[18]._u32[1], ctxB.gpr[19]._u32[0], ctxB.gpr[19]._u32[1],
            ctxB.gpr[20]._u32[0], ctxB.gpr[20]._u32[1], ctxB.gpr[21]._u32[0], ctxB.gpr[21]._u32[1], ctxB.gpr[23]._u32[0]);
    }
    if (ctxA.pc != ctxB.pc) { g_live_mism++; if (fails_printed++ < 20) print_case("pc"); }
    if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE)) {
        g_ls_mism++;
        if (fails_printed++ < 20) {
            print_case("LS");
            unsigned shown = 0, lo = 0xFFFFFFFFu, hi = 0, cnt = 0;
            for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) { if (i < lo) lo = i; hi = i; cnt++; }
            fprintf(stderr, "  differing words %u, range %05X..%05X\n", cnt, lo, hi);
            for (uint32_t i = 0; i < SPU_LS_SIZE && shown < 6; i += 4)
                if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) { uint32_t a, b; memcpy(&a, ctxA.ls + i, 4); memcpy(&b, ctxB.ls + i, 4);
                    fprintf(stderr, "  LS %05X: ref %08X native %08X\n", i, __builtin_bswap32(a), __builtin_bswap32(b)); shown++; }
        }
        memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
    }
    for (unsigned k = 0; k < sizeof LIVE / sizeof LIVE[0]; k++)
        if (memcmp(&ctxA.gpr[LIVE[k]], &ctxB.gpr[LIVE[k]], 16)) { g_live_mism++; if (fails_printed++ < 20) { print_case("live reg"); fprintf(stderr, "  r%d\n", LIVE[k]); } }
    for (int r = 0; r < 128; r++) {
        int live = 0; for (unsigned k = 0; k < sizeof LIVE / sizeof LIVE[0]; k++) if (LIVE[k] == r) live = 1;
        if (!live && memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16)) g_other_reg[r]++;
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

static unsigned char savedA[SPU_LS_SIZE];
static u128 savedG[128];
static void bench_one(const char* name, int which, double hz, uint32_t n)
{
    enum { RUNS = 4000 };
    static unsigned long long t[RUNS];
    spu_context* c = &ctxA;
    for (int run = 0; run < RUNS + 100; run++) {
        memcpy(c->ls, savedA, SPU_LS_SIZE);
        memcpy(c->gpr, savedG, sizeof c->gpr);
        trace_ctx = c; c->pc = 0; c->steps = 1000; c->host_depth = 1;
        _mm_lfence(); const unsigned long long a = __rdtsc(); _mm_lfence();
        if (which == 0) gt6_socepdidist_18c00_spu_func_00019CE4(c); else aud19_hooked(c);
        _mm_lfence(); const unsigned long long b = __rdtsc(); _mm_lfence();
        if (run >= 100) t[run - 100] = b - a;
    }
    qsort(t, RUNS, sizeof t[0], cmp_u64);
    printf("%-30s median %9llu ticks = %9.0f ns = %7.1f ns / iteration  (p10 %llu, p90 %llu)\n", name, t[RUNS / 2],
           (double)t[RUNS / 2] * 1e9 / hz, (double)t[RUNS / 2] * 1e9 / hz / n, t[RUNS / 10], t[RUNS * 9 / 10]);
}

static void bench(void)
{
    const double hz = tsc_hz();
    printf("TSC %.0f MHz\n", hz / 1e6);
    static const uint32_t Ns[3] = { 32, 128, 8 };
    static const char* nm[3] = { "N = 32 realistic", "N = 128 realistic", "N = 8 realistic" };
    for (int f = 0; f < 3; f++) {
        build_case(0, Ns[f]);
        cs.r3 = 0x10000; cs.X = 0x10000; cs.E = 0x10000 + 32u * Ns[f];
        cs.r1 = 0x3FF00; cs.r5 = fbits(0.2); cs.r6 = fbits(0.9); cs.r7 = fbits(1.3);
        for (uint32_t b = 0; b < Ns[f]; b++) fill_block(0, 0x10000, b, 0.3, 0.37, 0.1);
        apply_constants();
        memcpy(savedA, ctxA.ls, SPU_LS_SIZE); memcpy(savedG, ctxA.gpr, sizeof savedG);
        memcpy(ctxB.ls, savedA, SPU_LS_SIZE); memcpy(ctxB.gpr, savedG, sizeof savedG);
        run_ref(&ctxA); const unsigned long long f0 = g_aud19ce4_stat[0]; run_new(&ctxB);
        printf("--- %s: finished natively: %llu, LS equal: %d\n", nm[f], g_aud19ce4_stat[0] - f0, memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) == 0);
        memcpy(ctxA.ls, savedA, SPU_LS_SIZE); memcpy(ctxA.gpr, savedG, sizeof savedG);
        for (int pass = 0; pass < 2; pass++) {
            bench_one("reference lifted", 0, hz, Ns[f]);
            bench_one("hooked (native)", 1, hz, Ns[f]);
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
    gt6_audio_isa_init();
    if (getenv("AUD_FIXVEC")) g_spu_fix_vec = 1;                                  /* the game runs with fixvec on: the reference is then faster */
    init_ctx();
    if (!strcmp(mode, "bench")) { bench(); return 0; }

    const unsigned long long n = argc > 2 ? strtoull(argv[2], 0, 10) : 1000000ull;
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    static const int clsw[8] = { 30, 12, 8, 10, 8, 4, 12, 16 };
    for (unsigned long long i = 0; i < n; i++) {
        int k = (int)(rnd() % 100u), cls = 0;
        for (; cls < 7; cls++) { if (k < clsw[cls]) break; k -= clsw[cls]; }
        if (getenv("AUD_CLASS")) cls = atoi(getenv("AUD_CLASS"));                       /* one class only (diagnosis) */
        build_case(cls, 0);
        one_call();
    }
    const unsigned long long rcalls = g_calls, rfull = g_full;
    unsigned long long cc[9], cn[9]; memcpy(cc, g_class_calls, sizeof cc); memcpy(cn, g_class_full, sizeof cn);
    const unsigned long long st_iters = g_aud19ce4_stat[7], st_silent = g_aud19ce4_stat[8];
    /* 2. edge sweep: every one of the constants' lanes 0 / 1 and a data block from the zero alphabet, short calls */
    unsigned long long ecalls = 0;
    for (int a = 0; a < 10; a++) for (int b = 0; b < 10; b++) for (int c = 0; c < 10; c++) for (int d = 0; d < 10; d++) {
        build_case(5, 1 + (uint32_t)((a + b + c + d) % 10));
        const uint32_t A = cs.r3;
        for (uint32_t blk = 0; blk < cs.n; blk++) for (int k = 0; k < 8; k++) setw(A + 32u * blk + 4u * (uint32_t)k, (k < 4 ? ALPHA[(a + k + (int)blk) % 10] : ALPHA[(b + k) % 10]));
        cs.cls = 5;
        apply_constants();
        /* override the lanes used with the sweep values */
        ctxA.gpr[13]._u32[0] = ALPHA[a]; ctxA.gpr[13]._u32[1] = ALPHA[b]; ctxA.gpr[18]._u32[0] = ALPHA[c]; ctxA.gpr[18]._u32[1] = ALPHA[d];
        ctxA.gpr[15]._u32[0] = ALPHA[(a + c) % 10]; ctxA.gpr[16]._u32[1] = ALPHA[(b + d) % 10];
        memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
        g_calls++; g_class_calls[8]++;
        run_ref(&ctxA); run_new(&ctxB);
        if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) || ctxA.pc != ctxB.pc || memcmp(&ctxA.gpr[12], &ctxB.gpr[12], 16) || memcmp(&ctxA.gpr[29], &ctxB.gpr[29], 16)) {
            g_ls_mism++; if (fails_printed++ < 20) print_case("edge sweep");
            memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
        }
        ecalls++;
    }
    /* 3. resident-code-page case: a call whose range touches a watched page must decline (the lifted loop reports the writes) */
    { unsigned long long before = g_aud19ce4_stat[0];
      for (int i = 0; i < 2000; i++) {
          build_case(0, 4 + (uint32_t)(i % 60));
          const uint32_t span = 32u * cs.n;
          const uint32_t addr = cs.r3 + (rnd() % (span ? span : 1u));
          const uint32_t pg = (addr & SPU_LS_MASK) >> SPU_CODE_PAGE_SHIFT;
          ctxA.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63); ctxB.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63);
          one_call();
          ctxA.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63)); ctxB.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63));
      }
      printf("code-page watched calls: 2000, finished natively in %llu of them (a range touching a watched page must decline)\n", g_aud19ce4_stat[0] - before); }
    QueryPerformanceCounter(&t1);
    static const char* cname[9] = { "0 realistic", "1 realistic + edge params", "2 operand() data", "3 operand() constants", "4 tiny / huge magnitudes",
                                    "5 zero alphabet", "6 structure stress", "7 canonical realistic", "8 edge sweep" };
    printf("random calls %llu (+ %llu edge-sweep, + 2000 code-page), %.1f s\n", rcalls, ecalls, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart);
    for (int c = 0; c < 8; c++)
        printf("  class %-26s calls %9llu  finished natively %9llu (%5.1f %%)\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0);
    printf("random part: finished natively %llu of %llu calls (%.2f %%); iterations done natively in the random part: %llu (%llu of them silent blocks)\n",
           rfull, rcalls, 100.0 * (double)rfull / (double)rcalls, st_iters, st_silent);
    printf("native decline counters: attempts %llu; mode/gates %llu, range %llu, code page %llu, constants %llu; unsafe first iteration %llu, after a prefix %llu\n",
           g_aud19ce4_stat[9], g_aud19ce4_stat[1], g_aud19ce4_stat[2], g_aud19ce4_stat[3], g_aud19ce4_stat[4], g_aud19ce4_stat[5], g_aud19ce4_stat[6]);
    printf("unsafe lanes seen (all classes): value out of the plain range %llu, S zero %llu, T zero %llu\n", g_aud19ce4_why[0], g_aud19ce4_why[1], g_aud19ce4_why[2]);
    printf("mismatches: LS / pc %llu, live registers %llu   (calls compared: %llu)\n", g_ls_mism, g_live_mism, g_calls);
    printf("other registers that differ (information; dead after the loop): ");
    int any = 0; for (int r = 0; r < 128; r++) if (g_other_reg[r]) { printf("r%d:%llu ", r, g_other_reg[r]); any = 1; }
    printf("%s\n", any ? "" : "none");
    if (g_ls_mism || g_live_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
