/* test_aud_6500.c - offline harness for the socisynth voice decode leaf LS 0x6500 ([GT6 0205]): the lifted reference leaf
 * (extracted by tools/tests/extract_aud_6500.py, AVX2 and AVX-512 clones) against the native replacement aud_try_6500
 * (tools/tests/aud_leaf_new_6500.c = the production file; falls back to the lifted leaf when it declines). Runs on a thread in
 * the SPU float mode (MXCSR round toward zero + flush, the x87 mark set - the same two lines the runtime uses).
 *   build: tools\tests\build_aud_6500.cmd <dir>      (two programs)
 *   run:   <dir>\test_aud_6500.exe bench               time of one call, reference vs native, realistic values
 *          <dir>\test_aud_6500.exe fuzz [calls]        differential fuzz, leaf test: the exit 0x6A80 is a recorder
 *          <dir>\test_aud_6500_chain.exe fuzz [calls]  the same, but after the leaf the LIFTED 0x6A80 / 0x6500 loop runs to the exit
 *                                                      0x6BE0 (r67 passes): checks that nothing the native leaf leaves out is ever read
 * Compared after every call: the whole 256 KB local store, the registers live after the leaf (scratch/aud_v/liveloop.py), the exit.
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
int aud_try_6500(spu_context* ctx);
extern unsigned long long g_aud6500_stat[8];

/* the exits: recorders (leaf test); in the chain test 0x6A80 is the lifted one of gen/aud_ref_6a80x.c */
static int exit_hits, exit_which;
void gt6_socisynth_04c00_spu_func_00006BE0(spu_context* ctx) { (void)ctx; exit_hits++; exit_which = 2; }
#ifndef AUD_CHAIN
void gt6_socisynth_04c00_spu_func_00006A80(spu_context* ctx) { (void)ctx; exit_hits++; exit_which = 1; }
#else
void gt6_socisynth_04c00_spu_func_00006A80(spu_context* ctx);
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

#define PAT_ADDR 0xD8A0u
typedef struct {
    int cls;
    uint32_t r62, r66, r65, r70, r67, st[4];
    uint8_t blk[16];
    uint32_t row[16][2];                 /* the 16 filter rows: lanes 0 and 1 (2 and 3 are filler) */
    uint32_t pat[4];                     /* the LS word pattern at 0xD8A0 */
    int badconst;
} Case;
static Case cs;

/* live after the leaf (scratch/aud_v/liveloop.py live-out of 0x6500) */
static const int LIVE[] = { 1, 4, 12, 15, 16, 30, 31, 33, 35, 43, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65, 66, 67, 68, 69, 70, 71,
                            80, 81, 82, 83, 86, 87, 88, 89, 90, 91, 92, 126 };

static void put_ls(uint32_t addr, uint32_t v)           /* a big-endian LS word, into both contexts */
{
    addr &= SPU_LS_MASK; v = __builtin_bswap32(v);
    for (uint32_t i = 0; i < 4; i++) {
        const uint8_t b = (uint8_t)(v >> (8 * i));
        ctxA.ls[(addr + i) & SPU_LS_MASK] = b; ctxB.ls[(addr + i) & SPU_LS_MASK] = b;
    }
}

static void build_case(int cls)
{
    memset(&cs, 0, sizeof cs); cs.cls = cls;
    cs.r62 = 0x1000u + 16u * (rnd() % 0x2000u);
    cs.r66 = 0x20000u + 16u * (rnd() % 0x1000u);
    cs.r65 = 16u;
    cs.r70 = 0x30000u + 16u * (rnd() % 0x100u);
    cs.r67 = 1u + rnd() % 3u;                                                 /* the chain test needs the count to run out */
    if (cls == 5 || (cls != 6 && rnd() % 8u == 0)) {
        const uint32_t k = rnd() % 100u;
        if (k < 30) cs.r62 += 4u * (rnd() % 4u);
        else if (k < 40) cs.r62 += 1u + rnd() % 3u;
        else if (k < 60) cs.r62 = 0x40000u - 16u * (rnd() % 8u) - 4u * (rnd() % 8u);
        else if (k < 70) cs.r62 = 0xFFFFFFC0u + 4u * (rnd() % 16u);
        else if (k < 85) cs.r66 = 0x3FFF0u - 16u * (rnd() % 3u);
        else cs.r70 = 0x3FF00u + 16u * (rnd() % 16u);
    }
    /* the pattern at 0xD8A0: realistic = the lane 0 / 1 swap */
    cs.pat[0] = 0x04050607u; cs.pat[1] = 0x00010203u; cs.pat[2] = 0x08090A0Bu; cs.pat[3] = 0x0C0D0E0Fu;
    if (cls != 6 && rnd() % 10u == 0) for (int j = 0; j < 4; j++) cs.pat[j] = rnd();
    if (cls != 6 && rnd() % 12u == 0) for (int j = 0; j < 4; j++) cs.pat[j] = 0x01010101u * (rnd() % 32u);
    const int maxf = (cls == 0 || cls == 6) ? 5 : 16;
    for (int i = 0; i < 16; i++) cs.blk[i] = (uint8_t)rnd();
    cs.blk[0] = (uint8_t)(((rnd() % (uint32_t)maxf) << 4) | ((cls == 0 || cls == 6) ? rnd() % 13u : rnd() % 16u));
    if (cls == 2) cs.blk[0] = (uint8_t)((cs.blk[0] & 0xF0u) | (rnd() % 4u));
    if (cls == 7) cs.blk[0] = (uint8_t)((cs.blk[0] & 0xF0u) | (12u + rnd() % 4u));
    static const double fa[5] = { 0.0, 0.9375, 1.796875, 1.53125, 1.90625 }, fb[5] = { 0.0, 0.0, -0.8125, -0.859375, -0.9375 };
    for (int i = 0; i < 16; i++) {
        if (i < 5) { cs.row[i][0] = fbits(fa[i]); cs.row[i][1] = fbits(fb[i]); }
        else { cs.row[i][0] = fbits(1.95 * rfrac()); cs.row[i][1] = fbits(rfrac()); }
        if (cls == 1) { cs.row[i][0] = fbits(1.9 * rfrac()); cs.row[i][1] = fbits(0.99 * rfrac()); }
    }
    for (int j = 0; j < 4; j++) cs.st[j] = (rnd() % 8u == 0) ? 0u : fbits(rfrac());
    switch (cls) {
    case 2: for (int i = 0; i < 16; i++) { cs.row[i][0] = fbits(1.99 * (rfrac() > 0 ? 1 : -1) * fabs(rfrac()) + 0.5); cs.row[i][1] = fbits(rfrac() * 1.5); } break;
    case 3: for (int i = 0; i < 16; i++) for (int j = 0; j < 2; j++) if (rnd() % 2u) cs.row[i][j] = zalpha();
            for (int j = 0; j < 4; j++) if (rnd() % 2u) cs.st[j] = zalpha(); break;
    case 4: for (int i = 0; i < 16; i++) for (int j = 0; j < 2; j++) cs.row[i][j] = operand();
            for (int j = 0; j < 4; j++) cs.st[j] = operand(); break;
    case 7: for (int i = 0; i < 16; i++) for (int j = 0; j < 2; j++)
                cs.row[i][j] = (rnd() & 0x80000000u) | ((rnd() % 3u ? 1u + rnd() % 4u : 120u + rnd() % 8u) << 23) | (rnd() & 0x7FFFFFu);
            for (int j = 0; j < 4; j++) cs.st[j] = (rnd() & 0x80000000u) | ((rnd() % 3u ? 1u + rnd() % 4u : 120u + rnd() % 8u) << 23) | (rnd() & 0x7FFFFFu); break;
    case 8: { const int i = (int)(rnd() % 16u), j = (int)(rnd() % 2u); const uint32_t v = operand();
              if (rnd() % 2u) cs.row[i][j] = v; else cs.st[rnd() % 2u] = v; } break;
    case 5: if (rnd() % 3u == 0) cs.badconst = 1 + (int)(rnd() % 4u); break;
    default: break;
    }
}

static void load_case(void)
{
    for (int r = 0; r < 128; r++)
        for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001);
    u128* g = ctxA.gpr;
    for (int l = 0; l < 4; l++) { g[63]._u32[l] = 0x3F800000u; g[64]._u32[l] = 0xBF800000u; }
    static const uint32_t p68[4] = { 0x00010203u, 0x14151617u, 0x18191A1Bu, 0x1C1D1E1Fu };
    static const uint32_t p69[4] = { 0x10111213u, 0x00010203u, 0x18191A1Bu, 0x1C1D1E1Fu };
    for (int l = 0; l < 4; l++) { g[68]._u32[l] = p68[l]; g[69]._u32[l] = p69[l]; }
    g[62]._u32[0] = cs.r62; g[66]._u32[0] = cs.r66; g[70]._u32[0] = cs.r70; g[67]._u32[0] = cs.r67;
    for (int l = 0; l < 4; l++) { g[65]._u32[l] = cs.r65; g[10]._u32[l] = cs.st[l]; }
    switch (cs.badconst) {
    case 1: g[63]._u32[0] = 0x3F800001u; break;
    case 2: g[64]._u32[0] = 0xBF000000u; break;
    case 3: g[68]._u32[rnd() % 4u] ^= 1u; break;
    case 4: g[69]._u32[rnd() % 4u] ^= 0x10u; break;
    default: break;
    }
    /* the LS: the block, the filter table, the pattern */
    for (int w = 0; w < 4; w++) { uint32_t v = 0; for (int b = 0; b < 4; b++) v = (v << 8) | cs.blk[4 * w + b]; put_ls(cs.r66 + 4u * (uint32_t)w, v); }
    for (int i = 0; i < 16; i++) {
        put_ls(cs.r70 + 16u * (uint32_t)i + 0u, cs.row[i][0]); put_ls(cs.r70 + 16u * (uint32_t)i + 4u, cs.row[i][1]);
        put_ls(cs.r70 + 16u * (uint32_t)i + 8u, 0x3F800000u); put_ls(cs.r70 + 16u * (uint32_t)i + 12u, 0u);
    }
    for (int w = 0; w < 4; w++) put_ls(PAT_ADDR + 4u * (uint32_t)w, cs.pat[w]);
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
}

static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d bad %d r62 %08X r66 %08X r70 %08X r67 %u\n  blk", why, cs.cls, cs.badconst, cs.r62, cs.r66, cs.r70, cs.r67);
    for (int i = 0; i < 16; i++) fprintf(stderr, " %02X", cs.blk[i]);
    fprintf(stderr, "\n  st %08X %08X %08X %08X  row[%u] %08X %08X pat %08X %08X %08X %08X\n", cs.st[0], cs.st[1], cs.st[2], cs.st[3], cs.blk[0] >> 4,
            cs.row[cs.blk[0] >> 4][0], cs.row[cs.blk[0] >> 4][1], cs.pat[0], cs.pat[1], cs.pat[2], cs.pat[3]);
}

static void run_ref(spu_context* c) { exit_hits = 0; exit_which = 0; trace_ctx = c; c->pc = 0; c->steps = 100000; aud_ref_avx2(c); }
static int run_new(spu_context* c)
{
    exit_hits = 0; exit_which = 0; trace_ctx = c; c->pc = 0; c->steps = 100000;
    if (aud_try_6500(c)) { gt6_socisynth_04c00_spu_func_00006A80(c); return 1; }
    aud_ref_avx2(c);
    return 0;
}

static unsigned long long g_ls_mism, g_live_mism, g_calls, g_native, g_class_calls[9], g_class_native[9];
static unsigned fails_printed;
static void one_call(void)
{
    load_case();
    g_calls++; g_class_calls[cs.cls]++;
    run_ref(&ctxA); const int hitsA = exit_hits, whichA = exit_which;
    const int nat = run_new(&ctxB); const int hitsB = exit_hits, whichB = exit_which;
    g_native += nat; g_class_native[cs.cls] += nat;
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
        else { if (aud_try_6500(c)) gt6_socisynth_04c00_spu_func_00006A80(c); else aud_ref_avx2(c); }
        _mm_lfence(); const unsigned long long b = __rdtsc(); _mm_lfence();
        if (run >= 200) t[run - 200] = b - a;
        if (exit_hits != 1) { printf("bench: exit not reached\n"); return; }
    }
    qsort(t, RUNS, sizeof t[0], cmp_u64);
    printf("%-26s median %8llu TSC ticks = %9.0f ns   (p10 %llu, p90 %llu)\n", name, t[RUNS / 2], (double)t[RUNS / 2] * 1e9 / hz, t[RUNS / 10], t[RUNS * 9 / 10]);
}

static void bench(void)
{
    printf("bench: realistic call (PS-ADPCM style filters, shifts 0..12), time of the call incl. the exit recorder\n");
    const double hz = tsc_hz();
    printf("TSC %.0f MHz   avx512 clone available: %d\n", hz / 1e6, g_gt6_audio_avx512);
    for (int fx = 0; fx < 3; fx++) {
        build_case(6);
        cs.r62 = 0x10000;
        cs.blk[0] = (uint8_t)(((fx == 0 ? 1 : (fx == 1 ? 3 : 4)) << 4) | (fx == 2 ? 2 : 7));
        load_case();
        memcpy(savedG, ctxA.gpr, sizeof savedG);
        run_ref(&ctxA); const int nat = run_new(&ctxB);
        printf("fixture %d (filter %d): native path taken: %d, LS equal: %d   (declines: gates %llu constants %llu page %llu range %llu)\n", fx, fx == 0 ? 1 : (fx == 1 ? 3 : 4), nat, memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) == 0,
               g_aud6500_stat[1], g_aud6500_stat[2], g_aud6500_stat[3], g_aud6500_stat[4]);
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
    /* edge sweep: the zero alphabet in the two lanes of two rows and the state, header filter 0 / 1 */
    unsigned long long ecalls = 0;
    for (int a = 0; a < 12; a++) for (int b = 0; b < 12; b++) for (int c = 0; c < 12; c++) for (int d = 0; d < 12; d++) for (int e = 0; e < 2; e++) {
        build_case(3);
        cs.blk[0] = (uint8_t)((e << 4) | (rnd() % 16u));
        cs.row[e][0] = ALPHA[a]; cs.row[e][1] = ALPHA[b];
        cs.st[0] = ALPHA[c]; cs.st[1] = ALPHA[d]; cs.st[2] = ALPHA[(c + d) % 12]; cs.st[3] = ALPHA[(a * 5 + b) % 12];
        one_call(); ecalls++;
    }
    /* resident-code-page case: the lifted leaf reports the write, the native one must decline */
    unsigned long long cp_native = 0;
    for (int i = 0; i < 4000; i++) {
        build_case(6);
        const uint32_t addr = (cs.r62 + 4u * (rnd() % 20u)) & SPU_LS_MASK & ~0xFu;
        const uint32_t use = (rnd() & 3u) ? (addr >> SPU_CODE_PAGE_SHIFT) : (((cs.r62 + 0x50u) & SPU_LS_MASK) >> SPU_CODE_PAGE_SHIFT);
        ctxA.resident_code_pages[use >> 6] |= UINT64_C(1) << (use & 63); ctxB.resident_code_pages[use >> 6] |= UINT64_C(1) << (use & 63);
        const unsigned long long before = g_native;
        one_call();
        cp_native += g_native - before;
        ctxA.resident_code_pages[use >> 6] &= ~(UINT64_C(1) << (use & 63)); ctxB.resident_code_pages[use >> 6] &= ~(UINT64_C(1) << (use & 63));
    }
    QueryPerformanceCounter(&t1);
    static const char* cname[9] = { "0 realistic", "1 random filters", "2 loud / saturating", "3 edge alphabet", "4 operand() everywhere", "5 structure stress", "6 canonical", "7 near underflow", "8 one extended value" };
    printf("random calls %llu (+ %llu edge-sweep, + 4000 code-page), %.1f s%s\n", rcalls, ecalls, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart,
#ifdef AUD_CHAIN
           " (chain: lifted 0x6A80 / 0x6500 loop to 0x6BE0 after the leaf)"
#else
           ""
#endif
           );
    for (int c = 0; c < 9; c++)
        printf("  class %-26s calls %9llu  native path %9llu (%5.1f %%)  fell back %9llu\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0, cc[c] - cn[c]);
    printf("random part overall: native %llu of %llu (%.2f %%)\n", rnat, rcalls, 100.0 * (double)rnat / (double)rcalls);
    printf("code-page calls: native path taken in %llu of 4000 (only calls whose watched page is not under a written quad may run native)\n", cp_native);
    printf("all calls: native %llu of %llu\n", g_native, g_calls);
    printf("native decline counters: mode/gates %llu, constants %llu, code page %llu, range %llu; native %llu\n",
           g_aud6500_stat[1], g_aud6500_stat[2], g_aud6500_stat[3], g_aud6500_stat[4], g_aud6500_stat[0]);
    printf("mismatches: LS %llu, live registers / exit %llu\n", g_ls_mism, g_live_mism);
    if (g_ls_mism || g_live_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
