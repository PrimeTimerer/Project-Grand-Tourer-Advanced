/* test_aud_6a80.c - offline harness for the socisynth voice-decode output stage leaf LS 0x6A80 ([GT6 0204]): the lifted reference
 * leaf (extracted by tools/tests/extract_aud_6a80.py, AVX2 and AVX-512 clones) against the native replacement aud_try_6a80
 * (tools/tests/aud_leaf_new_6a80.c = the production file; falls back to the lifted leaf when it declines). Runs on a thread in
 * the SPU float mode (MXCSR round toward zero + flush, the x87 mark set - the same two lines the runtime uses).
 *   build: tools\tests\build_aud_6a80.cmd <dir>      (two programs)
 *   run:   <dir>\test_aud_6a80.exe bench               time of one call, reference vs native, realistic values
 *          <dir>\test_aud_6a80.exe fuzz [calls]        differential fuzz, leaf test: both exits are recorders
 *          <dir>\test_aud_6a80_chain.exe fuzz [calls]  the same, but after the leaf the LIFTED 0x6500 / 0x6A80 loop runs to the exit
 *                                                      0x6BE0 (r67 passes): checks that nothing the native leaf leaves out is ever read
 * Compared after every call: the whole 256 KB local store, the registers live at the exits (scratch/aud_v/liveloop.py), the exit.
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

void aud_ref_avx2(spu_context* ctx);
void aud_ref_avx512(spu_context* ctx);
void aud_ref_dispatch(spu_context* ctx);
int aud_try_6a80(spu_context* ctx);
extern unsigned long long g_aud6a80_stat[8];

/* the exits: recorders (leaf test); in the chain test 0x6500 is the lifted one of gen/aud_ref_6500.c */
static int exit_hits, exit_which;
void gt6_socisynth_04c00_spu_func_00006BE0(spu_context* ctx) { (void)ctx; exit_hits++; exit_which = 2; }
#ifndef AUD_CHAIN
void gt6_socisynth_04c00_spu_func_00006500(spu_context* ctx) { (void)ctx; exit_hits++; exit_which = 1; }
#else
void gt6_socisynth_04c00_spu_func_00006500(spu_context* ctx);
#endif

static spu_context ctxA, ctxB;
static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)(rng >> 16); }
static double rfrac(void) { return (double)(rnd() & 0xFFFFFF) / 8388608.0 - 1.0; }       /* -1 .. 1 */
static uint32_t fbits(double d) { float f = (float)d; uint32_t u; memcpy(&u, &f, 4); return u; }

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
                                    0x00800000u, 0x80800000u, 0x40000000u, 0x7F7FFFFFu, 0x3F000000u, 0xBF000000u };
static uint32_t zalpha(void) { return ALPHA[rnd() % 12u]; }

typedef struct {
    int cls;
    uint32_t r62, offr[6], r67, q[4], c16[2], c58[2], in[7], r43[4];
    int badconst;
} Case;
static Case cs;

/* the stage inputs: r57 r56 r30 r15 r12 r91 r92 ; the offsets: r55 r31 r71 r80 r35 r88 */
static const int IN_REG[7] = { 57, 56, 30, 15, 12, 91, 92 };
static const int OFF_REG[6] = { 55, 31, 71, 80, 35, 88 };
static const uint32_t OFF_VAL[6] = { 84, 88, 92, 100, 104, 108 };
static const int CWD_REG[4] = { 60, 59, 33, 86 };

/* live-in at the exits 0x6500 and 0x6BE0 (scratch/aud_v/liveloop.py) */
static const int LIVE[] = { 1, 10, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 81, 82, 83, 87, 89, 90, 126 };

static uint32_t real_sample(double amp) { return fbits(amp * rfrac()); }
static uint32_t nib_in(void)      /* an ADPCM stage input: a signed nibble scaled by a power of two, as csflt produces */
{
    const int n = (int)(rnd() % 16u) - 8;
    return fbits(ldexp((double)n, -(3 + (int)(rnd() % 13u))));
}

/* class: 0 realistic, 1 realistic + saturating (clamp active), 2 edge alphabet, 3 operand() everywhere, 4 tiny / huge, 5 structure
 * stress (r62 alignment, wrap, bad constants), 6 canonical (the realistic measure), 7 one extended value */
static void build_case(int cls)
{
    memset(&cs, 0, sizeof cs); cs.cls = cls;
    uint32_t base = 0x1000u + 16u * (rnd() % 0x3000u);
    if (cls == 5 || (cls != 6 && rnd() % 6u == 0)) {
        const uint32_t k = rnd() % 100u;
        if (k < 30) base += 4u * (rnd() % 4u);
        else if (k < 45) base += 1u + rnd() % 3u;
        else if (k < 70) base = 0x40000u - 16u * (rnd() % 10u) - 4u * (rnd() % 8u);
        else if (k < 80) base = 0xFFFFFFC0u + 4u * (rnd() % 16u);
        else base = 0x3FFC0u + rnd() % 64u;
    }
    cs.r62 = base;
    for (int i = 0; i < 6; i++) cs.offr[i] = OFF_VAL[i];
    cs.r67 = (rnd() % 3u) ? 1u + (rnd() % 3u) : 0u;
    for (int l = 0; l < 4; l++) cs.r43[l] = (cls == 3) ? operand() : ((rnd() % 4u) ? rnd() : 0u);
    const double ca = 1.9 * rfrac(), cb = 0.99 * rfrac();                         /* a stable 2nd order pair */
    for (int j = 0; j < 4; j++) cs.q[j] = (rnd() % 8u == 0) ? 0u : real_sample(1.0);
    cs.c16[0] = fbits(ca); cs.c16[1] = fbits(cb); cs.c58[0] = fbits(cb); cs.c58[1] = fbits(ca);
    if (rnd() % 3u == 0) { cs.c58[0] = fbits(0.99 * rfrac()); cs.c58[1] = fbits(1.9 * rfrac()); }
    for (int j = 0; j < 7; j++) cs.in[j] = (rnd() % 16u == 0) ? 0u : nib_in();
    switch (cls) {
    case 1: for (int j = 0; j < 7; j++) cs.in[j] = fbits(ldexp(1.0, (int)(rnd() % 4u) - 1) * rfrac());
            if (rnd() & 1) { cs.c16[0] = fbits(1.99 * rfrac() * 2.0); cs.c16[1] = fbits(rfrac() * 1.5); } break;
    case 2: for (int j = 0; j < 2; j++) { if (rnd() % 2u) cs.c16[j] = zalpha(); if (rnd() % 2u) cs.c58[j] = zalpha(); if (rnd() % 2u) cs.q[j] = zalpha(); }
            for (int j = 0; j < 7; j++) if (rnd() % 2u) cs.in[j] = zalpha(); break;
    case 3: for (int j = 0; j < 4; j++) cs.q[j] = operand();
            for (int j = 0; j < 2; j++) { cs.c16[j] = operand(); cs.c58[j] = operand(); }
            for (int j = 0; j < 7; j++) cs.in[j] = operand(); break;
    case 4: for (int j = 0; j < 2; j++) {
                cs.c16[j] = (rnd() & 0x80000000u) | ((rnd() % 2u ? 1u + rnd() % 40u : 110u + rnd() % 30u) << 23) | (rnd() & 0x7FFFFFu);
                cs.c58[j] = (rnd() & 0x80000000u) | ((rnd() % 2u ? 1u + rnd() % 40u : 110u + rnd() % 30u) << 23) | (rnd() & 0x7FFFFFu);
                cs.q[j] = (rnd() & 0x80000000u) | ((1u + rnd() % 254u) << 23) | (rnd() & 0x7FFFFFu); }
            for (int j = 0; j < 7; j++) cs.in[j] = (rnd() & 0x80000000u) | ((1u + rnd() % 254u) << 23) | (rnd() & 0x7FFFFFu); break;
    case 5: if (rnd() % 3u == 0) cs.badconst = 1 + (int)(rnd() % 6u);
            break;
    case 8: for (int j = 0; j < 2; j++) {
                cs.c16[j] = (rnd() & 0x80000000u) | ((rnd() % 3u ? 1u + rnd() % 4u : 120u + rnd() % 8u) << 23) | (rnd() & 0x7FFFFFu);
                cs.c58[j] = (rnd() & 0x80000000u) | ((rnd() % 3u ? 1u + rnd() % 4u : 120u + rnd() % 8u) << 23) | (rnd() & 0x7FFFFFu);
                cs.q[j] = (rnd() & 0x80000000u) | ((rnd() % 3u ? 1u + rnd() % 4u : 120u + rnd() % 8u) << 23) | (rnd() & 0x7FFFFFu); }
            for (int j = 0; j < 7; j++) cs.in[j] = (rnd() % 8u == 0) ? zalpha() : ((rnd() & 0x80000000u) | ((rnd() % 3u ? 1u + rnd() % 5u : 119u + rnd() % 8u) << 23) | (rnd() & 0x7FFFFFu)); break;
    case 7: { const int j = (int)(rnd() % 12u); const uint32_t v = operand();
              if (j < 7) cs.in[j] = v; else if (j < 9) cs.c16[j - 7] = v; else if (j < 11) cs.c58[j - 9] = v; else cs.q[rnd() % 2u] = v; } break;
    default: break;
    }
}

static void put_cwd(u128* r, uint32_t base, int imm)
{
    u128 a; memset(&a, 0, sizeof a); a._u32[0] = base;
    *r = spu_cwd(a, imm);
}

static void load_regs(void)
{
    for (int r = 0; r < 128; r++)
        for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001);
    u128* g = ctxA.gpr;
    for (int l = 0; l < 4; l++) { g[63]._u32[l] = 0x3F800000u; g[64]._u32[l] = 0xBF800000u; }
    static const uint32_t p68[4] = { 0x00010203u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu };
    static const uint32_t p69[4] = { 0x10111213u, 0x00010203u, 0x18191A1Bu, 0x1C1D1E1Fu };
    for (int l = 0; l < 4; l++) { g[68]._u32[l] = p68[l]; g[69]._u32[l] = p69[l]; }
    g[62]._u32[0] = cs.r62;
    put_cwd(&g[60], cs.r62, 0); put_cwd(&g[59], cs.r62, 4); put_cwd(&g[33], cs.r62, 8); put_cwd(&g[86], cs.r62, 12);
    for (int i = 0; i < 6; i++) g[OFF_REG[i]]._u32[0] = cs.offr[i];
    g[67]._u32[0] = cs.r67;
    for (int l = 0; l < 4; l++) { g[4]._u32[l] = cs.q[l]; g[43]._u32[l] = cs.r43[l]; }
    g[16]._u32[0] = cs.c16[0]; g[16]._u32[1] = cs.c16[1]; g[58]._u32[0] = cs.c58[0]; g[58]._u32[1] = cs.c58[1];
    for (int j = 0; j < 7; j++) g[IN_REG[j]]._u32[0] = cs.in[j];
    switch (cs.badconst) {            /* structure stress: the native leaf must decline (or, if the change is harmless, still match) */
    case 1: g[63]._u32[0] = 0x3F800001u; break;
    case 2: g[64]._u32[0] = 0xBF000000u; break;
    case 3: g[68]._u32[rnd() % 4u] ^= 1u; break;
    case 4: g[69]._u32[rnd() % 4u] ^= 0x10u; break;
    case 5: g[OFF_REG[rnd() % 6u]]._u32[0] += 4u; break;
    case 6: g[CWD_REG[rnd() % 4u]]._u32[rnd() % 4u] ^= 0x04040404u; break;
    default: break;
    }
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
}

static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d bad %d r62 %08X r67 %u off %u %u %u %u %u %u\n  q %08X %08X %08X %08X  c16 %08X %08X  c58 %08X %08X\n  in %08X %08X %08X %08X %08X %08X %08X\n",
            why, cs.cls, cs.badconst, cs.r62, cs.r67, cs.offr[0], cs.offr[1], cs.offr[2], cs.offr[3], cs.offr[4], cs.offr[5],
            cs.q[0], cs.q[1], cs.q[2], cs.q[3], cs.c16[0], cs.c16[1], cs.c58[0], cs.c58[1],
            cs.in[0], cs.in[1], cs.in[2], cs.in[3], cs.in[4], cs.in[5], cs.in[6]);
}

static void run_ref(spu_context* c) { exit_hits = 0; exit_which = 0; trace_ctx = c; c->pc = 0; c->steps = 100000; aud_ref_avx2(c); }
static int run_new(spu_context* c)
{
    exit_hits = 0; exit_which = 0; trace_ctx = c; c->pc = 0; c->steps = 100000;
    const int e = aud_try_6a80(c);
    if (e == 1) { gt6_socisynth_04c00_spu_func_00006500(c); return 1; }
    if (e == 2) { gt6_socisynth_04c00_spu_func_00006BE0(c); return 1; }
    aud_ref_avx2(c);
    return 0;
}

static unsigned long long g_ls_mism, g_live_mism, g_calls, g_native, g_class_calls[9], g_class_native[9], g_exit1, g_exit2;
static unsigned fails_printed;
static void one_call(void)
{
    load_regs();
    g_calls++; g_class_calls[cs.cls]++;
    run_ref(&ctxA); const int hitsA = exit_hits, whichA = exit_which;
    const int nat = run_new(&ctxB); const int hitsB = exit_hits, whichB = exit_which;
    g_native += nat; g_class_native[cs.cls] += nat;
    if (whichA == 1) g_exit1++; else if (whichA == 2) g_exit2++;
    if (hitsA != 1 || hitsB != 1 || whichA != whichB) {
        if (fails_printed++ < 20) { print_case("exit"); fprintf(stderr, "  hits %d %d which %d %d\n", hitsA, hitsB, whichA, whichB); }
        g_live_mism++;
    }
    if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE)) {
        g_ls_mism++;
        if (fails_printed++ < 20) {
            print_case("LS");
            unsigned shown = 0, cnt = 0;
            for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) cnt++;
            fprintf(stderr, "  differing words %u native=%d\n", cnt, nat);
            for (uint32_t i = 0; i < SPU_LS_SIZE && shown < 8; i += 4)
                if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) { uint32_t a, b; memcpy(&a, ctxA.ls + i, 4); memcpy(&b, ctxB.ls + i, 4);
                    fprintf(stderr, "  LS %05X: ref %08X native %08X\n", i, __builtin_bswap32(a), __builtin_bswap32(b)); shown++; }
        }
        memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
    }
    for (unsigned k = 0; k < sizeof LIVE / sizeof LIVE[0]; k++)
        if (memcmp(&ctxA.gpr[LIVE[k]], &ctxB.gpr[LIVE[k]], 16)) {
            g_live_mism++;
            if (fails_printed++ < 20) {
                print_case("live reg");
                fprintf(stderr, "  r%d ref %08X %08X %08X %08X native %08X %08X %08X %08X nat=%d\n", LIVE[k],
                        ctxA.gpr[LIVE[k]]._u32[0], ctxA.gpr[LIVE[k]]._u32[1], ctxA.gpr[LIVE[k]]._u32[2], ctxA.gpr[LIVE[k]]._u32[3],
                        ctxB.gpr[LIVE[k]]._u32[0], ctxB.gpr[LIVE[k]]._u32[1], ctxB.gpr[LIVE[k]]._u32[2], ctxB.gpr[LIVE[k]]._u32[3], nat);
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
static void bench_one(const char* name, int which, double hz)
{
    enum { RUNS = 20000 };
    static unsigned long long t[RUNS];
    spu_context* c = &ctxA;
    for (int run = 0; run < RUNS + 200; run++) {
        memcpy(c->gpr, savedG, sizeof c->gpr);
        exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 100000;
        _mm_lfence(); const unsigned long long a = __rdtsc(); _mm_lfence();
        if (which == 0) aud_ref_avx2(c); else if (which == 1) aud_ref_avx512(c);
        else {
            const int e = aud_try_6a80(c);
            if (e == 1) gt6_socisynth_04c00_spu_func_00006500(c); else if (e == 2) gt6_socisynth_04c00_spu_func_00006BE0(c); else aud_ref_avx2(c);
        }
        _mm_lfence(); const unsigned long long b = __rdtsc(); _mm_lfence();
        if (run >= 200) t[run - 200] = b - a;
        if (exit_hits != 1) { printf("bench: exit not reached\n"); return; }
    }
    qsort(t, RUNS, sizeof t[0], cmp_u64);
    printf("%-26s median %8llu TSC ticks = %9.0f ns   (p10 %llu, p90 %llu)\n", name, t[RUNS / 2], (double)t[RUNS / 2] * 1e9 / hz, t[RUNS / 10], t[RUNS * 9 / 10]);
}

static void bench(void)
{
    printf("bench: realistic call (stable 2nd order pair, ADPCM nibble inputs), time of the call incl. the exit recorder\n");
    const double hz = tsc_hz();
    printf("TSC %.0f MHz   avx512 clone available: %d\n", hz / 1e6, g_gt6_audio_avx512);
    for (int fx = 0; fx < 2; fx++) {
        build_case(6);
        cs.r62 = 0x10000; cs.r67 = fx ? 0u : 1u;
        if (fx == 0) { cs.c16[0] = fbits(1.5); cs.c16[1] = fbits(-0.55); cs.c58[0] = fbits(-0.55); cs.c58[1] = fbits(1.5); }
        else         { cs.c16[0] = fbits(0.9); cs.c16[1] = fbits(-0.3); cs.c58[0] = fbits(-0.3); cs.c58[1] = fbits(0.9); }
        load_regs();
        memcpy(savedG, ctxA.gpr, sizeof savedG);
        run_ref(&ctxA); const int nat = run_new(&ctxB);
        printf("fixture %d (exit %s): native path taken: %d, LS equal: %d\n", fx, fx ? "0x6BE0" : "0x6500", nat, memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) == 0);
        for (int pass = 0; pass < 2; pass++) {
            if (pass) printf("--- second pass ---\n");
            bench_one("reference lifted (avx2)", 0, hz);
            if (g_gt6_audio_avx512) bench_one("reference lifted (avx512)", 1, hz);
            bench_one("native + exit", 2, hz);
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
    init_ctx();
#ifdef AUD_CHAIN
    if (!strcmp(mode, "bench")) { printf("bench is the leaf program's job\n"); return 0; }
#else
    if (!strcmp(mode, "bench")) { bench(); return 0; }
#endif

    const unsigned long long n = argc > 2 ? strtoull(argv[2], 0, 10) : 1000000ull;
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    static const int clsw[9] = { 26, 12, 10, 8, 8, 10, 10, 4, 12 };
    for (unsigned long long i = 0; i < n; i++) {
        int k = (int)(rnd() % 100u), cls = 0;
        for (; cls < 8; cls++) { if (k < clsw[cls]) break; k -= clsw[cls]; }
        build_case(cls);
        one_call();
    }
    const unsigned long long rcalls = g_calls, rnat = g_native;
    unsigned long long cc[9], cn[9]; memcpy(cc, g_class_calls, sizeof cc); memcpy(cn, g_class_native, sizeof cn);
    /* the exhaustive edge sweep: the zero alphabet in the four coefficients, state and inputs */
    unsigned long long ecalls = 0;
    for (int a = 0; a < 12; a++) for (int b = 0; b < 12; b++) for (int c = 0; c < 12; c++) for (int d = 0; d < 12; d++) for (int e = 0; e < 4; e++) {
        build_case(2);
        cs.c16[0] = ALPHA[a]; cs.c16[1] = ALPHA[b]; cs.c58[0] = ALPHA[c]; cs.c58[1] = ALPHA[d];
        for (int j = 0; j < 2; j++) cs.q[j] = ALPHA[(a + b + j * 5 + e) % 12];
        for (int j = 0; j < 7; j++) cs.in[j] = ALPHA[(c + d * (j + 1) + e * 3 + j) % 12];
        if (e == 3) for (int j = 0; j < 7; j++) cs.in[j] = ALPHA[(a * 7 + j * 3) % 12];
        one_call(); ecalls++;
    }
    /* resident-code-page case: the lifted leaf reports the write, the native one must decline */
    unsigned long long cp_native = 0;
    for (int i = 0; i < 4000; i++) {
        build_case(6);
        const uint32_t addr = (cs.r62 + (rnd() % 120u)) & SPU_LS_MASK & ~0xFu;
        const uint32_t pg = addr >> SPU_CODE_PAGE_SHIFT;
        const uint32_t pg2 = ((cs.r62 + 0x50u + 16u * (rnd() % 4u)) & SPU_LS_MASK) >> SPU_CODE_PAGE_SHIFT;
        const uint32_t use = (rnd() & 1u) ? pg : pg2;
        ctxA.resident_code_pages[use >> 6] |= UINT64_C(1) << (use & 63); ctxB.resident_code_pages[use >> 6] |= UINT64_C(1) << (use & 63);
        const unsigned long long before = g_native;
        one_call();
        cp_native += g_native - before;
        ctxA.resident_code_pages[use >> 6] &= ~(UINT64_C(1) << (use & 63)); ctxB.resident_code_pages[use >> 6] &= ~(UINT64_C(1) << (use & 63));
    }
    QueryPerformanceCounter(&t1);
    static const char* cname[9] = {  "0 realistic", "1 realistic + saturating", "2 edge alphabet", "3 operand() everywhere", "4 tiny / huge magnitudes", "5 structure stress", "6 canonical", "7 one extended value", "8 near underflow" };
    printf("random calls %llu (+ %llu edge-sweep, + 4000 code-page), %.1f s%s\n", rcalls, ecalls, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart,
#ifdef AUD_CHAIN
           " (chain: lifted 0x6500 / 0x6A80 loop to 0x6BE0 after the leaf)"
#else
           ""
#endif
           );
    for (int c = 0; c < 9; c++)
        printf("  class %-26s calls %9llu  native path %9llu (%5.1f %%)  fell back %9llu\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0, cc[c] - cn[c]);
    printf("random part overall: native %llu of %llu (%.2f %%)\n", rnat, rcalls, 100.0 * (double)rnat / (double)rcalls);
    printf("code-page calls: native path taken in %llu of 4000 (only calls whose watched page is not under a written quad may run native)\n", cp_native);
    printf("all calls: native %llu of %llu; exits of the reference: 0x6500 %llu, 0x6BE0 %llu\n", g_native, g_calls, g_exit1, g_exit2);
    printf("native decline counters: mode/gates %llu, constants %llu, code page %llu, range %llu; native exits 0x6500 %llu, 0x6BE0 %llu\n",
           g_aud6a80_stat[1], g_aud6a80_stat[2], g_aud6a80_stat[3], g_aud6a80_stat[4], g_aud6a80_stat[0], g_aud6a80_stat[5]);
    printf("mismatches: LS %llu, live registers / exit %llu\n", g_ls_mism, g_live_mism);
    if (g_ls_mism || g_live_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
