/* Use the same isolated lifted body and build flags as test_fill_0190.c. */
#define main fill190_main
#include "test_fill_0190.c"
#undef main

static uint32_t observed_reason;
static uint32_t observed_prefix;
static unsigned observations;

static void observe_fill191(int admitted, uint32_t reason, uint32_t prefix)
{
    CHECK(admitted == (prefix != 0u));
    observed_reason = reason;
    observed_prefix = prefix;
    ++observations;
}

static void expect_fill191(uint32_t reason, uint32_t prefix)
{
    CHECK(observations == 1u && observed_reason == reason && observed_prefix == prefix);
    observations = 0;
}

static void compare_fill191(uint32_t address, uint32_t count, uint32_t value, int use_small,
                            uint32_t reason, uint32_t prefix)
{
    reset_fill190(&a, address, count, value);
    reset_fill190(&b, address, count, value);
    gt6_img249_small_mode = use_small;
    call_fill190(&a, 0);
    void (*const baseline_tramp)(spu_context*) = SPU__TRAMP(&a);
    expect_fill191(GT6_FILL_DISABLED, 0u);
    SPU__TRAMP(&b) = NULL;
    call_fill190(&b, 1);
    expect_fill191(reason, prefix);
    CHECK(memcmp(a.ls, b.ls, SPU_LS_SIZE) == 0);
    CHECK(memcmp(a.gpr, b.gpr, sizeof(a.gpr)) == 0);
    CHECK(a.pc == b.pc && baseline_tramp == SPU__TRAMP(&b));
    CHECK(a.dcache_residency == b.dcache_residency);
}

static void bench_fill191(uint32_t count, int use_small)
{
    enum { RUNS = 65536 };
    ULONG64 start, end;
    reset_fill190(&a, 0x1000u, count, 0xfffffe03u);
    const u128 g4 = a.gpr[4], g5 = a.gpr[5], g6 = a.gpr[6];
    gt6_img249_fill_mode = 1;
    gt6_img249_small_mode = use_small;
    finishes = 0;
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &start));
    for (unsigned i = 0; i < RUNS; ++i) {
        a.gpr[4] = g4;
        a.gpr[5] = g5;
        a.gpr[6] = g6;
        run_fill190(&a);
        if (SPU__TRAMP(&a)) SPU__TRAMP(&a)(&a);
    }
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &end));
    CHECK(finishes == RUNS);
    printf("fill191 small=%d count=%u calls=%u lifted_iters=%u prefix_words=%u cycles=%llu\n",
           use_small, count, (unsigned)RUNS, use_small ? (unsigned)RUNS : count * RUNS,
           use_small ? (count - 1u) * RUNS : 0u, (unsigned long long)(end - start));
}

int main(int argc, char** argv)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    if (argc == 2 && strcmp(argv[1], "bench") == 0) {
        for (uint32_t count = 3u; count <= 4u; ++count) {
            bench_fill191(count, 0);
            bench_fill191(count, 1);
            bench_fill191(count, 1);
            bench_fill191(count, 0);
        }
        return 0;
    }

    g_gt6_perf190_6688_cb = observe_fill191;
    unsigned cases = 0;
    for (uint32_t count = 1u; count <= 5u; ++count) {
        for (unsigned variant = 0; variant < 8u; ++variant) {
            const uint32_t address = variant < 4u ? 0x1000u - (variant + 1u) * 4u :
                SPU_LS_SIZE - count * 4u - (variant - 4u) * 4u;
            for (int use_small = 0; use_small <= 1; ++use_small) {
                const int admitted = count == 5u || (count >= 3u && use_small);
                compare_fill191(address, count, 0xfffffe03u + variant * 0x23u, use_small,
                                admitted ? 0u : GT6_FILL_SHORT_COUNT, admitted ? count - 1u : 0u);
                ++cases;
            }
        }
    }
    compare_fill191(0x1001u, 3u, 1u, 1, GT6_FILL_UNALIGNED, 0u);
    compare_fill191(SPU_LS_SIZE - 4u, 3u, 1u, 1, GT6_FILL_BOUNDS, 0u);
    compare_fill191(SPU_LS_SIZE, 3u, 1u, 1, GT6_FILL_BOUNDS, 0u);
    reset_fill190(&b, 0x0ffcu, 3u, 0u);
    g_spu_ls_watch_n = 1;
    CHECK(gt6_img249_fill_prefix(&b) == 0u);
    expect_fill191(GT6_FILL_GUARD, 0u);
    g_spu_ls_watch_n = 0;
    b.resident_code_pages[0] = UINT64_C(1) << (0x1000u >> SPU_CODE_PAGE_SHIFT);
    CHECK(gt6_img249_fill_prefix(&b) == 0u);
    expect_fill191(GT6_FILL_CODE_PAGE, 0u);
    reset_fill190(&b, 0x1000u, 0u, 0u);
    CHECK(gt6_img249_fill_prefix(&b) == 0u);
    expect_fill191(GT6_FILL_SHORT_COUNT, 0u);
    printf("fill191 cases=%u ls_diff=0 gpr_diff=0 additional_reject_checks=6\n", cases);
    return 0;
}
