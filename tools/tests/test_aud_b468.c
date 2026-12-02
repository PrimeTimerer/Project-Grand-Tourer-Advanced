/* test_aud_b468.c - offline harness for the socisynth voice-record packer loop LS 0xB468 / 0xB4D0 ([GT6 0201]): the lifted
 * reference loop (extracted by tools/tests/extract_aud_b468.py) against the native replacement aud_try_b468
 * (tools/tests/aud_leaf_new_b468.c = the production file; falls back to the lifted loop when it declines). Runs on a thread in
 * the SPU float mode (MXCSR round toward zero + flush, the x87 mark set - the same two lines the runtime uses).
 *   build: tools\tests\build_aud_b468.cmd <dir>
 *   run:   <dir>\test_aud_b468.exe bench              time of one call, reference vs native, realistic voices
 *          <dir>\test_aud_b468.exe fuzz [calls]       differential fuzz (default 1000000 random calls + edge sweep + code-page calls)
 * Compared after every call: the whole 256 KB local store, the registers live at the exit 0xB530 (r19 r20 r24, plus the loop's
 * own counters r15 r16 r18 and the untouched rest the module keeps live), the exit taken.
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

void aud_ref_b468(spu_context* ctx);
int aud_try_b468(spu_context* ctx);
extern unsigned long long g_audb468_stat[8];

static int exit_hits;
void gt6_socisynth_04c00_spu_func_0000B530(spu_context* ctx) { (void)ctx; exit_hits++; }

static spu_context ctxA, ctxB;
static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)(rng >> 16); }
static double rfrac(void) { return (double)(rnd() & 0xFFFFFF) / 8388608.0 - 1.0; }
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
/* values the cfltu / fm scales make interesting: around 2^-1 .. 2^17 and the saturation edges */
static uint32_t scaled(void)
{
    const uint32_t s = (rnd() % 5u == 0) ? 0x80000000u : 0u, f = rnd() & 0x7FFFFFu;
    switch (rnd() % 6u) {
    case 0: return s | ((100u + rnd() % 60u) << 23) | f;
    case 1: return s | ((127u + rnd() % 40u) << 23) | f;
    case 2: return 0x477FFF00u + (rnd() % 512u);            /* ~65535 */
    case 3: return fbits(65535.0 + rfrac() * 2.0);
    case 4: return fbits(rfrac() * 70000.0);
    default: return s | ((1u + rnd() % 254u) << 23) | f;
    }
}

static void setb(uint32_t addr, uint8_t v) { addr &= SPU_LS_MASK; ctxA.ls[addr] = v; ctxB.ls[addr] = v; }
static void setw(uint32_t addr, uint32_t v) { for (uint32_t i = 0; i < 4; i++) setb(addr + i, (uint8_t)(v >> (24 - 8 * i))); }

typedef struct { uint32_t V0, R, P, S, count, r18; uint32_t k21, k22; int cls; } Case;
static Case cs;
static const int LIVE[] = { 0, 1, 15, 16, 18, 19, 20, 24, 81, 82, 84, 87, 88, 126 };   /* live-in at 0xB530: r19 r20 r24; r15 r16 r18 the loop counters; the rest untouched */

/* class: 0 realistic, 1 extended range / garbage everywhere, 2 scaled edge values, 3 zero alphabet, 4 structure stress, 5 canonical */
static void build_case(int cls, uint32_t forceN)
{
    memset(&cs, 0, sizeof cs); cs.cls = cls;
    uint32_t n = 1 + rnd() % 40u;
    { const uint32_t k = rnd() % 100u;
      if (k < 12) n = 1 + rnd() % 3u;
      else if (k < 22) { static const uint32_t e[] = { 1, 2, 16, 24, 32, 64, 100, 255 }; n = e[rnd() % 8u]; } }
    if (forceN) n = forceN;
    cs.r18 = (rnd() % 10u == 0) ? rnd() % 5u : 0u;
    cs.count = n + cs.r18;
    if (cls == 4) { const uint32_t k = rnd() % 8u;
        if (k == 0) cs.count = 0; else if (k == 1) cs.count = (uint32_t)-(int32_t)(rnd() % 4u); else if (k == 2) cs.count = 1025u + rnd() % 30u;
        else if (k == 3) cs.count = 1024u + cs.r18; }
    uint32_t eff = (int32_t)cs.count - (int32_t)cs.r18 < 1 ? 1u : cs.count - cs.r18;
    cs.S = (cls == 4 && rnd() % 12u == 0) ? 16u * (rnd() % 60u) : 656u;
    cs.R = (rnd() % 12u == 0) ? 16u * (rnd() % 8u) : 0u;
    cs.V0 = 0x1000u + 16u * (rnd() % 0x1000u);
    const uint32_t span = 656u * (eff > 1 ? eff - 1u : 0u) + 0x210u + 16u;
    cs.P = 0x20000u + 8u * (rnd() % 0x1000u);
    if (cs.V0 + cs.R + span > 0x1E000u) cs.V0 = 0x1000u + 16u * (rnd() % 0x100u);
    { const uint32_t k = rnd() % 100u;
      if (k < 6) cs.P = 4u * (rnd() % 0x4000u);                                  /* 4 aligned: decline when not 8 aligned */
      else if (k < 8) cs.P = 1u + rnd() % 0x20000u;                              /* odd */
      else if (k < 14) cs.P = cs.V0 + cs.R + 16u * (rnd() % (span / 16u + 4u)) + 8u * (rnd() % 2u);       /* into the voices: must decline */
      else if (k < 18) cs.P = cs.V0 + cs.R - 24u * eff - 8u * (rnd() % 3u);      /* just below */
      else if (k < 22) cs.P = cs.V0 + cs.R + span - 16u + 8u * (rnd() % 4u);     /* around the end of the array */
      else if (k < 26) cs.P = 0x40000u - 24u * eff + 8u * (rnd() % 6u) - 24u;    /* near / over the end of the LS */
      else if (k < 28) cs.P = 0xFFFFFFF8u - 8u * (rnd() % 4u); }
    cs.P &= (cls == 4 && rnd() % 20u == 0) ? 0xFFFFFFFFu : cs.P;
    if (cls == 5) { cs.count = 16; cs.r18 = 0; eff = 16; cs.S = 656; cs.R = 0; cs.V0 = 0x1000; cs.P = 0x20000; }
    /* operands */
    switch (cls) {
    case 0: case 5: cs.k21 = fbits(rfrac() * 4.0 * 20.0); cs.k22 = fbits(rfrac() * 30.0); break;
    case 1: cs.k21 = operand(); cs.k22 = operand(); break;
    case 2: cs.k21 = scaled(); cs.k22 = scaled(); break;
    case 3: { static const uint32_t a[8] = { 0, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x00800000u, 0x80400000u, 0x7F7FFFFFu, 0x477FFF00u };
              cs.k21 = a[rnd() % 8u]; cs.k22 = a[rnd() % 8u]; } break;
    default: cs.k21 = (rnd() % 2u) ? operand() : scaled(); cs.k22 = (rnd() % 2u) ? operand() : scaled(); break;
    }
    /* the voice records and the output area: random bytes under the structured fields */
    const uint32_t vcount = eff + 2u;
    for (uint32_t i = 0; i < vcount && i < 1100u; i++) {
        const uint32_t V = cs.V0 + cs.R + 656u * i;
        for (uint32_t b = 0; b < 656u; b += 4u) {
            uint32_t w;
            if (cls == 1) w = operand(); else if (cls == 3 && rnd() % 2u) w = 0; else w = rnd() | (rnd() << 16);
            if (cls == 0 || cls == 5) { if ((b >= 0x14 && b < 0x20) || (b >= 0x204 && b < 0x210) || (b >= 0x134 && b < 0x140)) w = (rnd() % 3u) ? 0xFFFFFFFFu : (rnd() & 0xFFu); }
            setw(V + b, w);
        }
        uint32_t f1, f2, f3;
        switch (cls) {
        case 0: case 5: f1 = fbits(rfrac() * 0.9); f2 = fbits(rfrac() * 2.0); f3 = fbits(rfrac() * 60000.0 + 30000.0); break;
        case 1: f1 = operand(); f2 = operand(); f3 = operand(); break;
        case 2: f1 = scaled(); f2 = scaled(); f3 = scaled(); break;
        case 3: { static const uint32_t a[8] = { 0, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x00800000u, 0x80400000u, 0x7F7FFFFFu, 0x477FFF00u };
                  f1 = a[rnd() % 8u]; f2 = a[rnd() % 8u]; f3 = a[rnd() % 8u]; } break;
        default: f1 = (rnd() % 2u) ? operand() : scaled(); f2 = (rnd() % 2u) ? operand() : scaled(); f3 = (rnd() % 2u) ? operand() : scaled(); break;
        }
        setw(V + 0x0C, f1); setw(V + 0x10, f2); setw(V + 0x208, f3);
    }
}

static unsigned long long g_ls_mism, g_live_mism, g_calls, g_native, g_class_calls[8], g_class_native[8], g_other_reg[128];

static void load_regs(void)
{
    for (int r = 0; r < 128; r++)
        for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001);
    for (int l = 0; l < 4; l++) {                                             /* the loop's inputs: the preferred word is the real value */
        ctxA.gpr[17]._u32[l] = cs.V0; ctxA.gpr[16]._u32[l] = cs.R; ctxA.gpr[15]._u32[l] = cs.P;
        ctxA.gpr[23]._u32[l] = cs.S; ctxA.gpr[19]._u32[l] = cs.count; ctxA.gpr[18]._u32[l] = cs.r18;
    }
    if (rnd() % 4u == 0) for (int l = 1; l < 4; l++) { ctxA.gpr[17]._u32[l] = rnd(); ctxA.gpr[16]._u32[l] = rnd(); ctxA.gpr[15]._u32[l] = rnd(); ctxA.gpr[18]._u32[l] = rnd(); ctxA.gpr[19]._u32[l] = rnd(); ctxA.gpr[23]._u32[l] = rnd(); }
    ctxA.gpr[21]._u32[0] = cs.k21; ctxA.gpr[22]._u32[0] = cs.k22;
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
}

static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d count %d r18 %u V0 %05X R %X P %08X S %u k21 %08X k22 %08X\n", why, cs.cls, (int)cs.count, cs.r18, cs.V0, cs.R, cs.P, cs.S, cs.k21, cs.k22);
}

static void run_ref(spu_context* c) { exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 1000; aud_ref_b468(c); }
static int run_new(spu_context* c)
{
    exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 1000;
    if (aud_try_b468(c)) { c->pc = 0xB530; gt6_socisynth_04c00_spu_func_0000B530(c); return 1; }
    aud_ref_b468(c);
    return 0;
}

static unsigned fails_printed;
static void one_call(void)
{
    load_regs();
    g_calls++; g_class_calls[cs.cls]++;
    run_ref(&ctxA); const int hitsA = exit_hits;
    const int nat = run_new(&ctxB); const int hitsB = exit_hits;
    g_native += nat; g_class_native[cs.cls] += nat;
    if (hitsA != 1 || hitsB != 1 || ctxA.pc != ctxB.pc) { g_live_mism++; if (fails_printed++ < 20) print_case("exit"); }
    if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE)) {
        g_ls_mism++;
        if (fails_printed++ < 20) {
            print_case("LS");
            unsigned shown = 0, cnt = 0;
            for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) cnt++;
            fprintf(stderr, "  differing words %u, native=%d\n", cnt, nat);
            for (uint32_t i = 0; i < SPU_LS_SIZE && shown < 6; i += 4)
                if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) { uint32_t a, b; memcpy(&a, ctxA.ls + i, 4); memcpy(&b, ctxB.ls + i, 4);
                    fprintf(stderr, "  LS %05X: ref %08X native %08X\n", i, __builtin_bswap32(a), __builtin_bswap32(b)); shown++; }
        }
        memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);
    }
    for (unsigned k = 0; k < sizeof LIVE / sizeof LIVE[0]; k++)
        if (memcmp(&ctxA.gpr[LIVE[k]], &ctxB.gpr[LIVE[k]], 16)) { g_live_mism++; if (fails_printed++ < 20) { print_case("live reg"); fprintf(stderr, "  r%d ref %08X native %08X\n", LIVE[k], ctxA.gpr[LIVE[k]]._u32[0], ctxB.gpr[LIVE[k]]._u32[0]); } }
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
static void bench_one(const char* name, int which, double hz)
{
    enum { RUNS = 20000 };
    static unsigned long long t[RUNS];
    spu_context* c = &ctxA;
    for (int run = 0; run < RUNS + 200; run++) {
        memcpy(c->ls, savedA, SPU_LS_SIZE); memcpy(c->gpr, savedG, sizeof c->gpr);
        exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 1000;
        _mm_lfence(); const unsigned long long a = __rdtsc(); _mm_lfence();
        if (which == 0) aud_ref_b468(c);
        else if (aud_try_b468(c)) gt6_socisynth_04c00_spu_func_0000B530(c); else aud_ref_b468(c);
        _mm_lfence(); const unsigned long long b = __rdtsc(); _mm_lfence();
        if (run >= 200) t[run - 200] = b - a;
        if (exit_hits != 1) { printf("bench: exit not reached\n"); return; }
    }
    qsort(t, RUNS, sizeof t[0], cmp_u64);
    printf("%-34s median %8llu ticks = %9.0f ns   (p10 %llu, p90 %llu)\n", name, t[RUNS / 2], (double)t[RUNS / 2] * 1e9 / hz, t[RUNS / 10], t[RUNS * 9 / 10]);
}

static void bench(void)
{
    const double hz = tsc_hz();
    printf("TSC %.0f MHz\n", hz / 1e6);
    static const uint32_t ns[3] = { 16, 32, 64 };
    for (int garb = 0; garb < 2; garb++) for (int q = 0; q < 3; q++) {
        build_case(garb ? 1 : 5, ns[q]);
        cs.V0 = 0x1000; cs.R = 0; cs.P = 0x20000; cs.S = 656; cs.r18 = 0; cs.count = ns[q];
        cs.k21 = fbits(40.0); cs.k22 = fbits(7.5);
        /* realistic voices: the structured fields plain floats; garbage = the other words of the record are extended range (0xFFFFFFFF) or small ints */
        for (uint32_t i = 0; i < ns[q]; i++) {
            const uint32_t V = 0x1000u + 656u * i;
            for (uint32_t b = 0; b < 656u; b += 4u) setw(V + b, rnd() | (rnd() << 16));
            setw(V + 0x0C, fbits(0.3 + 0.01 * i)); setw(V + 0x10, fbits(1.5 + 0.1 * i)); setw(V + 0x208, fbits(0.7 + 0.01 * i));
            if (garb) { setw(V + 0x14, 0xFFFFFFFFu); setw(V + 0x18, 0x7F800001u); setw(V + 0x1C, 0xC0000000u | (i & 7u)); setw(V + 0x10 + 0x2F8 + 0x0, fbits(0.7 + 0.01 * i)); }
            else { setw(V + 0x14, 0x00000003u); setw(V + 0x18, 0x00000001u); setw(V + 0x1C, 0x00000010u); }
            if (garb) { setw(V + 0x210, 0xFFFFFFFFu); setw(V + 0x214, 0xFFFFFFFFu); setw(V + 0x20C, 0xFFFFFFFFu); setw(V + 0x10, fbits(1.5 + 0.1 * i)); }
        }
        load_regs();
        for (int l = 0; l < 4; l++) { ctxA.gpr[21]._u32[l] = (l == 0 || !garb) ? fbits(40.0) : 0x7F800000u | (rnd() & 0x7FFFFF); ctxA.gpr[22]._u32[l] = (l == 0 || !garb) ? fbits(7.5) : 0xFFFFFFFFu; }
        memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
        memcpy(savedA, ctxA.ls, SPU_LS_SIZE); memcpy(savedG, ctxA.gpr, sizeof savedG);
        memcpy(ctxA.ls, savedA, SPU_LS_SIZE); memcpy(ctxB.ls, savedA, SPU_LS_SIZE);
        memcpy(ctxA.gpr, savedG, sizeof ctxA.gpr); memcpy(ctxB.gpr, savedG, sizeof ctxB.gpr);
        run_ref(&ctxA); const int nat = run_new(&ctxB);
        printf("--- %u voices, %s lanes: native path taken %d, LS equal %d\n", ns[q], garb ? "garbage (extended range)" : "clean", nat, memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) == 0);
        for (int pass = 0; pass < 2; pass++) {
            bench_one("reference lifted", 0, hz);
            bench_one("native + exit", 1, hz);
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
    static const int clsw[6] = { 30, 12, 20, 8, 10, 20 };
    for (unsigned long long i = 0; i < n; i++) {
        int k = (int)(rnd() % 100u), cls = 0;
        for (; cls < 5; cls++) { if (k < clsw[cls]) break; k -= clsw[cls]; }
        build_case(cls, 0);
        one_call();
    }
    const unsigned long long rcalls = g_calls, rnat = g_native;
    unsigned long long cc[8], cn[8]; memcpy(cc, g_class_calls, sizeof cc); memcpy(cn, g_class_native, sizeof cn);
    /* 2. edge sweep: r21 / r22 / the three voice floats from an edge alphabet, one to three voices */
    static const uint32_t alpha[12] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u, 0x00800000u,
                                        0x7F7FFFFFu, 0x7F800000u, 0xFFFFFFFFu, 0x477FFF00u, 0x47800000u };
    unsigned long long ecalls = 0;
    for (int a = 0; a < 12; a++) for (int b = 0; b < 12; b++) for (int c = 0; c < 12; c++) for (int d = 0; d < 12; d++) {
        const uint32_t nv = 1u + (uint32_t)(a + b + c + d) % 3u;
        build_case(3, nv);
        cs.P = 0x20000; cs.V0 = 0x1000; cs.R = 0; cs.S = 656; cs.r18 = 0; cs.count = nv;
        cs.k21 = alpha[a]; cs.k22 = alpha[b];
        for (uint32_t i = 0; i < nv; i++) {
            const uint32_t V = 0x1000u + 656u * i;
            setw(V + 0x0C, alpha[(c + i) % 12]); setw(V + 0x10, alpha[(d + i) % 12]); setw(V + 0x208, alpha[(c + d + i) % 12]);
        }
        one_call(); ecalls++;
    }
    /* 3. resident code page under the output (and elsewhere): the lifted write reports it, the native one must decline */
    { unsigned long long before = g_native;
      for (int i = 0; i < 2000; i++) {
          build_case(0, 0); cs.P = 0x20000u + 8u * (rnd() % 0x100u); if (cs.V0 + cs.R + 656u * 64u > 0x1E000u) cs.V0 = 0x1000u;
          const uint32_t pg = (rnd() % 2u ? cs.P : cs.P + 24u * (cs.count > 1 ? cs.count - 1u : 0u)) >> SPU_CODE_PAGE_SHIFT;
          ctxA.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63); ctxB.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63);
          one_call();
          ctxA.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63)); ctxB.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63));
      }
      printf("code-page watched calls: 2000, native path taken in %llu of them\n", g_native - before); }
    QueryPerformanceCounter(&t1);
    static const char* cname[6] = { "0 realistic", "1 extended range everywhere", "2 scaled edge values", "3 zero alphabet", "4 structure stress", "5 canonical (16 voices)" };
    printf("random calls %llu (+ %llu edge-sweep, + 2000 code-page), %.1f s\n", rcalls, ecalls, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart);
    for (int c = 0; c < 6; c++)
        printf("  class %-28s calls %9llu  native %9llu (%5.1f %%)  fell back %9llu\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0, cc[c] - cn[c]);
    printf("random part overall: native %llu of %llu (%.2f %%)\n", rnat, rcalls, 100.0 * (double)rnat / (double)rcalls);
    printf("all calls: native %llu of %llu\n", g_native, g_calls);
    printf("fallback reasons: diagnostics %llu, stride / alignment %llu, count %llu, address %llu, output meets voices %llu, code page %llu\n",
           g_audb468_stat[1], g_audb468_stat[2], g_audb468_stat[3], g_audb468_stat[4], g_audb468_stat[5], g_audb468_stat[6]);
    printf("mismatches: LS %llu, live registers / exit %llu\n", g_ls_mism, g_live_mism);
    printf("other registers that differ (information; dead at the exit): ");
    int any = 0; for (int r = 0; r < 128; r++) if (g_other_reg[r]) { printf("r%d:%llu ", r, g_other_reg[r]); any = 1; }
    printf("%s\n", any ? "" : "none");
    if (g_ls_mism || g_live_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
