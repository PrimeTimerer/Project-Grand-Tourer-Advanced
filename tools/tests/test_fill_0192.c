/* Reuse the isolated 0190 lifted fixture and its SPU compile flags. */
#define main fill190_main
#include "test_fill_0190.c"
#undef main

static unsigned observed[GT6_FILL_REJECT_COUNT];
static uint32_t reason, words;

static void observe_fill192(int admitted, uint32_t rejected, uint32_t prefix)
{
    CHECK(rejected < GT6_FILL_REJECT_COUNT);
    CHECK(admitted ? rejected == 0u && prefix != 0u : rejected != 0u && prefix == 0u);
    ++observed[rejected];
    reason = rejected;
    words = prefix;
}

static void classify_fill192(uint32_t addr, uint32_t count, int small_mode192, uint32_t expected)
{
    reset_fill190(&a, addr, count, 0xfffffe03u);
    reset_fill190(&b, addr, count, 0xfffffe03u);
    gt6_img249_small_mode = small_mode192;
    gt6_img249_fill_mode = 1;
    const uint32_t prefix = gt6_img249_fill_prefix(&a);
    CHECK(reason == expected && words == prefix);
    if (expected) {
        CHECK(prefix == 0u);
        a.ls = b.ls = NULL;
        CHECK(!memcmp(&a, &b, sizeof a));
    } else {
        CHECK(prefix == count - 1u);
    }
}

static void compare_small_fill192(uint32_t count)
{
    reset_fill190(&a, SPU_LS_SIZE - count * 4u, count, 0xfffffe03u);
    reset_fill190(&b, SPU_LS_SIZE - count * 4u, count, 0xfffffe03u);
    gt6_img249_small_mode = 1;

    /* Trace OFF continues to admit the existing 3/4-word paths. */
    g_gt6_perf190_6688_cb = NULL;
    const unsigned old = observed[0];
    call_fill190(&a, 1);
    CHECK(observed[0] == old);
    void (*const trampoline)(spu_context*) = SPU__TRAMP(&a);

    g_gt6_perf190_6688_cb = observe_fill192;
    call_fill190(&b, 0);
    CHECK(reason == GT6_FILL_DISABLED && words == 0u);
    CHECK(trampoline == SPU__TRAMP(&b));
    a.ls = b.ls = NULL;
    CHECK(!memcmp(&a, &b, sizeof a));
}

int main(void)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    g_gt6_perf190_6688_cb = observe_fill192;

    /* Admission checks use first-failure precedence even if other fields
     * would also cause rejection. LS quadword misalignment by itself is OK. */
    for (uint32_t i = 1; i <= 3u; ++i)
        classify_fill192(SPU_LS_SIZE + i, 2u, 1, GT6_FILL_UNALIGNED);
    classify_fill192(SPU_LS_SIZE, 2u, 1, GT6_FILL_BOUNDS);
    classify_fill192(SPU_LS_SIZE - 4u, 2u, 1, GT6_FILL_BOUNDS);
    classify_fill192(0x1000u, UINT32_MAX, 1, GT6_FILL_BOUNDS);
    classify_fill192(0x1000u, 0u, 1, GT6_FILL_SHORT_COUNT);
    classify_fill192(0x1000u, 1u, 1, GT6_FILL_SHORT_COUNT);
    classify_fill192(0x1000u, 2u, 1, GT6_FILL_SHORT_COUNT);
    classify_fill192(0x1004u, 3u, 0, GT6_FILL_SHORT_COUNT);
    classify_fill192(0x1004u, 4u, 0, GT6_FILL_SHORT_COUNT);
    classify_fill192(0x1004u, 3u, 1, 0u);
    classify_fill192(0x1008u, 4u, 1, 0u);

    compare_small_fill192(3u);
    compare_small_fill192(4u);
    CHECK(observed[0] == 2u && observed[GT6_FILL_DISABLED] == 2u);
    CHECK(observed[GT6_FILL_UNALIGNED] == 3u);
    CHECK(observed[GT6_FILL_BOUNDS] == 3u);
    CHECK(observed[GT6_FILL_SHORT_COUNT] == 5u);
    const unsigned grouped = observed[GT6_FILL_UNALIGNED] +
        observed[GT6_FILL_BOUNDS] + observed[GT6_FILL_SHORT_COUNT];
    CHECK(grouped == 11u);
    g_gt6_perf190_6688_cb = NULL;
    printf("FILL192 unaligned=3 bounds=3 short=5 align_count=%u parity=2\n", grouped);
    return 0;
}
