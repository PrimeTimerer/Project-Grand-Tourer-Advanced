/* test_aud_dist19598.c - offline harness for the socepdidist matrix-vector leaf LS 0x19598 ([GT6 0217]): the lifted reference leaf
 * (extracted by tools/tests/extract_aud_dist19598.py, AVX2 and AVX-512 clones) against the native replacement aud_try_dist19598
 * (tools/tests/aud_leaf_new_dist19598.c = the production file; falls back to the lifted leaf when it declines). Runs on a thread
 * in the SPU float mode (MXCSR round toward zero + flush, the x87 mark set - the same two lines the runtime uses).
 *   build: tools\tests\build_aud_dist19598.cmd <dir>
 *   run:   <dir>\test_aud_dist19598.exe bench               time of one call, reference vs native, realistic values
 *          <dir>\test_aud_dist19598.exe fuzz [calls]        differential fuzz (default 1,000,000 random calls + edge sweeps)
 * Compared after every call: the whole 256 KB local store, ALL 128 registers (stronger than the live set), the exit taken.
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
int aud_try_dist19598(spu_context* ctx);
extern unsigned long long g_auddist19598_stat[8];

static int exit_hits;
void gt6_socepdidist_18c00_spu_func_000195CC(spu_context* ctx) { (void)ctx; exit_hits++; }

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
static const uint32_t ALPHA[14] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u,
                                    0x00800000u, 0x80800000u, 0x40000000u, 0x7F7FFFFFu, 0x3F000000u, 0xBF000000u, 0x00000001u, 0x3F800001u };
static uint32_t zalpha(void) { return ALPHA[rnd() % 14u]; }
/* a value of random sign and exponent e0 .. e0 + span */
static uint32_t expval(int e0, int span) { return (rnd() & 0x80000000u) | ((uint32_t)(e0 + (int)(rnd() % (uint32_t)(span + 1))) << 23) | (rnd() & 0x7FFFFFu); }

typedef struct {
    int cls, bad;
    uint32_t r8l, r12, r9, r10, n;
    uint32_t cbase, mbase;               /* where the coefficients / the rows really are */
} Case;
static Case cs;

static void put_ls(uint32_t addr, uint32_t v)
{
    addr &= SPU_LS_MASK; v = __builtin_bswap32(v);
    for (uint32_t i = 0; i < 4; i++) {
        const uint8_t b = (uint8_t)(v >> (8 * i));
        ctxA.ls[(addr + i) & SPU_LS_MASK] = b; ctxB.ls[(addr + i) & SPU_LS_MASK] = b;
    }
}
static uint32_t gen_value(int cls)
{
    switch (cls) {
    case 0: return (rnd() % 20u == 0) ? 0u : fbits(rfrac());
    case 1: return expval(100 + (int)(rnd() % 40u), 40);
    case 2: { static const double s[8] = { 1.0, -1.0, 0.5, -0.5, 0.25, 2.0, -2.0, 0.0 }; return fbits(s[rnd() % 8u]); }
    case 3: return zalpha();
    case 4: return operand();
    case 6: return expval(1 + (int)(rnd() % 30u), 30);                 /* tiny: products below the normal range */
    case 7: return (rnd() % 400u == 0) ? operand() : fbits(rfrac());
    default: return (rnd() % 20u == 0) ? 0u : fbits(rfrac() * 3.0);
    }
}

static void build_case(int cls)
{
    memset(&cs, 0, sizeof cs); cs.cls = cls;
    cs.n = 1u + rnd() % 64u;
    if (rnd() % 8u == 0) cs.n = 1u + rnd() % 300u;
    cs.cbase = 0x2000u + 16u * (rnd() % 0x400u);
    cs.mbase = 0x8000u + 16u * (rnd() % 0x800u);
    cs.r9 = cs.cbase; cs.r10 = cs.mbase;
    cs.r12 = (rnd() % 4u) ? 0u : rnd();
    cs.r8l = cs.r12 + cs.n;
    if (cls == 5) {
        switch (rnd() % 8u) {
        case 0: cs.r9 += 1u + rnd() % 15u; break;                       /* unaligned coefficient address */
        case 1: cs.r9 += 4u * (rnd() % 4u); break;
        case 2: cs.r10 = 0x40000u - 32u * (rnd() % 40u) - 16u * (rnd() % 2u); break;   /* rows run off the end of the LS */
        case 3: cs.r10 += 1u + rnd() % 15u; break;
        case 4: cs.r8l = cs.r12 + 4096u + (rnd() & 1u); break;         /* n = 4096 / 4097: the limit (n = 0 would run 2^32 lifted iterations) */
        case 5: cs.r8l = cs.r12 + 4097u + rnd() % 3000u; break;
        case 6: cs.r9 = 0x3FFF0u + 4u * (rnd() % 8u); break;            /* coefficient quad wrap */
        default: cs.bad = 1 + (int)(rnd() % 4u); break;
        }
    }
}

static void load_case(void)
{
    for (int r = 0; r < 128; r++)
        for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001);
    u128* g = ctxA.gpr;
    for (int l = 0; l < 4; l++) {
        g[14]._u32[l] = 0x00010203u;
        g[12]._u32[l] = cs.r12;
        g[8]._u32[l] = l == 0 ? cs.r8l : rnd();
        g[9]._u32[l] = cs.r9; g[10]._u32[l] = cs.r10;
        const int realistic = (cs.cls == 0 || cs.cls == 5 || cs.cls == 7);
        g[11]._u32[l] = realistic ? 0u : gen_value(cs.cls);
        g[13]._u32[l] = realistic ? 0u : gen_value(cs.cls);
    }
    if (cs.cls == 0 && rnd() % 6u == 0) for (int l = 0; l < 4; l++) { g[11]._u32[l] = fbits(rfrac()); g[13]._u32[l] = fbits(rfrac()); }
    switch (cs.bad) {
    case 1: g[14]._u32[rnd() % 4u] ^= 1u; break;
    case 2: g[8]._u32[1] ^= 5u; break;                                   /* a lane the compare of r19 shows */
    case 3: g[12]._u32[1u + rnd() % 3u] += 7u; break;                       /* lane 0 stays */
    case 4: g[9]._u32[rnd() % 3u + 1u] ^= 0x44u; break;                  /* only lane 0 is an address */
    default: break;
    }
    /* the LS: coefficients (word aligned stream) and rows */
    const uint32_t cn = cs.n < 4400u ? cs.n : 4400u;
    for (uint32_t i = 0; i < cn + 8u; i++) put_ls(cs.cbase + 4u * i, gen_value(cs.cls == 5 ? 0 : cs.cls));
    const uint32_t rn = cs.n < 300u ? cs.n : 300u;
    for (uint32_t i = 0; i < 8u * rn + 16u; i++) put_ls(cs.mbase + 4u * i, gen_value(cs.cls == 5 ? 0 : cs.cls));
    if (cs.cls == 5) {   /* random LS around the odd addresses too */
        for (uint32_t i = 0; i < 64u; i++) { put_ls(cs.r9 + 4u * i, fbits(rfrac())); put_ls(cs.r10 + 4u * i, fbits(rfrac())); }
    }
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
}

static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d bad %d n %u r8l %08X r12 %08X r9 %08X r10 %08X\n", why, cs.cls, cs.bad, cs.n, cs.r8l, cs.r12, cs.r9, cs.r10);
}

static void run_ref(spu_context* c) { exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 100000; aud_ref_avx2(c); }
static int run_new(spu_context* c)
{
    exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 100000;
    if (aud_try_dist19598(c)) { gt6_socepdidist_18c00_spu_func_000195CC(c); return 1; }
    aud_ref_avx2(c);
    return 0;
}

static unsigned long long g_ls_mism, g_reg_mism, g_calls, g_native, g_class_calls[9], g_class_native[9];
static unsigned fails_printed;
static void one_call(void)
{
    load_case();
    g_calls++; g_class_calls[cs.cls]++;
    run_ref(&ctxA); const int hitsA = exit_hits;
    const int nat = run_new(&ctxB); const int hitsB = exit_hits;
    g_native += nat; g_class_native[cs.cls] += nat;
    if (hitsA != 1 || hitsB != 1) {
        if (fails_printed++ < 20) { print_case("exit"); fprintf(stderr, "  hits %d %d\n", hitsA, hitsB); }
        g_reg_mism++;
    }
    if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE)) { g_ls_mism++; if (fails_printed++ < 20) print_case("LS"); memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE); }
    for (int r = 0; r < 128; r++)
        if (memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16)) {
            g_reg_mism++;
            if (fails_printed++ < 20) {
                print_case("register");
                fprintf(stderr, "  r%d ref %08X %08X %08X %08X native %08X %08X %08X %08X nat=%d\n", r,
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
static double g_base_ns;
/* K calls per timed block (state restored before each, like the real caller's registers); which 3 = the restore alone (subtracted) */
static void bench_one(const char* name, int which, double hz)
{
    enum { RUNS = 1500, K = 40 };
    static unsigned long long t[RUNS];
    spu_context* c = &ctxA;
    for (int run = 0; run < RUNS + 50; run++) {
        _mm_lfence(); const unsigned long long a = __rdtsc(); _mm_lfence();
        for (int k = 0; k < K; k++) {
            memcpy(c->gpr, savedG, sizeof c->gpr);
            exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 100000;
            if (which == 0) aud_ref_avx2(c); else if (which == 1) aud_ref_avx512(c);
            else if (which == 2) { if (aud_try_dist19598(c)) gt6_socepdidist_18c00_spu_func_000195CC(c); else aud_ref_avx2(c); }
        }
        _mm_lfence(); const unsigned long long b = __rdtsc(); _mm_lfence();
        if (run >= 50) t[run - 50] = b - a;
        if (which != 3 && exit_hits != 1) { printf("bench: exit not reached\n"); return; }
    }
    qsort(t, RUNS, sizeof t[0], cmp_u64);
    const double ns = (double)t[RUNS / 2] * 1e9 / hz / K;
    if (which == 3) { g_base_ns = ns; return; }
    printf("%-26s %8.1f ns per call (restore of the registers subtracted; p10 %.1f, p90 %.1f raw)\n", name, ns - g_base_ns,
           (double)t[RUNS / 10] * 1e9 / hz / K - g_base_ns, (double)t[RUNS * 9 / 10] * 1e9 / hz / K - g_base_ns);
}

static void bench(void)
{
    printf("bench: realistic call (coefficients / rows uniform in -1..1, zero accumulators), time of the call incl. the exit recorder\n");
    const double hz = tsc_hz();
    printf("TSC %.0f MHz   avx512 clone available: %d\n", hz / 1e6, g_gt6_audio_avx512);
    static const uint32_t ns[5] = { 4, 8, 16, 31, 64 };
    for (int fx = 0; fx < 5; fx++) {
        build_case(0);
        cs.n = ns[fx]; cs.r12 = 0; cs.r8l = cs.n;
        load_case();
        memcpy(savedG, ctxA.gpr, sizeof savedG);
        run_ref(&ctxA); const int nat = run_new(&ctxB);
        int same = memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) == 0;
        for (int r = 0; r < 128; r++) same &= memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16) == 0;
        printf("fixture n=%u: native path taken: %d, state equal: %d\n", cs.n, nat, same);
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
    if (!strcmp(mode, "bench")) { bench(); return 0; }

    const unsigned long long n = argc > 2 ? strtoull(argv[2], 0, 10) : 1000000ull;
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    static const int clsw[9] = { 30, 8, 14, 12, 8, 8, 10, 10, 0 };
    for (unsigned long long i = 0; i < n; i++) {
        int k = (int)(rnd() % 100u), cls = 0;
        for (; cls < 8; cls++) { if (k < clsw[cls]) break; k -= clsw[cls]; }
        if (cls > 7) cls = 0;
        build_case(cls);
        one_call();
    }
    const unsigned long long rcalls = g_calls, rnat = g_native;
    unsigned long long cc[9], cn[9]; memcpy(cc, g_class_calls, sizeof cc); memcpy(cn, g_class_native, sizeof cn);
    /* edge sweep: the alphabet in coefficient / row / accumulator, n = 1 and 2, every lane position */
    unsigned long long ecalls = 0;
    for (int a = 0; a < 14; a++) for (int b = 0; b < 14; b++) for (int c = 0; c < 14; c++) for (int d = 0; d < 14; d++) {
        build_case(3);
        cs.n = 1u + (uint32_t)((a + b) & 1); cs.r12 = 0; cs.r8l = cs.n;
        load_case();
        const uint32_t lane = rnd() % 8u;
        put_ls(cs.cbase, ALPHA[a]); put_ls(cs.cbase + 4u, ALPHA[(a + 3) % 14]);
        put_ls(cs.mbase + 4u * lane, ALPHA[b]); put_ls(cs.mbase + 32u + 4u * lane, ALPHA[(b + 5) % 14]);
        for (int l = 0; l < 4; l++) { ctxA.gpr[13]._u32[l] = (l == (int)(lane & 3)) ? ALPHA[c] : 0u; ctxA.gpr[11]._u32[l] = (l == (int)(lane & 3)) ? ALPHA[d] : 0u; }
        memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
        /* one_call without a second load_case */
        g_calls++; g_class_calls[3]++;
        run_ref(&ctxA); const int hitsA = exit_hits;
        const int nat = run_new(&ctxB); const int hitsB = exit_hits;
        g_native += nat;
        int bad = (hitsA != 1 || hitsB != 1) || memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) != 0;
        for (int r = 0; r < 128; r++) bad |= memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16) != 0;
        if (bad) { g_reg_mism++; if (fails_printed++ < 20) { print_case("edge sweep"); fprintf(stderr, "  a %d b %d c %d d %d lane %u\n", a, b, c, d, lane); } memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE); }
        ecalls++;
    }
    QueryPerformanceCounter(&t1);
    static const char* cname[9] = { "0 realistic", "1 wide magnitude", "2 cancellation set", "3 edge alphabet", "4 operand() everywhere", "5 structure stress", "6 tiny products", "7 sparse extended value", "8 unused" };
    printf("random calls %llu (+ %llu edge-sweep), %.1f s\n", rcalls, ecalls, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart);
    for (int c = 0; c < 8; c++)
        printf("  class %-26s calls %9llu  native path %9llu (%5.1f %%)  fell back %9llu\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0, cc[c] - cn[c]);
    printf("random part overall: native %llu of %llu (%.2f %%)\n", rnat, rcalls, 100.0 * (double)rnat / (double)rcalls);
    printf("all calls: native %llu of %llu\n", g_native, g_calls);
    printf("native decline counters: mode/gates %llu, count/range %llu, constants %llu, plain range %llu; native %llu (%llu iterations)\n",
           g_auddist19598_stat[1], g_auddist19598_stat[2], g_auddist19598_stat[3], g_auddist19598_stat[4], g_auddist19598_stat[0], g_auddist19598_stat[5]);
    printf("mismatches: LS %llu, registers / exit %llu\n", g_ls_mism, g_reg_mism);
    if (g_ls_mism || g_reg_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
