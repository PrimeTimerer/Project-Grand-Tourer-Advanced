#include <windows.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"

#define ENTRY(pc) jobmod_11432aeea989_e0030_spu_func_000##pc

#if !defined(SPU_CTX_TRAMPOLINE) || !SPU_CTX_TRAMPOLINE
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
int g_spu_ls_watch_n;
static uint64_t trace;
static unsigned accesses, exits;

void spu_overlay_note_ls_write(spu_context* ctx, uint32_t lsa, uint32_t size)
{
    trace = (trace ^ lsa ^ size) * 31;
    ctx->dcache_residency++;
}

void spu_ls_watch_slow(uint32_t address, int write, const uint8_t* bytes, uint32_t pc, uint32_t lr)
{
    trace = (trace ^ address ^ (unsigned)write ^ pc ^ lr ^ bytes[0]) * 31;
    accesses++;
}

static void ENTRY(13088)(spu_context* ctx)
{
    trace = (trace ^ ctx->pc) * 31;
    exits++;
}

static void ENTRY(1316C)(spu_context* ctx);
static void ENTRY(13180)(spu_context* ctx);
#include "spu_div_0183.inc"

typedef void (*Entry)(spu_context*);
static const Entry entries[] = {ENTRY(1316C), ENTRY(13180)};
static spu_context initial, baseline, candidate;
static uint8_t external_ls[2][SPU_LS_SIZE];
static uint32_t rng = 0xCB06372Fu;
static uint32_t sample;

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAIL vector=%" PRIu32 " line=%d %s\n", sample, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

static uint32_t random_word(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void seed(uint32_t id)
{
    for (unsigned reg = 0; reg < 128; reg++)
        for (unsigned lane = 0; lane < 4; lane++)
            initial.gpr[reg]._u32[lane] = random_word();
    initial.gpr[10]._u32[0] = id % 61u;
    initial.steps = 1u + id % 97u;
    initial.pc = random_word() & SPU_LS_MASK;
    initial.ls = initial.ls_store;
    initial.gpr[1]._u32[0] = (id % 7u == 0) ? 0x13E10u : random_word();
    for (unsigned offset = 0; offset < 32; offset++)
        initial.ls[0x13E80u + offset] = (uint8_t)random_word();
    switch (id % 16u) {
    case 0: initial.gpr[8] = spu_il(0); break;
    case 1: initial.gpr[9] = spu_il(0); break;
    case 2: initial.gpr[8] = spu_il(-1); break;
    case 3: initial.gpr[9] = spu_il(-1); break;
    case 4: initial.gpr[8] = initial.gpr[9]; break;
    default: break;
    }
}

enum Mode {
    DIRECT, NO_STEPS, NO_DIRECT, IRQ_ARMED, IRQ_PENDING, HINT_1316C,
    HINT_13180, WATCH, EXTERNAL_LS, WRAPPED_COUNTER, EXIT_TRAMPOLINE
};

static void setup(spu_context* ctx, enum Mode mode, int external_index)
{
    memcpy(ctx, &initial, sizeof *ctx);
    ctx->ls = ctx->ls_store;
    ctx->int_enable = mode == IRQ_ARMED || mode == IRQ_PENDING;
    ctx->event_status = ctx->event_mask = mode == IRQ_PENDING ? 1 : 0;
    if (mode == EXTERNAL_LS) {
        ctx->ls = external_ls[external_index];
        memcpy(ctx->ls, initial.ls, SPU_LS_SIZE);
    }
    if (mode == NO_STEPS)
        ctx->steps = 0;
    if (mode == WRAPPED_COUNTER)
        ctx->gpr[10]._u32[0] = 61;
    g_spu_direct = mode == NO_DIRECT || mode == WRAPPED_COUNTER ? 0 : 1;
    g_spu_stack_reset_hint[(0x1316Cu >> 2) & 1023u] = mode == HINT_1316C;
    g_spu_stack_reset_hint[(0x13180u >> 2) & 1023u] = mode == HINT_13180;
    g_spu_stack_reset_hint[(0x13088u >> 2) & 1023u] = mode == EXIT_TRAMPOLINE;
    g_spu_ls_watch_n = mode == WATCH;
    g_spu_ls_rdiag = g_spu_ls_wdiag = mode == WATCH;
    SPU__TRAMP(ctx) = NULL;
    trace = accesses = exits = 0;
}

static void verify(Entry entry, enum Mode mode)
{
    setup(&baseline, mode, 0);
    __atomic_store_n(&gt6_spu_div_0183_on, 0, __ATOMIC_RELAXED);
    entry(&baseline);
    const Entry next = SPU__TRAMP(&baseline);
    const uint64_t expected_trace = trace;
    const unsigned expected_accesses = accesses, expected_exits = exits;

    setup(&candidate, mode, 1);
    __atomic_store_n(&gt6_spu_div_0183_on, -1, __ATOMIC_RELAXED);
    entry(&candidate);
    CHECK(next == SPU__TRAMP(&candidate));
    CHECK(trace == expected_trace && accesses == expected_accesses && exits == expected_exits);
    if (mode == WATCH)
        CHECK(accesses != 0);
    CHECK(memcmp(baseline.gpr, candidate.gpr, sizeof baseline.gpr) == 0);
    CHECK(memcmp(baseline.ls, candidate.ls, SPU_LS_SIZE) == 0);
    CHECK(baseline.pc == candidate.pc && baseline.steps == candidate.steps);
    CHECK(baseline.dcache_residency == candidate.dcache_residency);
    CHECK(gt6_spu_div_0183_on == (mode == DIRECT || mode == EXIT_TRAMPOLINE ? 1 : -1));
}

static void bench(void)
{
    uint64_t cycles[2] = {0, 0};
    const uint32_t calls = 100000;
    seed(0);
    initial.gpr[1]._u32[0] = 0x10000;
    for (unsigned pass = 0; pass < 4; pass++) {
        const int fast = pass == 1 || pass == 2;
        setup(&candidate, DIRECT, 0);
        __atomic_store_n(&gt6_spu_div_0183_on, fast, __ATOMIC_RELAXED);
        ULONG64 start, end;
        CHECK(QueryThreadCycleTime(GetCurrentThread(), &start));
        for (unsigned i = 0; i < calls; i++) {
            memcpy(candidate.gpr, initial.gpr, sizeof candidate.gpr);
            entries[i & 1u](&candidate);
        }
        CHECK(QueryThreadCycleTime(GetCurrentThread(), &end));
        CHECK(exits == calls);
        cycles[fast] += end - start;
    }
    printf("S2 calls_per_arm=%" PRIu32 " iterations_per_arm=%" PRIu32
           " baseline_cycles=%" PRIu64 " fused_cycles=%" PRIu64 " speedup=%.3fx\n",
           2u * calls, 2u * calls * 61u, cycles[0], cycles[1], (double)cycles[0] / (double)cycles[1]);
}

int main(int argc, char** argv)
{
    if (argc == 2 && strcmp(argv[1], "--bench") == 0) {
        bench();
        return 0;
    }
    if (argc == 2 && strcmp(argv[1], "--rollback") == 0) {
        seed(0);
        setup(&candidate, DIRECT, 0);
        ENTRY(13180)(&candidate);
        CHECK(gt6_spu_div_0183_on == 0 && exits == 1);
        puts("S2 environment rollback PASS");
        return 0;
    }
    CHECK(argc == 1);
    for (unsigned i = 0; i < SPU_LS_SIZE; i++)
        initial.ls_store[i] = (uint8_t)random_word();
    for (sample = 0; sample < 100000; sample++) {
        seed(sample);
        verify(entries[sample & 1u], DIRECT);
    }
    unsigned guard_cases = 0;
    for (sample = 0; sample < 61; sample++) {
        seed(sample);
        for (unsigned i = 0; i < sizeof entries / sizeof entries[0]; i++)
            for (enum Mode mode = NO_STEPS; mode <= EXIT_TRAMPOLINE; mode++) {
#if defined(SPU_NO_LS_DIAG) && SPU_NO_LS_DIAG
                if (mode == WATCH)
                    continue;
#endif
                verify(entries[i], mode);
                guard_cases++;
            }
    }
    printf("S2 100000 vectors + %u guard/exit cases, 0 GPR/LS/steps/PC/transfer/trace diffs\n", guard_cases);
    return 0;
}
