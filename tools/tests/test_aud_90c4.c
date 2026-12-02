/* test_aud_90c4.c - offline harness for the socisynth resampler leaf LS 0x90C4 ([GT6 0222]): the lifted reference leaf
 * (extracted by tools/tests/extract_aud_90c4.py, AVX2 and AVX-512 clones) against the native replacement aud_try_90c4
 * (tools/tests/aud_leaf_new_90c4.c = the production file; falls back to the lifted leaf when it declines). Runs on a thread in
 * the SPU float mode (MXCSR round toward zero + flush, the x87 mark set - the same two lines the runtime uses).
 *   build: tools\tests\build_aud_90c4.cmd <dir>
 *   run:   <dir>\test_aud_90c4.exe bench              time of one call, lifted AVX2 / lifted AVX-512 / native
 *          <dir>\test_aud_90c4.exe fuzz [calls]       differential fuzz (default 1000000 random calls + edge sweeps)
 * Compared after every call: the whole 256 KB local store, ALL 128 registers (every lane), the exit taken (0xA058 / 0x9180).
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
int aud_try_90c4(spu_context* ctx);
extern unsigned long long g_aud90c4_stat[10];

static int exit_hits, exit_which;
void gt6_socisynth_04c00_spu_func_0000A058(spu_context* ctx) { (void)ctx; exit_hits++; exit_which = 1; }
void gt6_socisynth_04c00_spu_func_00009180(spu_context* ctx) { (void)ctx; exit_hits++; exit_which = 2; }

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
/* plain values of extreme magnitude: products overflow / underflow, big cancellations */
static uint32_t extreme(void)
{
    const uint32_t s = rnd() & 0x80000000u, f = rnd() & 0x7FFFFFu;
    switch (rnd() % 6u) {
    case 0: return s | ((1u + rnd() % 24u) << 23) | f;
    case 1: return s | ((230u + rnd() % 25u) << 23) | f;
    case 2: return s | ((100u + rnd() % 56u) << 23) | f;
    case 3: return s | ((127u - 12u + rnd() % 24u) << 23) | f;
    case 4: return s | ((rnd() % 2u ? 0x7Eu : 0x7Fu) << 23) | f;
    default: return s | ((1u + rnd() % 254u) << 23) | f;
    }
}
static const uint32_t alpha[16] = { 0x00000000u, 0x80000000u, 0x00400000u, 0x80000001u, 0x3F800000u, 0xBF800000u, 0x00800000u, 0x7F7FFFFFu,
                                    0x7F7FFFFEu, 0x5F800000u, 0x1F800000u, 0x007FFFFFu, 0x80800000u, 0xFF7FFFFFu, 0x3F7FFFFFu, 0x7F800000u };

static void setb(uint32_t addr, uint8_t v) { addr &= SPU_LS_MASK; ctxA.ls[addr] = v; ctxB.ls[addr] = v; }
static void setw(uint32_t addr, uint32_t v) { for (uint32_t i = 0; i < 4; i++) setb(addr + i, (uint8_t)(v >> (24 - 8 * i))); }

enum { CTRL = 0x0E000, TBL = 0x10000, DAT = 0x18000, OUTB = 0x20000, STATE = 0x24000 };

typedef struct {
    int cls;
    uint32_t r17, r21, r12, r13, r14, r16, r20, r22, r23, r11, r15, r19;
    uint32_t r18[4];
    uint32_t ctrl[4][4];
    int badctrl;
} Case;
static Case cs;
static const uint32_t REV[4] = { 0x0C0D0E0Fu, 0x08090A0Bu, 0x04050607u, 0x00010203u };

/* value generator of a class: kind 0 realistic, 1 sparse extended range, 2 extreme plain, 3 zero alphabet, 4 dense operand */
static uint32_t gen_val(int cls, int sparse)
{
    switch (cls) {
    case 1: return (sparse ? rnd() % 150u == 0 : rnd() % 3u == 0) ? operand() : fbits(rfrac() * 0.5);
    case 2: return extreme();
    case 3: return alpha[rnd() % 16u];
    case 9: return fbits(rfrac() * 0.5);
    case 6: {                                                        /* mixture: tiny (products underflow), zeros of both signs, denormals, big gaps */
        const uint32_t sg = rnd() & 0x80000000u, fr = rnd() & 0x7FFFFFu;
        switch (rnd() % 10u) {
        case 0: case 1: case 2: case 3: return fbits(rfrac() * 0.5);
        case 4: return sg | ((1u + rnd() % 40u) << 23) | fr;
        case 5: return sg;
        case 6: return sg | fr;
        case 7: return sg | ((100u + rnd() % 40u) << 23) | fr;
        case 8: return sg | ((126u + rnd() % 2u) << 23) | (rnd() % 2u ? 0u : fr);
        default: return sg | ((60u + rnd() % 130u) << 23) | fr;
        }
    }
    case 7: {                                                        /* small set: exact cancellations, zeros of both signs, wide exponent gaps */
        static const uint32_t set[] = { 0x3F800000u, 0xBF800000u, 0x3F000000u, 0xBF000000u, 0x40000000u, 0xC0000000u, 0u, 0x80000000u,
                                        0x1E800000u, 0x9E800000u, 0x53800000u, 0xD3800000u, 0x00800000u, 0x80800000u, 0x007FFFFFu, 0x3F800001u };
        return set[rnd() % 16u];
    }
    default: return fbits(rfrac() * 0.7);
    }
}

static void build_case(int cls)
{
    memset(&cs, 0, sizeof cs); cs.cls = cls;
    cs.r11 = 0; cs.r15 = 1024; cs.r19 = 4095; cs.r12 = 0;
    memcpy(cs.r18, REV, sizeof REV);
    for (int k = 0; k < 4; k++) for (int j = 0; j < 4; j++)
        cs.ctrl[k][j] = ((4u * k + 4u * j) << 24) | ((4u * k + 4u * j + 1u) << 16) | ((4u * k + 4u * j + 2u) << 8) | (4u * k + 4u * j + 3u);
    cs.r20 = CTRL; cs.r16 = TBL; cs.r13 = OUTB + 4u * (rnd() % 64u); cs.r22 = STATE; cs.r23 = (rnd() % 2u) ? 0u : rnd();
    /* positions: start 8..72 floats in, step up to 8 floats per sample (12-bit fraction) */
    static const uint32_t ph[] = { 0, 1, 3, 4, 5, 4091, 4092, 4095 };
    cs.r17 = (rnd() % 64u + 8u) << 12;
    cs.r17 |= (rnd() % 3u == 0) ? ph[rnd() % 8u] : (rnd() & 4095u);
    { const uint32_t k = rnd() % 10u;
      if (k < 5) cs.r21 = 1500u + rnd() % 30000u;
      else if (k == 5) cs.r21 = 4096u * (1u + rnd() % 8u);
      else if (k == 6) cs.r21 = (rnd() % 2u ? 4095u : 4097u) + 4096u * (rnd() % 3u);
      else if (k == 7) cs.r21 = rnd() % 8u;
      else if (k == 8) cs.r21 = 4u * (rnd() % 4096u);
      else cs.r21 = 4096u * (1u + rnd() % 3u) + (rnd() & 7u); }
    cs.r14 = DAT;
    /* the tail's two exits: r14 so that r14 + 4 * ((r17 + 256 r21) >> 12) is 16 aligned half of the time */
    { const int32_t e = (int32_t)(cs.r17 + (cs.r21 << 8)) >> 12;
      if (rnd() % 2u) cs.r14 = DAT + ((uint32_t)(-(4 * e)) & 15u); else cs.r14 = DAT + (rnd() & 15u);
      if (cs.r23 == 0 && rnd() % 8u == 0) cs.r23 = 0; }
    if (cls == 4) {                                                  /* structure stress */
        const uint32_t k = rnd() % 22u;
        const uint32_t dend = DAT + 4u * (((cs.r17 + 255u * cs.r21) >> 12) + 16u);
        switch (k) {
        case 0: cs.r13 = DAT + 4u * (rnd() % 512u); break;                                  /* into the data */
        case 1: cs.r13 = DAT - 4u * (rnd() % 300u); break;                                  /* around the data start */
        case 2: cs.r13 = dend - 4u * (rnd() % 300u); break;                                 /* the end of the data read */
        case 3: cs.r13 = TBL + 16u * (rnd() % 1030u); break;                                /* into the table */
        case 4: cs.r13 = TBL - 4u * (rnd() % 300u); break;
        case 5: cs.r13 = CTRL - 4u * (rnd() % 300u) + 4u * (rnd() % 20u); break;            /* the control quads */
        case 6: cs.r13 = 0x40000u - 4u * (rnd() % 270u); break;                             /* the end of the LS */
        case 7: cs.r13 = 0xFFFFFFF0u + (rnd() & 15u); break;                                /* wrap */
        case 8: cs.r13 = rnd(); break;
        case 9: cs.r16 = TBL + (rnd() & 15u); break;                                         /* low bits */
        case 10: cs.r16 = 0x40000u - 16u * (rnd() % 1100u); break;                           /* table at / over the end */
        case 11: cs.r16 = rnd(); break;
        case 12: cs.r20 = CTRL + (rnd() & 15u); break;
        case 13: cs.r20 = rnd(); break;
        case 14: cs.r14 = 0x40000u - 16u * (rnd() % 600u) + (rnd() & 15u); break;           /* data at the end of the LS */
        case 15: cs.r14 = rnd(); break;
        case 16: cs.r21 = (uint32_t)-(int32_t)(rnd() % 40000u); cs.r17 = (rnd() % 400u + 8u) << 12; break;   /* backwards */
        case 17: cs.r21 = rnd(); cs.r17 = rnd(); break;
        case 18: { const uint32_t j = rnd() % 3u; if (j == 0) cs.r11 = 4u; else if (j == 1) cs.r15 = 1020u + 4u * (rnd() % 3u); else cs.r19 = 4095u ^ (1u << (rnd() % 14u)); } break;
        case 19: { const uint32_t j = rnd() % 4u; cs.r18[j] = (rnd() % 2u) ? rnd() : ((0x10u + 4u * (rnd() % 4u)) << 24) | 0x00010203u + (rnd() % 2u) * 0x01010101u; cs.badctrl = 1; } break;
        case 20: cs.ctrl[rnd() % 4u][rnd() % 4u] ^= 1u << (rnd() % 32u); cs.badctrl = 1; break;
        default: cs.r12 = rnd(); cs.r11 = 0; break;
        }
    }
    /* the tables and the data: a region filled per class */
    for (uint32_t k = 0; k < 4; k++) for (uint32_t j = 0; j < 4; j++) setw(((cs.r20 & ~15u) & SPU_LS_MASK) + 16u * k + 4u * j, cs.ctrl[k][j]);
    for (uint32_t k = 0; k < 4; k++) for (uint32_t j = 0; j < 4; j++) setw(CTRL + 16u * k + 4u * j, cs.ctrl[k][j]);
    const int vcls = (cls == 4 || cls == 5) ? (cls == 5 ? 0 : 9) : cls;
    const int sparse = (rnd() % 4u != 0);
    for (uint32_t i = 0; i < 1100u; i++) {                           /* the table: smooth-ish like a window, or the class values */
        for (uint32_t j = 0; j < 4u; j++) setw(TBL + 16u * i + 4u * j, vcls == 0 ? fbits(0.5 * sin(0.003 * i * (j + 1)) + 0.01 * rfrac()) : gen_val(vcls, sparse));
    }
    for (uint32_t i = 0; i < 4200u; i++) setw(DAT + 4u * i, vcls == 0 ? fbits(0.6 * sin(0.05 * i) + 0.05 * rfrac()) : gen_val(vcls, sparse));
    if (cls == 4 && (rnd() % 3u) == 0) {                             /* copies of the table / data at the moved places */
        for (uint32_t i = 0; i < 1030u; i++) for (uint32_t j = 0; j < 4u; j++) setw(((cs.r16 & ~15u) & SPU_LS_MASK) + 16u * i + 4u * j, gen_val(9, 0));
        for (uint32_t i = 0; i < 700u; i++) setw(((cs.r14 & ~15u) & SPU_LS_MASK) + 4u * i, gen_val(9, 0));
        for (uint32_t k = 0; k < 4; k++) for (uint32_t j = 0; j < 4; j++) setw(((cs.r20 & ~15u) & SPU_LS_MASK) + 16u * k + 4u * j, cs.ctrl[k][j]);
    }
    if (cs.cls == 4 && (cs.r13 < 0x40000u)) for (uint32_t i = 0; i < 256u; i++) setw(cs.r13 + 4u * i, gen_val(9, 0));   /* old output words are plain (read-modify-write) */
}

static unsigned long long g_ls_mism, g_reg_mism, g_exit_mism, g_calls, g_native, g_class_calls[8], g_class_native[8], g_exit_nat[3];
static unsigned fails_printed;

static void load_regs(void)
{
    for (int r = 0; r < 128; r++)
        for (int l = 0; l < 4; l++) ctxA.gpr[r]._u32[l] = (rnd() % 2u) ? operand() : fbits(rfrac() * 0.001);
    for (int l = 0; l < 4; l++) {
        ctxA.gpr[17]._u32[l] = cs.r17; ctxA.gpr[21]._u32[l] = cs.r21; ctxA.gpr[12]._u32[l] = cs.r12; ctxA.gpr[13]._u32[l] = cs.r13;
        ctxA.gpr[14]._u32[l] = cs.r14; ctxA.gpr[16]._u32[l] = cs.r16; ctxA.gpr[20]._u32[l] = cs.r20; ctxA.gpr[22]._u32[l] = cs.r22;
        ctxA.gpr[23]._u32[l] = cs.r23; ctxA.gpr[11]._u32[l] = cs.r11; ctxA.gpr[15]._u32[l] = cs.r15; ctxA.gpr[19]._u32[l] = cs.r19;
        ctxA.gpr[18]._u32[l] = cs.r18[l];
    }
    if (rnd() % 3u == 0) for (int l = 1; l < 4; l++) {               /* the other lanes of the loop quads: arbitrary */
        const int rs[] = { 17, 21, 12, 13, 14, 16, 20, 22, 23, 11, 15, 19 };
        for (unsigned q = 0; q < sizeof rs / sizeof rs[0]; q++) ctxA.gpr[rs[q]]._u32[l] = rnd();
    }
    memcpy(ctxB.gpr, ctxA.gpr, sizeof ctxA.gpr);
}

static void print_case(const char* why)
{
    fprintf(stderr, "FAIL %s: cls %d r17 %08X r21 %08X r12 %08X r13 %08X r14 %08X r16 %08X r20 %08X r22 %08X r23 %08X r11 %u r15 %u r19 %u r18 %08X %08X %08X %08X\n",
            why, cs.cls, cs.r17, cs.r21, cs.r12, cs.r13, cs.r14, cs.r16, cs.r20, cs.r22, cs.r23, cs.r11, cs.r15, cs.r19, cs.r18[0], cs.r18[1], cs.r18[2], cs.r18[3]);
}

static void run_ref(spu_context* c) { exit_hits = 0; exit_which = 0; trace_ctx = c; c->pc = 0; c->steps = 100000; aud_ref_avx2(c); }
static int run_new(spu_context* c)
{
    exit_hits = 0; exit_which = 0; trace_ctx = c; c->pc = 0; c->steps = 100000;
    const int e = aud_try_90c4(c);
    if (e == 1) { gt6_socisynth_04c00_spu_func_0000A058(c); return 1; }
    if (e == 2) { gt6_socisynth_04c00_spu_func_00009180(c); return 2; }
    aud_ref_avx2(c);
    return 0;
}

static void one_call(void)
{
    load_regs();
    g_calls++; g_class_calls[cs.cls]++;
    run_ref(&ctxA); const int hitsA = exit_hits, whichA = exit_which;
    const int nat = run_new(&ctxB); const int hitsB = exit_hits, whichB = exit_which;
    g_native += nat != 0; g_class_native[cs.cls] += nat != 0; g_exit_nat[nat]++;
    if (hitsA != 1 || hitsB != 1 || whichA != whichB) { g_exit_mism++; if (fails_printed++ < 20) { print_case("exit"); fprintf(stderr, "  hits %d %d which %d %d\n", hitsA, hitsB, whichA, whichB); } }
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
    for (int r = 0; r < 128; r++)
        if (memcmp(&ctxA.gpr[r], &ctxB.gpr[r], 16)) {
            g_reg_mism++;
            if (fails_printed++ < 20) { print_case("register"); fprintf(stderr, "  r%d ref %08X %08X %08X %08X native %08X %08X %08X %08X (native=%d)\n", r,
                ctxA.gpr[r]._u32[0], ctxA.gpr[r]._u32[1], ctxA.gpr[r]._u32[2], ctxA.gpr[r]._u32[3], ctxB.gpr[r]._u32[0], ctxB.gpr[r]._u32[1], ctxB.gpr[r]._u32[2], ctxB.gpr[r]._u32[3], nat); }
            break;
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
    enum { RUNS = 4000 };
    static unsigned long long t[RUNS];
    spu_context* c = &ctxA;
    for (int run = 0; run < RUNS + 100; run++) {
        memcpy(c->gpr, savedG, sizeof c->gpr);                       /* the call changes only the output / state words: restore those */
        memcpy(c->ls + OUTB, savedA + OUTB, 0x400); memcpy(c->ls + STATE, savedA + STATE, 64);
        exit_hits = 0; trace_ctx = c; c->pc = 0; c->steps = 100000;
        _mm_lfence(); const unsigned long long a = __rdtsc(); _mm_lfence();
        if (which == 0) aud_ref_avx2(c); else if (which == 1) aud_ref_avx512(c);
        else { const int e = aud_try_90c4(c); if (e == 1) gt6_socisynth_04c00_spu_func_0000A058(c); else if (e == 2) gt6_socisynth_04c00_spu_func_00009180(c); else aud_ref_avx2(c); }
        _mm_lfence(); const unsigned long long b = __rdtsc(); _mm_lfence();
        if (run >= 100) t[run - 100] = b - a;
        if (exit_hits != 1) { printf("bench: exit not reached\n"); return; }
    }
    qsort(t, RUNS, sizeof t[0], cmp_u64);
    printf("%-30s median %8llu ticks = %9.0f ns   (p10 %llu, p90 %llu)\n", name, t[RUNS / 2], (double)t[RUNS / 2] * 1e9 / hz, t[RUNS / 10], t[RUNS * 9 / 10]);
}

static void bench(void)
{
    const double hz = tsc_hz();
    printf("TSC %.0f MHz, AVX-512 clone usable: %d\n", hz / 1e6, g_gt6_audio_avx512);
    for (int tail = 0; tail < 2; tail++) for (int garb = 0; garb < 2; garb++) {
        build_case(5);
        cs.r23 = tail ? 0u : 1u;
        { const int32_t e = (int32_t)(cs.r17 + (cs.r21 << 8)) >> 12; cs.r14 = DAT + ((uint32_t)(-(4 * e)) & 15u); }
        if (garb) {                                                  /* the unused quads around the windows hold extended-range words: no effect on the taps */
            for (uint32_t i = 0; i < 4200u; i += 4) { setw(DAT + 4u * i + 8, 0xFFFFFFFFu); }
            cs.badctrl = 0;
        }
        load_regs();
        memcpy(savedA, ctxA.ls, SPU_LS_SIZE); memcpy(savedG, ctxA.gpr, sizeof savedG);
        memcpy(ctxB.ls, savedA, SPU_LS_SIZE); memcpy(ctxB.gpr, savedG, sizeof savedG);
        run_ref(&ctxA); const int nat = run_new(&ctxB);
        printf("--- exit %s, data %s: native path taken %d, LS equal %d\n", tail ? "9180 (aligned, copy)" : "A058", garb ? "with garbage words in the unused taps" : "clean",
               nat, memcmp(ctxA.ls, ctxB.ls, SPU_LS_SIZE) == 0);
        memcpy(ctxA.ls, savedA, SPU_LS_SIZE);
        for (int pass = 0; pass < 2; pass++) {
            bench_one("lifted AVX2 clone", 0, hz);
            bench_one("lifted AVX-512 clone", 1, hz);
            bench_one("native (+ tail)", 2, hz);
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
    static const int clsw[8] = { 18, 8, 6, 4, 18, 14, 16, 16 };
    for (unsigned long long i = 0; i < n; i++) {
        int k = (int)(rnd() % 100u), cls = 0;
        for (; cls < 7; cls++) { if (k < clsw[cls]) break; k -= clsw[cls]; }
        build_case(cls);
        one_call();
    }
    const unsigned long long rcalls = g_calls, rnat = g_native;
    unsigned long long cc[8], cn[8]; memcpy(cc, g_class_calls, sizeof cc); memcpy(cn, g_class_native, sizeof cn);
    /* edge sweep: every word of the data windows and the table from the edge alphabet (a few hundred distinct words a call), the
     * phase on the edges (f = 0, 1, 1023, k = 0..3), steps that keep f fixed */
    unsigned long long ecalls = 0;
    for (int rep = 0; rep < 30000; rep++) {
        build_case(0);
        static const uint32_t phs[] = { 0, 4, 4092, 4095, 8192, 12288, 1, 3, 4093 };
        cs.r17 = ((rnd() % 40u + 8u) << 12) + phs[rnd() % 9u];
        { const uint32_t k = rnd() % 4u; cs.r21 = k == 0 ? 0u : k == 1 ? 4096u : k == 2 ? 4096u * 2u : 4096u * 4u + 4u * (rnd() % 3u); }
        const int e = (int32_t)(cs.r17 + (cs.r21 << 8)) >> 12; cs.r14 = DAT + ((uint32_t)(-(4 * e)) & 15u) * (uint32_t)(rep & 1);
        cs.r23 = (rep >> 1) & 1 ? 0u : 1u;
        const uint32_t mode2 = rnd() % 4u;
        for (uint32_t i = 0; i < 1100u; i++) for (uint32_t j = 0; j < 4u; j++) setw(TBL + 16u * i + 4u * j, (mode2 == 0 || rnd() % 4u) ? ((mode2 < 2) ? alpha[rnd() % 6u] : fbits(rfrac())) : alpha[rnd() % 16u]);
        for (uint32_t i = 0; i < 4200u; i++) setw(DAT + 4u * i, (mode2 == 0 || rnd() % 4u) ? ((mode2 < 2) ? alpha[rnd() % 6u] : fbits(rfrac())) : alpha[rnd() % 16u]);
        one_call(); ecalls++;
    }
    /* resident code page under the output (the lifted write reports it, the native one must decline) */
    { unsigned long long before = g_native;
      for (int i = 0; i < 2000; i++) {
          build_case(0);
          const uint32_t pg = (rnd() % 2u ? cs.r13 : cs.r13 + 4u * 254u) >> SPU_CODE_PAGE_SHIFT;
          ctxA.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63); ctxB.resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63);
          one_call();
          ctxA.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63)); ctxB.resident_code_pages[pg >> 6] &= ~(UINT64_C(1) << (pg & 63));
      }
      printf("code-page watched calls: 2000, native path taken in %llu of them\n", g_native - before); }
    QueryPerformanceCounter(&t1);
    static const char* cname[8] = { "0 realistic", "1 sparse/dense extended range", "2 extreme plain magnitudes", "3 zero alphabet", "4 structure stress", "5 canonical", "6 mixture tiny/zero/denormal", "7 small set / cancellations" };
    printf("random calls %llu (+ %llu edge-sweep, + 2000 code-page), %.1f s\n", rcalls, ecalls, (double)(t1.QuadPart - t0.QuadPart) / (double)f.QuadPart);
    for (int c = 0; c < 8; c++)
        printf("  class %-30s calls %9llu  native %9llu (%5.1f %%)  fell back %9llu\n", cname[c], cc[c], cn[c], cc[c] ? 100.0 * (double)cn[c] / (double)cc[c] : 0.0, cc[c] - cn[c]);
    printf("random part overall: native %llu of %llu (%.2f %%)\n", rnat, rcalls, 100.0 * (double)rnat / (double)rcalls);
    printf("all calls: native %llu of %llu (exit A058 %llu, exit 9180 %llu)\n", g_native, g_calls, g_exit_nat[1], g_exit_nat[2]);
    printf("fallback reasons: mode/diag %llu, loop constants %llu, r18/control %llu, address range %llu, output meets input %llu, code page %llu, value range %llu\n",
           g_aud90c4_stat[2], g_aud90c4_stat[3], g_aud90c4_stat[4], g_aud90c4_stat[5], g_aud90c4_stat[6], g_aud90c4_stat[7], g_aud90c4_stat[8]);
    printf("mismatches: LS %llu, registers %llu, exit %llu\n", g_ls_mism, g_reg_mism, g_exit_mism);
    if (g_ls_mism || g_reg_mism || g_exit_mism) { printf("FAIL\n"); return 1; }
    printf("PASS\n");
    return 0;
}
