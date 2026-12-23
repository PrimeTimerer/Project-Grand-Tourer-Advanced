#include <windows.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "spu_context.h"
#include "spu_helpers.h"

#define ENTRY(pc) jobmod_368fe4d00366_e0030_spu_func_0000##pc
#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "vector=%u line=%d: %s\n", sample, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

#if !defined(SPU_CTX_TRAMPOLINE) || !SPU_CTX_TRAMPOLINE
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
int g_spu_ls_watch_n;
static uint64_t trace;
static unsigned sample, exits, watched;

void spu_overlay_note_ls_write(spu_context* ctx, uint32_t address, uint32_t size)
{
    trace = (trace ^ address ^ size) * 31;
    ctx->dcache_residency++;
}

void spu_ls_watch_slow(uint32_t address, int write, const uint8_t* bytes, uint32_t pc, uint32_t lr)
{
    trace = (trace ^ address ^ (unsigned)write ^ pc ^ lr ^ bytes[0]) * 31;
    watched++;
}

static void ENTRY(6FA0)(spu_context* ctx)
{
    trace = (trace ^ ctx->pc) * 31;
    exits++;
}

#include "spu_img240_0184.inc"

static spu_context initial, baseline, candidate;
static uint8_t external_ls[2][SPU_LS_SIZE];
static uint32_t rng = 0x63f84f55;

static uint32_t random_word(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static uint32_t lane_word(void)
{
    static const uint32_t edges[] = {
        0, 0x80000000, 1, 0x007fffff, 0x807fffff, 0x00800000, 0x80800000,
        0x7f7fffff, 0xff7fffff, 0x7f800000, 0xff800000, 0x7fffffff, 0xffffffff,
        0x3f800000, 0xbf800000, 0x01000001, 0x00ffffff
    };
    uint32_t value = random_word();
    return (value & 3u) ? value : edges[(value >> 2) % (sizeof edges / sizeof edges[0])];
}

static void random_quad(uint32_t address)
{
    address &= SPU_LS_MASK & ~15u;
    for (unsigned word = 0; word < 16; word += 4)
        spu_ls_write32(&initial, address + word, lane_word());
}

static unsigned seed(unsigned vector)
{
    unsigned iterations = 1u + (vector % 3u);
    const uint32_t sp = vector % 4 == 0 ? 0x3fe83u : random_word();
    uint32_t input = vector % 4 == 1 ? 0x3ffbdu : random_word() & 0x7fffffffu;
    if (vector % 8 == 3)
        input = sp & SPU_LS_MASK;
    for (unsigned r = 0; r < 128; r++)
        for (unsigned lane = 0; lane < 4; lane++)
            initial.gpr[r]._u32[lane] = lane_word();
    initial.gpr[1]._u32[0] = sp;
    initial.gpr[109]._u32[0] = input;
    initial.steps = 5;
    initial.pc = 0x6564;
    for (unsigned offset = 0; offset < iterations * 144u; offset += 16)
        random_quad(input + offset);
    for (unsigned offset = 0; offset < 0x3a0; offset += 16)
        random_quad(sp + offset);
    random_quad(0x73c0);
    random_quad(0x73d0);
    /* The output can overwrite input or shuffle masks in early iterations.
     * Keep its stores clear of the loop bound, exit flag and output cursor. */
    uint32_t output = (vector % 8 == 2) ? sp + 0x280 : random_word();
    uint32_t relative = (output - sp) & SPU_LS_MASK;
    if (relative < 0x400u || relative > SPU_LS_MASK - 0xc0u)
        output = sp + (vector % 8 == 2 ? 0x280u : 0x800u);
    spu_ls_write32(&initial, (sp + 0x260u) & ~15u, output);
    spu_ls_write32(&initial, (sp + 0x270u) & ~15u, input + 144u * iterations);
    return iterations;
}

static void setup(spu_context* ctx, int ext)
{
    memcpy(ctx, &initial, sizeof *ctx);
    ctx->ls = ctx->ls_store;
    if (ext >= 0) {
        ctx->ls = external_ls[ext];
        memcpy(ctx->ls, initial.ls, SPU_LS_SIZE);
    }
    SPU__TRAMP(ctx) = NULL;
    trace = exits = watched = 0;
}

static void verify(unsigned iterations, int external, int fallback)
{
    setup(&baseline, external ? 0 : -1);
    __atomic_store_n(&gt6_img240_fast, 0, __ATOMIC_RELAXED);
    ENTRY(6564)(&baseline);
    const unsigned ref_watched = watched, ref_exits = exits;
    const uint64_t ref_trace = trace;

    setup(&candidate, external ? 1 : -1);
    __atomic_store_n(&gt6_img240_fast, -1, __ATOMIC_RELAXED);
    ENTRY(6564)(&candidate);
    CHECK(gt6_img240_fast == (fallback ? -1 : 1));
    CHECK(candidate.gpr[109]._u32[0] == initial.gpr[109]._u32[0] + 144u * iterations);
    CHECK(memcmp(baseline.gpr, candidate.gpr, sizeof baseline.gpr) == 0);
    CHECK(memcmp(baseline.ls, candidate.ls, SPU_LS_SIZE) == 0);
    CHECK(candidate.steps == baseline.steps && candidate.pc == baseline.pc);
    CHECK(candidate.dcache_residency == baseline.dcache_residency);
    CHECK(SPU__TRAMP(&candidate) == SPU__TRAMP(&baseline));
    CHECK(exits == ref_exits && trace == ref_trace && watched == ref_watched);
}

static void bench(void)
{
    enum { CALLS = 20000, ITERATIONS = 8 };
    uint64_t cycles[2] = {0, 0};
    seed(0);
    const uint32_t sp = 0x3000, input = 0x12000;
    initial.gpr[1]._u32[0] = sp;
    initial.gpr[109]._u32[0] = input;
    for (unsigned r = 116; r <= 124; r++)
        initial.gpr[r] = spu_il(0x39800000);
    for (unsigned byte = 0; byte < ITERATIONS * 144u; byte += 4)
        spu_ls_write32(&initial, input + byte, random_word() & 0x7fff7fffu);
    for (unsigned byte = 0x280; byte < 0x380; byte += 16) {
        spu_ls_write32(&initial, sp + byte, 0x80800203);
        spu_ls_write32(&initial, sp + byte + 4, 0x80800607);
        spu_ls_write32(&initial, sp + byte + 8, 0x80800a0b);
        spu_ls_write32(&initial, sp + byte + 12, 0x80800e0f);
    }
    spu_ls_write32(&initial, sp + 0x270, input + ITERATIONS * 144u);
    for (unsigned pass = 0; pass < 4; pass++) {
        const int fast = pass == 1 || pass == 2;
        setup(&candidate, -1);
        gt6_img240_fast = fast;
        ULONG64 start, end;
        CHECK(QueryThreadCycleTime(GetCurrentThread(), &start));
        for (unsigned i = 0; i < CALLS; i++) {
            candidate.gpr[109] = initial.gpr[109];
            candidate.steps = initial.steps;
            spu_ls_write32(&candidate, sp + 0x260, 0x19000);
            ENTRY(6564)(&candidate);
        }
        CHECK(QueryThreadCycleTime(GetCurrentThread(), &end));
        CHECK(exits == CALLS && candidate.gpr[109]._u32[0] == input + ITERATIONS * 144u);
        printf("IMG240 pass=%u fast=%d cycles=%llu\n", pass, fast, end - start);
        cycles[fast] += end - start;
    }
    const uint64_t iterations = 2u * CALLS * ITERATIONS;
    printf("IMG240 calls_per_arm=%u iterations_per_arm=%" PRIu64
           " baseline_cycles=%" PRIu64 " fast_cycles=%" PRIu64 " speedup=%.3fx"
           " ls_reads=%" PRIu64 "->%" PRIu64 " ls_stores_per_arm=%" PRIu64 "\n",
           2u * CALLS, iterations, cycles[0], cycles[1], (double)cycles[0] / (double)cycles[1],
           iterations * GT6_IMG240_LS_READS,
           iterations * (GT6_IMG240_LS_READS - GT6_IMG240_LS_READS_SAVED),
           iterations * GT6_IMG240_LS_STORES);
}

int main(int argc, char** argv)
{
    initial.ls = initial.ls_store;
    _MM_SET_ROUNDING_MODE(_MM_ROUND_TOWARD_ZERO);
    if (argc == 2 && strcmp(argv[1], "--bench") == 0) {
        bench();
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--rollback") == 0) {
        seed(0);
        setup(&candidate, -1);
        ENTRY(6564)(&candidate);
        CHECK(gt6_img240_fast == 0 && exits == 1);
        puts("IMG240_ENV_ROLLBACK=PASS");
        return 0;
    }
    CHECK(argc == 1);
    for (unsigned i = 0; i < SPU_LS_SIZE; i++)
        initial.ls_store[i] = (uint8_t)random_word();
    for (sample = 0; sample < 100000; sample++)
        verify(seed(sample), 0, 0);
    for (sample = 0; sample < 32; sample++)
        verify(seed(sample), 1, 1);
    memset(initial.resident_code_pages, 255, sizeof initial.resident_code_pages);
    for (sample = 0; sample < 32; sample++)
        verify(seed(sample), 0, 0);
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    g_spu_ls_watch_n = g_spu_ls_rdiag = g_spu_ls_wdiag = 1;
    for (sample = 0; sample < 32; sample++)
        verify(seed(sample), 0, 1);
    CHECK(watched > 0);
#endif
    puts("IMG240_VECTORS=100000 BIT_DIFFS=0 GPRS=128 LS_BYTES=262144"
         " EXTERNAL_LS=32 WATCHED_CODE=32");
    return 0;
}
