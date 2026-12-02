/* test_aud_tverb8320.c - offline harness for the socetverb recursive filter leaf LS 0x8320 ([GT6 0216]): the lifted reference leaf
 * (extracted by tools/tests/extract_aud_tverb8320.py, AVX2 and AVX-512 clones) against the native replacement aud_try_tverb8320
 * (tools/tests/aud_leaf_new_tverb8320.c = the production file; falls back to the lifted leaf when it declines). Runs on a thread
 * in the SPU float mode (MXCSR round toward zero + flush, the x87 mark set - the same two lines the runtime uses).
 *   build: tools\tests\build_aud_tverb8320.cmd <dir>
 *   run:   <dir>\test_aud_tverb8320.exe bench               time of one call, reference vs native, realistic values
 *          <dir>\test_aud_tverb8320.exe fuzz [calls]        differential fuzz (default 1,000,000 random calls + edge sweeps)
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
int aud_try_tverb8320(spu_context* ctx);
extern unsigned long long g_audtverb8320_stat[8];

static int exit_hits;
void gt6_socetverb_04c00_spu_func_00008370(spu_context* ctx) { (void)ctx; exit_hits++; }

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
static uint32_t expval(int e0, int span) { return (rnd() & 0x80000000u) | ((uint32_t)(e0 + (int)(rnd() % (uint32_t)(span + 1))) << 23) | (rnd() & 0x7FFFFFu); }

typedef struct {
    int cls, bad;
    uint32_t n, r8, r9, pat[4];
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
    case 0: return (rnd() % 20u == 0) ? 0u : fbits(rfrac() * 0.5);
    case 1: return expval(100 + (int)(rnd() % 40u), 40);
    case 2: { static const double s[8] = { 1.0, -1.0, 0.5, -0.5, 0.25, 2.0, -2.0, 0.0 }; return fbits(s[rnd() % 8u]); }
    case 3: return zalpha();
    case 4: return operand();
    case 6: return expval(1 + (int)(rnd() % 30u), 30);
    case 7: return (rnd() % 400u == 0) ? operand() : fbits(rfrac());
    default: return (rnd() % 20u == 0) ? 0u : fbits(rfrac() * 3.0);
    }
}
/* the shuffle pattern: word aligned selects (mostly), constant codes, or garbage */
static void make_pattern(int kind, uint32_t pat[4])
{
    for (int k = 0; k < 4; k++) {
        uint32_t b0;
        switch (kind) {
        case 0: b0 = 4u * (rnd() % 8u); pat[k] = (b0 << 24) | ((b0 + 1u) << 16) | ((b0 + 2u) << 8) | (b0 + 3u); break;
        case 1:
            if (rnd() % 4u == 0) { static const uint32_t c[4] = { 0x80808080u, 0xC0C0C0C0u, 0xE0E0E0E0u, 0x8190A1BFu }; pat[k] = c[rnd() % 4u]; }
            else { b0 = 4u * (rnd() % 8u); pat[k] = (b0 << 24) | ((b0 + 1u) << 16) | ((b0 + 2u) << 8) | (b0 + 3u); }
            break;
        case 2: pat[k] = rnd(); break;                                              /* garbage (most decline) */
        default: pat[k] = rnd() & 0x1F1F1F1Fu; break;                               /* byte shuffles, mostly unaligned */
        }
    }
}

static void build_case(int cls)
{
    memset(&cs, 0, sizeof cs); cs.cls = cls;
    cs.n = 1u + rnd() % 64u;
    if (rnd() % 10u == 0) cs.n = 1u + rnd() % 300u;
    cs.r8 = 0x6000u + 16u * (rnd() % 0x800u);
    cs.r9 = 0x10000u + 16u * (rnd() % 0x800u);
    make_pattern((rnd() % 10u == 0) ? 1 : 0, cs.pat);
    {   /* the same-byte pattern the algorithm most likely has: lane 0 of the second operand */
        if (rnd() % 3u == 0) { cs.pat[0] = 0x10111213u; cs.pat[1] = 0x04050607u; cs.pat[2] = 0x08090A0Bu; cs.pat[3] = 0x0C0D0E0Fu; }
    }
    {   /* lane shifts of one operand: the likely real pattern (all lanes of the new quad / of the state) */
        const uint32_t k = rnd() % 12u;
        if (k < 2) { cs.pat[0] = 0x1C1D1E1Fu; cs.pat[1] = 0x10111213u; cs.pat[2] = 0x14151617u; cs.pat[3] = 0x18191A1Bu; }
        else if (k == 2) { cs.pat[0] = 0x0C0D0E0Fu; cs.pat[1] = 0x00010203u; cs.pat[2] = 0x04050607u; cs.pat[3] = 0x08090A0Bu; }
        else if (k == 3) { cs.pat[0] = 0x10111213u; cs.pat[1] = 0x14151617u; cs.pat[2] = 0x18191A1Bu; cs.pat[3] = 0x1C1D1E1Fu; }
    }
    if (cls == 5) {
        switch (rnd() % 10u) {
        case 0: cs.r9 = cs.r8; break;                                                /* the same stream: no hazard */
        case 1: cs.r9 = cs.r8 + 16u * (1u + rnd() % 8u); break;                      /* ahead of the writes: no hazard */
        case 2: cs.r9 = cs.r8 - 16u * (1u + rnd() % 8u); break;                      /* behind the writes: hazard when n is larger */
        case 3: cs.r8 = 0x40000u - 16u * (rnd() % 20u); break;                       /* the write stream wraps */
        case 4: cs.r9 = 0x40000u - 16u * (rnd() % 20u); break;
        case 5: cs.r8 += 1u + rnd() % 15u; cs.r9 += rnd() % 16u; break;             /* unaligned (masked) addresses */
        case 6: cs.n = 255u + rnd() % 3u; break;                                       /* the limit 256 (n = 0 would run 2^32 lifted iterations) */
        case 7: cs.n = 257u + rnd() % 1000u; break;
        case 8: make_pattern(2 + (int)(rnd() % 2u), cs.pat); break;
        default: make_pattern(1, cs.pat); break;
        }
    }
    if (cls == 3 || cls == 4) { if (rnd() % 3u == 0) make_pattern(1, cs.pat); }
}

static void load_case(void)
{
    for (int r = 0; r < 128; r++)
        for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001);
    u128* g = ctxA.gpr;
    const int real = (cs.cls == 0 || cs.cls == 5 || cs.cls == 7);
    for (int l = 0; l < 4; l++) {
        g[8]._u32[l] = cs.r8; g[9]._u32[l] = cs.r9; g[10]._u32[l] = cs.n; g[12]._u32[l] = cs.pat[l];
        g[11]._u32[l] = real ? fbits(rfrac() * 0.9) : gen_value(cs.cls);
        g[15]._u32[l] = real ? fbits(rfrac() * 0.9) : gen_value(cs.cls);
        g[16]._u32[l] = real ? fbits(rfrac() * 0.9) : gen_value(cs.cls);
        g[7]._u32[l] = real ? fbits(rfrac()) : gen_value(cs.cls);
    }
    if (cs.cls != 5 || (rnd() & 1u)) for (int l = 1; l < 4; l++) { g[8]._u32[l] = rnd() % 3u ? cs.r8 : rnd(); g[9]._u32[l] = rnd() % 3u ? cs.r9 : rnd(); g[10]._u32[l] = rnd() % 4u ? cs.n : rnd(); }
    const uint32_t cn = cs.n < 300u ? cs.n : 300u;
    for (uint32_t i = 0; i < 4u * cn + 8u; i++) {
        put_ls(cs.r8 + 4u * i, gen_value(cs.cls == 5 ? 0 : cs.cls));
        put_ls(cs.r9 + 4u * i, gen_value(cs.cls == 5 ? 0 : cs.cls));
    }
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
}

static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d n %u r8 %08X r9 %08X pat %08X %08X %08X %08X\n", why, cs.cls, cs.n, cs.r8, cs.r9, cs.pat[0], cs.pat[1], cs.pat[2], cs.pat[3]);
}

static void run_ref(spu_context* c) { exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 100000; aud_ref_avx2(c); }
static int run_new(spu_context* c)
{
    exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 100000;
    if (aud_try_tverb8320(c)) { gt6_socetverb_04c00_spu_func_00008370(c); return 1; }
    aud_ref_avx2(c);
    return 0;
}

static unsigned long long g_ls_mism, g_reg_mism, g_calls, g_native, g_class_calls[9], g_class_native[9];
static unsigned fails_printed;
static void compare_and_count(int cls, int nat, int hitsA, int hitsB, const char* tag)
{
    if (hitsA != 1 || hitsB != 1) { if (fails_printed++ < 20) { print_case("exit"); fprintf(stderr, "  hits %d %d\n", hitsA, hitsB); } g_reg_mism++; }
    if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE)) {
        g_ls_mism++;
        if (fails_printed++ < 20) {
            print_case(tag);
            unsigned shown = 0, cnt = 0;
            for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) cnt++;
            fprintf(stderr, "  LS differing words %u native=%d\n", cnt, nat);
            for (uint32_t i = 0; i < SPU_LS_SIZE && shown < 6; i += 4)
                if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) { uint32_t a, b; memcpy(&a, ctxA.ls + i, 4); memcpy(&b, ctxB.ls + i, 4);
                    fprintf(stderr, "  LS %05X: ref %08X native %08X\n", i, __builtin_bswap32(a), __builtin_bswap32(b)); shown++; }
        }
        memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
    }
    for (int r = 0; r < 128; r++)
        if (memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16)) {
            g_reg_mism++;
            if (fails_printed++ < 20) {
                print_case(tag);
                fprintf(stderr, "  r%d ref %08X %08X %08X %08X native %08X %08X %08X %08X nat=%d\n", r,
                        ctxA.gpr[r]._u32[0], ctxA.gpr[r]._u32[1], ctxA.gpr[r]._u32[2], ctxA.gpr[r]._u32[3],
                        ctxB.gpr[r]._u32[0], ctxB.gpr[r]._u32[1], ctxB.gpr[r]._u32[2], ctxB.gpr[r]._u32[3], nat);
            }
        }
    (void)cls;
}
static void one_call(void)
{
    load_case();
    g_calls++; g_class_calls[cs.cls]++;
    run_ref(&ctxA); const int hitsA = exit_hits;
    const int nat = run_new(&ctxB); const int hitsB = exit_hits;
    g_native += nat; g_class_native[cs.cls] += nat;
    compare_and_count(cs.cls, nat, hitsA, hitsB, "call");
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
static uint8_t savedLS[SPU_LS_SIZE];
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
            else if (which == 2) { if (aud_try_tverb8320(c)) gt6_socetverb_04c00_spu_func_00008370(c); else aud_ref_avx2(c); }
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
    printf("bench: realistic call (values uniform in about -1..1, a lane-shift pattern (all lanes from the new quad)), time of the call incl. the exit recorder\n");
    const double hz = tsc_hz();
    printf("TSC %.0f MHz   avx512 clone available: %d\n", hz / 1e6, g_gt6_audio_avx512);
    static const uint32_t ns[5] = { 4, 16, 31, 32, 64 };
    for (int fx = 0; fx < 5; fx++) {
        build_case(0);
        cs.n = ns[fx]; cs.r9 = 0x10000u; cs.r8 = 0x6000u;
        cs.pat[0] = 0x1C1D1E1Fu; cs.pat[1] = 0x10111213u; cs.pat[2] = 0x14151617u; cs.pat[3] = 0x18191A1Bu;
        load_case();
        memcpy(savedG, ctxA.gpr, sizeof savedG); memcpy(savedLS, ctxA.ls, SPU_LS_SIZE);
        run_ref(&ctxA); const int nat = run_new(&ctxB);
        int same = memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) == 0;
        for (int r = 0; r < 128; r++) same &= memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16) == 0;
        printf("fixture n=%u: native path taken: %d, state equal: %d\n", cs.n, nat, same);
        /* the bench re-runs on the (already written) LS: values stay plain */
        for (int pass = 0; pass < 2; pass++) {
            if (pass) printf("--- second pass ---\n");
            bench_one("reference lifted (avx2)", 0, hz);
            if (g_gt6_audio_avx512) bench_one("reference lifted (avx512)", 1, hz);
            bench_one("native + exit", 2, hz);
        }
        printf("(declines so far: gates %llu count %llu pattern %llu page %llu range %llu)\n", g_audtverb8320_stat[1], g_audtverb8320_stat[2], g_audtverb8320_stat[3], g_audtverb8320_stat[4], g_audtverb8320_stat[5]);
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
    static const int clsw[8] = { 30, 8, 14, 12, 8, 10, 10, 8 };
    for (unsigned long long i = 0; i < n; i++) {
        int k = (int)(rnd() % 100u), cls = 0;
        for (; cls < 7; cls++) { if (k < clsw[cls]) break; k -= clsw[cls]; }
        build_case(cls);
        one_call();
    }
    const unsigned long long rcalls = g_calls, rnat = g_native;
    unsigned long long cc[9], cn[9]; memcpy(cc, g_class_calls, sizeof cc); memcpy(cn, g_class_native, sizeof cn);
    /* edge sweep: the alphabet in the coefficient lanes, the state and the data, n = 1, a lane at a time */
    unsigned long long ecalls = 0;
    for (int a = 0; a < 14; a++) for (int b = 0; b < 14; b++) for (int c = 0; c < 14; c++) for (int d = 0; d < 14; d++) {
        build_case(3);
        cs.n = 1u + (uint32_t)((a + b) & 1u);
        make_pattern(0, cs.pat);
        load_case();
        const uint32_t lane = rnd() % 4u;
        ctxA.gpr[11]._u32[lane] = ALPHA[a]; ctxA.gpr[16]._u32[(lane + 1) & 3] = ALPHA[b]; ctxA.gpr[7]._u32[(lane + 2) & 3] = ALPHA[c];
        ctxA.gpr[15]._u32[lane] = ALPHA[(a + b) % 14];
        put_ls(cs.r8 + 4u * lane, ALPHA[d]); put_ls(cs.r9 + 4u * lane, ALPHA[(c + d) % 14]);
        memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
        g_calls++; g_class_calls[3]++;
        run_ref(&ctxA); const int hitsA = exit_hits;
        const int nat = run_new(&ctxB); const int hitsB = exit_hits;
        g_native += nat;
        compare_and_count(3, nat, hitsA, hitsB, "edge sweep");
        ecalls++;
    }
    /* resident-code-page case: the lifted leaf reports the write, the native one must decline when a written quad is under it */
    unsigned long long cp_native = 0, cp_calls = 0;
    for (int i = 0; i < 6000; i++) {
        build_case(0);
        const uint32_t addr = (cs.r8 + 16u * (rnd() % cs.n)) & SPU_LS_MASK & ~0xFu;
        const uint32_t pg = addr >> SPU_CODE_PAGE_SHIFT;
        ctxA.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63); ctxB.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63);
        const unsigned long long before = g_native;
        one_call(); cp_calls++;
        cp_native += g_native - before;
        ctxA.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63)); ctxB.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63));
    }
    QueryPerformanceCounter(&t1);
    static const char* cname[8] = { "0 realistic", "1 wide magnitude", "2 cancellation set", "3 edge alphabet", "4 operand() everywhere", "5 structure stress", "6 tiny products", "7 sparse extended value" };
    printf("random calls %llu (+ %llu edge-sweep, + %llu code-page), %.1f s\n", rcalls, ecalls, cp_calls, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart);
    for (int c = 0; c < 8; c++)
        printf("  class %-26s calls %9llu  native path %9llu (%5.1f %%)  fell back %9llu\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0, cc[c] - cn[c]);
    printf("random part overall: native %llu of %llu (%.2f %%)\n", rnat, rcalls, 100.0 * (double)rnat / (double)rcalls);
    printf("code-page calls: native path taken in %llu of %llu (only calls whose watched page is not under a written quad may run native)\n", cp_native, cp_calls);
    printf("all calls: native %llu of %llu\n", g_native, g_calls);
    printf("native decline counters: mode/gates %llu, count/aliasing %llu, pattern %llu, code page %llu, plain range %llu; native %llu (%llu iterations)\n",
           g_audtverb8320_stat[1], g_audtverb8320_stat[2], g_audtverb8320_stat[3], g_audtverb8320_stat[4], g_audtverb8320_stat[5], g_audtverb8320_stat[0], g_audtverb8320_stat[6]);
    printf("mismatches: LS %llu, registers / exit %llu\n", g_ls_mism, g_reg_mism);
    if (g_ls_mism || g_reg_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
