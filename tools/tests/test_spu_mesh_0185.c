/* Pinned img249 parity and isolated thread-cycle screens. */
#include <windows.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"

SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
int g_spu_ls_watch_n;
spu_context* trace_ctx;
uint64_t trace_hash;
unsigned trace_calls;

void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}
void spu_halt(spu_context* ctx) { ctx->steps = 0; }
void spu_drain_call(spu_context* ctx, uint32_t pc) { ctx->pc = pc; }
void spu_img_restore(spu_context* ctx, int32_t saved_img) { ctx->image_id = saved_img; }
static void stub_call(spu_context* ctx, uint32_t pc)
{
    trace_calls++;
    trace_hash = (trace_hash ^ pc ^ ctx->pc) * UINT64_C(1099511628211);
}

#include "spu_mesh_0185.inc"

typedef void (*Entry)(spu_context*);
static spu_context input, baseline, candidate;
static uint32_t rng = 0x9039B3CCu;
static unsigned vector;
static const unsigned counts[] = {1, 2, 7, 64, 256};
static const uint32_t edges[] = {
    0, 0x80000000u, 1, 0x807FFFFFu, 0x7F7FFFFFu, 0xFF7FFFFFu,
    0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x7FFFFFFFu
};

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL vector=%u line=%d %s\n", vector, __LINE__, #condition); \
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

static void common_seed(unsigned id, int bench)
{
    input.ls = input.ls_store;
    input.steps = 1;
    input.host_depth = id % 5;
    input.image_id = 249;
    input.status = SPU_STATUS_RUNNING;
    input.pc = 0x1234;
    input.dcache_residency = 0;
    input.event_status = input.event_mask = 0;
    input.int_enable = 0;
    for (unsigned r = 0; r < 128; r++) {
        for (unsigned lane = 0; lane < 4; lane++) {
            const uint32_t bits = random_word();
            input.gpr[r]._u32[lane] = bench ? 0x3d800000u + (bits & 0xffffffu) : bits;
        }
    }
    input.gpr[0] = spu_il(0x1230);
    g_spu_ls_watch_n = g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    g_spu_direct = 1;
    g_spu_stack_reset_hint[(0x7AA0u >> 2) & 1023u] = 0;
    trace_ctx = &input;
}

static void mesh_seed(unsigned id, int bench)
{
    common_seed(id, bench);
    const unsigned count = bench ? 64 : counts[(id / 7) % 5];
    if (!bench && id % 4 == 0)
        for (unsigned r = 5; r < 80; r++)
            for (unsigned lane = 0; lane < 4; lane++)
                input.gpr[r]._u32[lane] = edges[(r * 4 + lane + id / 4) % 10];
    input.gpr[2] = spu_il(bench ? 0x20000 : (id & 1 ? 0x3fff0 : 0xfffffff0));
    input.gpr[4] = spu_il(48);
    input.gpr[5]._u32[0] = count;
    input.gpr[6] = spu_il(16);
    input.gpr[39] = spu_il(32);
    input.gpr[60] = spu_il(bench ? 0x10000 : (id & 2 ? 0x3fff0 : 0x40001));
    const unsigned invariant_masks[] = {34, 35, 36, 38, 41, 44, 47, 52, 53, 57, 65, 66};
    if (bench || id % 3 != 0)
        for (unsigned k = 0; k < sizeof invariant_masks / sizeof invariant_masks[0]; k++)
            input.gpr[invariant_masks[k]] = spu_il((k & 1) ? 0x00011011 : 0x04050607);
    if (bench || id % 7 != 0) {
        input.gpr[33] = spu_il(0x00010203);
        input.gpr[43] = spu_il(0x08090A0B);
        input.gpr[46] = spu_il(0x00010809);
        input.gpr[48] = spu_il(0x0C0D0E0F);
    }
}

static void div_seed(unsigned id, int bench)
{
    common_seed(id, 0);
    input.gpr[1] = spu_il(!bench && id % 7 == 0 ? 0x3fff0 : 0x10000);
    input.gpr[88] = spu_il(0x16000);
    input.gpr[89] = spu_il(0x15008);
    uint32_t divisor = input.gpr[85]._u32[0];
    switch (id % 8) {
    case 1: divisor = 1; break;
    case 2: divisor = UINT32_MAX; break;
    case 3: divisor = 1u << (id / 8 % 32); break;
    default: break;
    }
    if (bench)
        divisor = 3;
    else if (id < 8)
        divisor = 0;  /* lifted HEQI halt */
    if (bench || id % 3 == 0)
        input.gpr[85] = spu_il((int32_t)divisor);
    else
        input.gpr[85]._u32[0] = divisor;
    const int uniform = bench || id % 3 == 0;
    const u128 x = uniform ? spu_il(0) : input.gpr[36];
    const u128 numerator = bench ? spu_il(0x1fffffff) :
        uniform ? spu_il((int32_t)input.gpr[80]._u32[0]) : input.gpr[80];
    input.gpr[80] = spu_il(0);
    spu_ls_write128(&input, 0x1502c, x);
    spu_ls_write128(&input, 0x15034, spu_a(x, numerator));
    spu_ls_write128(&input, input.gpr[1]._u32[0] + 0x80, spu_il(0));
    if (!bench && id > 8) {
        if (id % 17 == 0) input.steps = 0;
        if (id % 19 == 0) g_spu_direct = 0;
        if (id % 31 == 0) g_spu_stack_reset_hint[(0x7AA0u >> 2) & 1023u] = 1;
        if (id % 37 == 0) input.int_enable = input.event_status = input.event_mask = 1;
    }
}

static void prepare(spu_context* ctx)
{
    memcpy(ctx, &input, sizeof *ctx);
    ctx->ls = ctx->ls_store;
    trace_ctx = ctx;
    trace_hash = UINT64_C(1469598103934665603);
    trace_calls = 0;
    _mm_setcsr(SPU_MXCSR_RZFZ);
    spu__rz_mark(1);
    g_spu_fix_vec = 1;
    g_spu_trampoline_fn = NULL;
}

static void differential(Entry a, Entry b, int division)
{
    prepare(&baseline);
    a(&baseline);
    const uint64_t hash = trace_hash;
    const unsigned calls = trace_calls;
    const unsigned csr = _mm_getcsr();
    const int deferred = g_spu_trampoline_fn != NULL;
    prepare(&candidate);
    b(&candidate);
    CHECK((g_spu_trampoline_fn != NULL) == deferred);
    if (division && candidate.pc == 0x7AA0 && deferred)
        CHECK(g_spu_trampoline_fn == div_candidate_loop);
    CHECK(trace_hash == hash && trace_calls == calls && _mm_getcsr() == csr);
    CHECK(memcmp(baseline.gpr, candidate.gpr, sizeof baseline.gpr) == 0);
    CHECK(memcmp(baseline.ls_store, candidate.ls_store, SPU_LS_SIZE) == 0);
    baseline.ls = candidate.ls = NULL;
    CHECK(memcmp(&baseline, &candidate, sizeof baseline) == 0);
}

static uint64_t cycles(void)
{
    ULONG64 tick = 0;
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &tick));
    return tick;
}

static unsigned division_bench_iterations(void)
{
    const u128 shift = spu_sf(spu_clz(candidate.gpr[54]), spu_clz(input.gpr[85]));
    const unsigned iterations = 32u - (unsigned)spu_clz32(spu_shl(spu_il(1), shift)._u32[0]);
    CHECK(iterations == 31);
    return iterations;
}

static void benchmark(int division)
{
    static const unsigned order[] = {0, 1, 1, 0};
    const Entry entry[] = {division ? div_original : mesh_v2,
                           division ? div_candidate : mesh_candidate};
    const unsigned repeats = division ? 250000u : 25000u;
    unsigned iterations = 64;
    uint64_t totals[2] = {0};
    if (division) div_seed(0, 1); else mesh_seed(0, 1);
    for (unsigned k = 0; k < 4; k++) {
        const unsigned variant = order[k];
        prepare(&candidate);
        entry[variant](&candidate);
        if (division)
            iterations = division_bench_iterations();
        const uint64_t begin = cycles();
        for (unsigned n = 0; n < repeats; n++) {
            memcpy(candidate.gpr, input.gpr, sizeof input.gpr);
            entry[variant](&candidate);
        }
        const uint64_t elapsed = cycles() - begin;
        totals[variant] += elapsed;
        printf("%s %c CALLS=%u LOOP_ITERS=%" PRIu64 " CYCLES=%" PRIu64 "\n",
               division ? "7A10" : "C8C8", 'A' + (int)variant, repeats,
               (uint64_t)repeats * iterations, elapsed);
    }
    printf("%s ratio B/A=%.6f\n", division ? "7A10" : "C8C8", (double)totals[1] / (double)totals[0]);
}

int main(int argc, char** argv)
{
    trace_ctx = &input;
    input.ls = input.ls_store;
    for (uint32_t addr = 0; addr < SPU_LS_SIZE; addr += 16) {
        u128 v;
        for (unsigned lane = 0; lane < 4; lane++)
            v._u32[lane] = 0x3d800000u + (random_word() & 0xffffffu);
        spu_ls_write128(&input, addr, v);
    }
    if (argc == 3 && !strcmp(argv[1], "--bench")) {
        CHECK(!strcmp(argv[2], "C8C8") || !strcmp(argv[2], "7A10"));
        benchmark(!strcmp(argv[2], "7A10"));
        return 0;
    }
    CHECK(argc == 1);
    for (vector = 0; vector < 100000; vector++) {
        mesh_seed(vector, 0);
        differential(mesh_original, mesh_candidate, 0);
    }
    puts("C8C8 VECTORS=100000 BIT_DIFFS=0");
    for (vector = 0; vector < 100000; vector++) {
        div_seed(vector, 0);
        differential(div_original, div_candidate, 1);
    }
    puts("7A10 VECTORS=100000 BIT_DIFFS=0");
    div_seed(0, 1);
    prepare(&candidate);
    div_candidate(&candidate);
    CHECK(division_bench_iterations() == 31);
    candidate.gpr[16] = spu_il(0x40000000);
    candidate.gpr[14] = spu_il((int32_t)0xc0000000u);
    CHECK(gt6_mesh_7aa0(&candidate));
    return 0;
}
