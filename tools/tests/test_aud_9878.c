/* test_aud_9878.c - offline harness for the socisynth second biquad leaf LS 0x9878 ([GT6 0202]): the lifted reference loop (extracted by
 * tools/tests/extract_aud_9878.py, AVX2 and AVX-512 clones) against the native replacement aud_try_9878
 * (tools/tests/aud_leaf_new_9878.c; falls back to the lifted loop when it declines). Runs on a thread in the SPU float mode
 * (MXCSR round toward zero + flush, the x87 mark set - the same two lines the runtime uses).
 *   build: tools\tests\build_aud_9878.cmd <dir>
 *   run:   <dir>\test_aud_9878.exe bench              cycles per call, reference vs native, on a realistic call
 *          <dir>\test_aud_9878.exe fuzz [calls]       differential fuzz (default 1000000 random calls + the exhaustive edge sweep)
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
int aud_try_9878(spu_context* ctx);
extern unsigned long long g_aud9878_stat[8];

/* the exit the leaf tail-calls (0x9918, the stage counter block): a recorder */
static int exit_hits, exit_which;
void gt6_socisynth_04c00_spu_func_00009918(spu_context* ctx) { (void)ctx; exit_hits++; exit_which = 1; }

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
/* a small alphabet that makes exact zeros of both signs and cancellations common */
static uint32_t zalpha(void)
{
    static const uint32_t a[10] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u,
                                    0x00800000u, 0x80800000u, 0x40000000u, 0x7F7FFFFFu };
    return a[rnd() % 10u];
}

static void setw(uint32_t addr, uint32_t v)
{
    addr &= SPU_LS_MASK; v = __builtin_bswap32(v);
    for (uint32_t i = 0; i < 4; i++) {                                        /* byte-wise: an unaligned word at the end of the LS wraps */
        const uint8_t b = (uint8_t)(v >> (8 * i));
        ctxA.ls[(addr + i) & SPU_LS_MASK] = b; ctxB.ls[(addr + i) & SPU_LS_MASK] = b;
    }
}

typedef struct { uint32_t r7, r14, r17, sa[4], coef[5], st[4], n; int cls; } Case;   /* coef: b0 c1 b2 a1 a2; st: x1 x2 y1 y2; sa: r24 r25 r26 r27; in = r7 + r17, out = r7 + r14 */
static Case cs;

#define R_B0 23
#define R_C1 20
#define R_B2 19
#define R_A1 18
#define R_A2 21

/* live-in at 0x9918 (scratch/aud/live.py, minus r66 r80 r83 r85 r86: loaded as promoted locals by the next leaf, written before read): r17 r28-r53 r81 r82 r84 r87 r88 r126 + r0 r1 */
static const int LIVE[] = { 0, 1, 17, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53,
                            81, 82, 84, 87, 88, 126 };

static uint32_t sample_word(int n, double amp, double w, double ph, double noise)
{
    return fbits(amp * sin(w * n + ph) + noise * rfrac());
}

/* class: 0 realistic stable, 1 unstable, 2 realistic data + edge coefficients, 3 operand() everywhere, 4 tiny / huge magnitudes,
 * 5 zero alphabet, 6 structure stress with realistic values */
static void build_case(int cls, uint32_t forceN)
{
    memset(&cs, 0, sizeof cs); cs.cls = cls;
    /* structure */
    uint32_t N = 256;
    { const uint32_t k = rnd() % 100u;
      if (k < 30) N = 1 + rnd() % 256u; else if (k < 40) { static const uint32_t e[] = { 1, 2, 3, 7, 8, 9, 15, 16, 17, 255, 257, 260, 300 }; N = e[rnd() % 13u]; } }
    if (cls == 6 && rnd() % 4u == 0) N = 1 + rnd() % 300u;
    if (forceN) N = forceN;
    cs.n = N;
    uint32_t r7 = (rnd() % 8u == 0) ? 4u * (rnd() % 8u) : 0u;
    uint32_t base = 0x1000u + 16u * (rnd() % 0x2800u);                       /* the output buffer start (r7 + r14) */
    { const uint32_t k = rnd() % 100u;
      if (k < 12) base += 4u * (rnd() % 4u);
      else if (k < 15) base += 1u + rnd() % 3u;                               /* misaligned: must fall back */
      else if (k < 20) base = 0x40000u - 16u * (rnd() % 100u) - 4u * (rnd() % 8u);  /* near / over the end of the LS */
      else if (k < 22) base = 0xFFFFF000u + 4u * (rnd() % 100u); }           /* wraps in 32 bits */
    if (cls == 7) { N = 256; cs.n = N; r7 = 0; base = 0x1000u + 16u * (rnd() % 0x2800u); }   /* canonical call: the realistic-values measure */
    uint32_t ibase = base;                                                    /* the input buffer start: in place for most calls */
    { const uint32_t k = rnd() % 100u;
      if (cls != 7) {
          if (k < 18) ibase = 0x4000u + 16u * (rnd() % 0x2000u) + (rnd() % 8u == 0 ? 4u : 0u);     /* another buffer (may meet the output: must decline) */
          else if (k < 22) ibase = base + 4u * (1u + rnd() % 12u);              /* overlapping, shifted */
          else if (k < 25) ibase = base - 4u * (1u + rnd() % 12u);
          else if (k < 27) ibase = base + 4u * (N + rnd() % 3u) ;               /* right behind */
      } }
    cs.r7 = r7; cs.r14 = base - r7; cs.r17 = ibase - r7;
    const uint32_t A0 = base & SPU_LS_MASK, AI = ibase & SPU_LS_MASK;
    for (int k = 0; k < 4; k++) {
        cs.sa[k] = 16u * (rnd() % 0x3000u) + 4u * (rnd() % 4u);
        if (rnd() % 40u == 0) cs.sa[k] += 1u + rnd() % 3u;
    }
    { const uint32_t k = rnd() % 100u;
      if (k < 10) for (int j = 0; j < 4; j++) cs.sa[j] = cs.sa[0] + (j ? 4u * (rnd() % 4u) : 0);                 /* all in one quad, maybe the same word */
      else if (k < 20) { const uint32_t t = A0 + 4u * (rnd() % (N + 1u)); cs.sa[rnd() % 4u] = t; }               /* one inside the buffer */
      else if (k < 25) for (int j = 0; j < 4; j++) cs.sa[j] = A0 + 4u * (rnd() % (N + 4u)) ; }                   /* all around the buffer */

    /* values */
    double amp = ldexp(1.0, -12 + (int)(rnd() % 16u)) * (0.5 + 0.5 * fabs(rfrac()));
    const double w = 0.02 + 3.0 * fabs(rfrac()), ph = 6.28 * rfrac(), noise = amp * (rnd() % 3u ? 0.02 : 0.7);
    double a2 = 0.95 * rfrac(), a1 = 0.95 * (1.0 + a2) * rfrac();
    double co[3] = { 2.0 * rfrac(), 2.0 * rfrac(), 2.0 * rfrac() };
    for (int j = 0; j < 3; j++) if (rnd() % 12u == 0) co[j] = 0.0;
    cs.coef[0] = fbits(co[0]); cs.coef[1] = fbits(co[1]); cs.coef[2] = fbits(co[2]); cs.coef[3] = fbits(a1); cs.coef[4] = fbits(a2);
    for (int j = 0; j < 4; j++) cs.st[j] = (rnd() % 8u == 0) ? 0u : fbits(amp * rfrac());
    uint32_t (*dat)(int) = 0; (void)dat;
    for (uint32_t n = 0; n < N + 8u; n++) {
        uint32_t v;
        switch (cls) {
        case 3: v = operand(); break;
        case 4: if (rnd() % 2u) v = (rnd() & 0x80000000u) | ((1u + rnd() % 30u) << 23) | (rnd() & 0x7FFFFFu);
                else v = (rnd() & 0x80000000u) | ((200u + rnd() % 55u) << 23) | (rnd() & 0x7FFFFFu); break;
        case 5: v = zalpha(); break;
        default: v = (rnd() % 64u == 0 && cls != 0) ? 0u : sample_word((int)n, amp, w, ph, noise); break;
        }
        setw(AI + 4u * n, v);                                                 /* N+8 words: the 8 beyond the loop must survive */
    }
    switch (cls) {
    case 1: { const double s1 = (rnd() & 1u) ? 1.0 : -1.0, s2 = (rnd() & 1u) ? 1.0 : -1.0;
              cs.coef[3] = fbits(s1 * (2.0 + 48.0 * fabs(rfrac()))); cs.coef[4] = fbits(s2 * (1.0 + 20.0 * fabs(rfrac()))); } break;
    case 2: for (int j = 0; j < 5; j++) if (rnd() % 2u) cs.coef[j] = (rnd() % 2u) ? operand() : zalpha(); break;
    case 3: for (int j = 0; j < 5; j++) cs.coef[j] = operand(); for (int j = 0; j < 4; j++) cs.st[j] = operand(); break;
    case 4: for (int j = 0; j < 5; j++) cs.coef[j] = (rnd() & 0x80000000u) | ((rnd() % 2u ? 1u + rnd() % 40u : 110u + rnd() % 30u) << 23) | (rnd() & 0x7FFFFFu);
            for (int j = 0; j < 4; j++) cs.st[j] = (rnd() & 0x80000000u) | ((1u + rnd() % 254u) << 23) | (rnd() & 0x7FFFFFu); break;
    case 5: for (int j = 0; j < 5; j++) cs.coef[j] = zalpha(); for (int j = 0; j < 4; j++) cs.st[j] = zalpha(); break;
    default: break;
    }
}

static void apply_case(void)
{
    spu_context_init(&ctxA, 0);   /* keeps nothing: re-seat the LS pointer; LS bytes are restored by the caller */
}

static unsigned long long g_ls_mism, g_live_mism, g_calls, g_native;
static unsigned long long g_other_reg[128], g_class_calls[8], g_class_native[8];
static int g_verbose_fail = 0;
static unsigned long long g_exit1, g_exit2;

static void load_regs(void)
{
    /* garbage lanes: every register lane random (operand classes or realistic floats); lane 0 of the loop's inputs set below */
    for (int r = 0; r < 128; r++)
        for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001);
    ctxA.gpr[7]._u32[0] = cs.r7; ctxA.gpr[22]._u32[0] = cs.r7 + 4u * cs.n; ctxA.gpr[14]._u32[0] = cs.r14; ctxA.gpr[17]._u32[0] = cs.r17;
    ctxA.gpr[24]._u32[0] = cs.sa[0]; ctxA.gpr[25]._u32[0] = cs.sa[1]; ctxA.gpr[26]._u32[0] = cs.sa[2]; ctxA.gpr[27]._u32[0] = cs.sa[3];
    ctxA.gpr[R_B0]._u32[0] = cs.coef[0]; ctxA.gpr[R_C1]._u32[0] = cs.coef[1]; ctxA.gpr[R_B2]._u32[0] = cs.coef[2];
    ctxA.gpr[R_A1]._u32[0] = cs.coef[3]; ctxA.gpr[R_A2]._u32[0] = cs.coef[4];
    ctxA.gpr[13]._u32[0] = cs.st[0]; ctxA.gpr[15]._u32[0] = cs.st[1]; ctxA.gpr[10]._u32[0] = cs.st[2]; ctxA.gpr[11]._u32[0] = cs.st[3];
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
}

static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d N %u r7 %X r14 %08X r17 %08X sa %08X %08X %08X %08X\n  b0 %08X c1 %08X b2 %08X a1 %08X a2 %08X  x1 %08X x2 %08X y1 %08X y2 %08X\n",
            why, cs.cls, cs.n, cs.r7, cs.r14, cs.r17, cs.sa[0], cs.sa[1], cs.sa[2], cs.sa[3], cs.coef[0], cs.coef[1], cs.coef[2],
            cs.coef[3], cs.coef[4], cs.st[0], cs.st[1], cs.st[2], cs.st[3]);
}

static void run_ref(spu_context* c) { exit_hits = 0; exit_which = 0; trace_ctx = c; c->pc = 0; c->steps = 1000; aud_ref_avx2(c); }
static int run_new(spu_context* c)
{
    exit_hits = 0; exit_which = 0; trace_ctx = c; c->pc = 0; c->steps = 1000;
    if (aud_try_9878(c)) { c->pc = 0x9918; gt6_socisynth_04c00_spu_func_00009918(c); return 1; }
    aud_ref_avx2(c);                                                          /* declined: the lifted loop on the untouched LS */
    return 0;
}

static unsigned fails_printed;
static void one_call(void)
{
    if (getenv("AUD_DBG") && g_calls < 3) fprintf(stderr, "call %llu start: LS equal %d  nA %p nB %p\n", g_calls, memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) == 0, (void*)ctxA.ls, (void*)ctxB.ls);
    load_regs();
    static unsigned char dbgLS[SPU_LS_SIZE]; static u128 dbgG[128];
    if (getenv("AUD_DBG")) { memcpy(dbgLS, ctxA.ls, SPU_LS_SIZE); memcpy(dbgG, ctxA.gpr, sizeof dbgG);
        if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) || memcmp(ctxA.gpr, ctxB.gpr, sizeof dbgG)) fprintf(stderr, "dbg: start state differs\n"); }
    g_calls++; g_class_calls[cs.cls]++;
    run_ref(&ctxA); const int hitsA = exit_hits, whichA = exit_which;
    const int nat = run_new(&ctxB); const int hitsB = exit_hits, whichB = exit_which;
    g_native += nat; g_class_native[cs.cls] += nat;
    int bad = 0;
    if (getenv("AUD_DBG") && memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) && !nat) {
        for (int r = 0; r < 128; r++) if (memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16)) fprintf(stderr, "dbg: reg r%d differs %08X %08X\n", r, ctxA.gpr[r]._u32[0], ctxB.gpr[r]._u32[0]);
        fprintf(stderr, "dbg: steps %llu %llu pc %X %X hits %d %d\n", (unsigned long long)ctxA.steps, (unsigned long long)ctxB.steps, (unsigned)ctxA.pc, (unsigned)ctxB.pc, hitsA, hitsB);
    }
    if (whichA == 1) g_exit1++; else if (whichA == 2) g_exit2++;
    if (hitsA != 1 || hitsB != 1 || whichA != whichB || ctxA.pc != ctxB.pc) { bad = 1; if (fails_printed++ < 20) print_case("exit"); }
    if (memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE)) {
        g_ls_mism++; bad = 1;
        if (fails_printed++ < 20) {
            print_case("LS");
            unsigned shown = 0, lo = 0xFFFFFFFFu, hi = 0, cnt = 0;
            for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) { if (i < lo) lo = i; hi = i; cnt++; }
            fprintf(stderr, "  differing words %u, range %05X..%05X, native=%d, A0 %05X\n", cnt, lo, hi, nat, (cs.r7 + cs.r14) & SPU_LS_MASK);
            for (uint32_t i = 0; i < SPU_LS_SIZE && shown < 6; i += 4)
                if (memcmp(ctxA.ls + i, ctxB.ls + i, 4)) { uint32_t a, b; memcpy(&a, ctxA.ls + i, 4); memcpy(&b, ctxB.ls + i, 4);
                    fprintf(stderr, "  LS %05X: ref %08X native %08X\n", i, __builtin_bswap32(a), __builtin_bswap32(b)); shown++; }
        }
        memcpy(ctxB.ls, ctxA.ls, SPU_LS_SIZE);                                /* resync and go on */
    }
    for (unsigned k = 0; k < sizeof LIVE / sizeof LIVE[0]; k++)
        if (memcmp(&ctxA.gpr[LIVE[k]], &ctxB.gpr[LIVE[k]], 16)) { g_live_mism++; bad = 1; if (fails_printed++ < 20) { print_case("live reg"); fprintf(stderr, "  r%d\n", LIVE[k]); } }
    for (int r = 0; r < 128; r++) {
        int live = 0; for (unsigned k = 0; k < sizeof LIVE / sizeof LIVE[0]; k++) if (LIVE[k] == r) live = 1;
        if (!live && memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16)) g_other_reg[r]++;
    }
    (void)bad;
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
    do { QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 5 < f.QuadPart);   /* 200 ms */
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
        memcpy(c->ls, savedA, SPU_LS_SIZE);                                   /* restore the buffer and state quads */
        memcpy(c->gpr, savedG, sizeof c->gpr);
        exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 1000;
        _mm_lfence(); const unsigned long long a = __rdtsc(); _mm_lfence();
        if (which == 0) aud_ref_avx2(c); else if (which == 1) aud_ref_avx512(c);
        else { if (aud_try_9878(c)) gt6_socisynth_04c00_spu_func_00009918(c); else aud_ref_avx2(c); }
        _mm_lfence(); const unsigned long long b = __rdtsc(); _mm_lfence();
        if (run >= 200) t[run - 200] = b - a;
        if (exit_hits != 1) { printf("bench: exit not reached\n"); return; }
    }
    qsort(t, RUNS, sizeof t[0], cmp_u64);
    printf("%-26s median %8llu TSC ticks = %9.0f ns   (p10 %llu, p90 %llu)\n", name, t[RUNS / 2], (double)t[RUNS / 2] * 1e9 / hz, t[RUNS / 10], t[RUNS * 9 / 10]);
}

static void bench(void)
{
    printf("bench: realistic call, N = 256, all values in the plain range; time of the call incl. the exit recorder\n");
    const double hz = tsc_hz();
    printf("TSC %.0f MHz   avx512 clone available: %d\n", hz / 1e6, g_gt6_audio_avx512);
    /* one realistic fixture: stable filter, a decaying sine in the buffer, state quads apart */
    build_case(0, 256);
    cs.r7 = 0; cs.r14 = 0x10000; cs.r17 = 0x10000;   /* in place, the 1024-byte stage buffer of the game */
    for (int k = 0; k < 4; k++) cs.sa[k] = 0x20000u + 16u * (unsigned)k + 4u * (unsigned)k;
    { const double a2 = -0.6, a1 = -0.9; cs.coef[0] = fbits(0.3); cs.coef[1] = fbits(0.5); cs.coef[2] = fbits(0.2); cs.coef[3] = fbits(a1); cs.coef[4] = fbits(a2); }
    cs.st[0] = fbits(0.01); cs.st[1] = fbits(-0.02); cs.st[2] = fbits(0.005); cs.st[3] = fbits(0.0);
    for (uint32_t n = 0; n < 256; n++) setw(0x10000u + 4u * n, fbits(0.25 * sin(0.07 * n) + 0.003 * rfrac()));
    load_regs();
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
    memcpy(savedA, ctxA.ls, SPU_LS_SIZE); memcpy(savedG, ctxA.gpr, sizeof savedG);
    /* sanity: the native path must be taken on this fixture */
    memcpy(ctxA.ls, savedA, SPU_LS_SIZE); memcpy(ctxB.ls, savedA, SPU_LS_SIZE);
    memcpy(ctxA.gpr, savedG, sizeof ctxA.gpr); memcpy(ctxB.gpr, savedG, sizeof ctxB.gpr);
    run_ref(&ctxA); const int nat = run_new(&ctxB);
    printf("fixture: native path taken: %d, LS equal: %d\n", nat, memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) == 0);
    for (int pass = 0; pass < 2; pass++) {                                    /* second pass = the numbers to read */
        if (pass) printf("--- second pass ---\n");
        bench_one("reference lifted (avx2)", 0, hz);
        if (g_gt6_audio_avx512) bench_one("reference lifted (avx512)", 1, hz);
        bench_one("native + exit", 2, hz);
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
    (void)apply_case;
    if (!strcmp(mode, "bench")) { bench(); return 0; }

    const unsigned long long n = argc > 2 ? strtoull(argv[2], 0, 10) : 1000000ull;
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    /* 1. random calls */
    static const int clsw[8] = { 30, 10, 12, 12, 8, 4, 8, 16 };
    for (unsigned long long i = 0; i < n; i++) {
        int k = (int)(rnd() % 100u), cls = 0;
        for (; cls < 7; cls++) { if (k < clsw[cls]) break; k -= clsw[cls]; }
        build_case(cls, 0);
        one_call();
    }
    const unsigned long long rcalls = g_calls, rnat = g_native;
    unsigned long long cc[8], cn[8]; memcpy(cc, g_class_calls, sizeof cc); memcpy(cn, g_class_native, sizeof cn);
    /* 2. the exhaustive edge sweep: every coefficient from the zero alphabet, data and state from it, short and long calls */
    static const uint32_t alpha[10] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u,
                                        0x00800000u, 0x80800000u, 0x40000000u, 0x7F7FFFFFu };
    unsigned long long ecalls = 0;
    for (int a = 0; a < 10; a++) for (int b = 0; b < 10; b++) for (int c = 0; c < 10; c++) for (int d = 0; d < 10; d++) for (int e = 0; e < 10; e++) {
        static const uint32_t Ns[4] = { 8, 9, 1, 256 };
        build_case(5, Ns[(a + b + c + d + e) & 3]);
        cs.coef[0] = alpha[a]; cs.coef[1] = alpha[b]; cs.coef[2] = alpha[c]; cs.coef[3] = alpha[d]; cs.coef[4] = alpha[e];
        for (int j = 0; j < 4; j++) cs.st[j] = zalpha();
        cs.r7 = 0; cs.r14 = 0x8000; cs.r17 = 0x8000;
        for (int k = 0; k < 4; k++) cs.sa[k] = 0x20000u + 16u * (unsigned)k + 4u * (rnd() % 4u);
        for (uint32_t w = 0; w < cs.n + 8u; w++) setw(0x8000u + 4u * w, (w % 3u == 0 && w < 6) ? alpha[(w + a) % 10] : zalpha());
        one_call(); ecalls++;
    }
    /* 3. resident-code-page case: the lifted loop reports the write, the native one must decline */
    { unsigned long long before = g_native;
      for (int i = 0; i < 2000; i++) {
          build_case(0, 256); cs.r7 = 0; cs.r14 = 0x10000u; cs.r17 = 0x10000u;
          const uint32_t pg = (rnd() % 2u ? 0x10000u : cs.sa[0] & 0x3FFF0u) >> SPU_CODE_PAGE_SHIFT;
          ctxA.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63); ctxB.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63);
          one_call();
          ctxA.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63)); ctxB.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63));
      }
      printf("code-page watched calls: 2000, native path taken in %llu of them (calls touching a watched page must decline)\n", g_native - before); }
    QueryPerformanceCounter(&t1);
    static const char* cname[8] = { "0 realistic stable", "1 unstable coefs", "2 realistic + edge coefs", "3 operand() everywhere", "4 tiny / huge magnitudes", "5 zero alphabet", "6 structure stress", "7 realistic, canonical call" };
    printf("random calls %llu (+ %llu edge-sweep, + 2000 code-page), %.1f s\n", rcalls, ecalls, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart);
    for (int c = 0; c < 8; c++)
        printf("  class %-26s calls %9llu  native path %9llu (%5.1f %%)  fell back %9llu\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0, cc[c] - cn[c]);
    printf("random part overall: native %llu of %llu (%.2f %%), fell back %llu\n", rnat, rcalls, 100.0 * (double)rnat / (double)rcalls, rcalls - rnat);
    printf("all calls: native %llu of %llu\n", g_native, g_calls);
    printf("fallback reasons (native decline counters): mode/gates %llu, count %llu, address %llu, code page %llu, feed-forward range %llu, recurrence range %llu\n",
           g_aud9878_stat[1], g_aud9878_stat[2], g_aud9878_stat[3], g_aud9878_stat[4], g_aud9878_stat[5], g_aud9878_stat[6]);
    printf("mismatches: LS %llu, live registers %llu\n", g_ls_mism, g_live_mism);
    printf("other registers that differ (information; dead at the exit): ");
    int any = 0; for (int r = 0; r < 128; r++) if (g_other_reg[r]) { printf("r%d:%llu ", r, g_other_reg[r]); any = 1; }
    printf("%s\n", any ? "" : "none");
    if (g_ls_mism || g_live_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
