/* Deterministic prefix ownership checks with the production SmoothMesh
 * owner code and the existing 0189 fake pool. */
#define GT6_TEST_JOB_ENTRY job189_before_prefix0200
#include "test_job_0189.c"
#undef GT6_TEST_JOB_ENTRY

enum {
    CLEAN0200, STALE_INPUT0200, STALE_MATRIX0200, STALE_OUTPUT0200,
    IRQ0200, DEPTH0200, INVALID0200, REJECT0200, LATE0200, SHADOW0200,
    END0200
};

static void setup0200(uint32_t n, uint32_t loop, unsigned mode, unsigned kind)
{
    ++cases;
    sm_upper.skip = sm_upper.failures = 0;
    booked189 = bound189 = activated189 = posted = collected = retired = finish_status = 0;
    saved_tiles = 0;
    enabled189 = upper_mode = (int)mode;
    late = kind == LATE0200;
    corrupt = kind == SHADOW0200;
    w2_on = expired189 = 0;
    decline189 = kind == REJECT0200 ? 2 : 0;
    upper188_seed(&owner, actual, n);
    owner.pc = 0x4030u;
    owner.gpr[16] = spu_pref_u32(1u);
    gt6_job189_enter(&owner);
    owner.pc = 0x99D0u;
    gt6_job189_select(&owner);
    CHECK(!posted && !activated189);

    const unsigned pair = loop == 0x13790u;
    owner.pc = loop;
    ++owner.host_depth;
    owner.gpr[0] = spu_link(0x9A38u);
    owner.gpr[4] = spu_pref_u32(UPPER188_STRIDE);
    owner.gpr[pair ? 38 : 55] = spu_pref_u32((n >> 2) - 32u);
    owner.gpr[pair ? 32 : 50] = spu_pref_u32(0);
    owner.gpr[pair ? 2 : 6] = spu_pref_u32(UPPER188_IN + 128u * UPPER188_STRIDE);
    owner.gpr[pair ? 56 : 66] = spu_pref_u32(4u * UPPER188_STRIDE);
    owner.gpr[pair ? 54 : 65] = spu_pref_u32(2u * UPPER188_STRIDE);
    owner.gpr[pair ? 51 : 64] = spu_pref_u32(3u * UPPER188_STRIDE);
    if (pair) {
        owner.gpr[53] = spu_pref_u32(UPPER188_STRIDE + 16u);
        owner.gpr[52] = spu_pref_u32(2u * UPPER188_STRIDE + 16u);
        owner.gpr[47] = spu_pref_u32(3u * UPPER188_STRIDE + 16u);
    }
}

static void prefix_case0200(uint32_t n, uint32_t loop, unsigned mode, unsigned kind)
{
    setup0200(n, loop, mode, kind);
    CHECK(sm_book189.id && !booked189 && bound189 == 1u);
    memcpy(expected, actual, sizeof(expected));
    if (kind == IRQ0200) {
        owner.irq_frame = &owner;
        gt6_job200_ready(&owner, loop);
        owner.irq_frame = NULL;
        CHECK(sm_book189.id && !posted && !activated189 && !retired);
    }
    if (kind == DEPTH0200) {
        ++owner.host_depth;
        gt6_job200_ready(&owner, loop);
        --owner.host_depth;
        CHECK(sm_book189.id && !posted && !activated189 && !retired);
    }
    if (kind == INVALID0200)
        owner.gpr[loop == 0x13790u ? 2 : 6]._u32[0] -= UPPER188_STRIDE;
    gt6_job200_ready(&owner, loop);
    gt6_job200_ready(&owner, loop);
    const unsigned activated = kind != INVALID0200;
    const unsigned issued = activated && kind != REJECT0200;
    CHECK(activated189 == activated && posted == issued);
    CHECK(!sm_book189.id && (!issued || (saved_tiles == 2u && sm_upper.id)));
    CHECK(!memcmp(expected, actual, sizeof(expected)));

    /* Model the independent tail of either 61D8 loop. A changed tail must
     * be produced from the final owner data without rejecting its prefix. */
    for (uint32_t vertex = 128; vertex < n; ++vertex)
        actual[UPPER188_IN + vertex * UPPER188_STRIDE + 3u] ^= 0x41u;
    if (kind == STALE_INPUT0200) actual[UPPER188_IN + 3u] ^= 1u;
    if (kind == STALE_MATRIX0200) actual[UPPER188_MAT + 3u] ^= 1u;
    if (kind == STALE_OUTPUT0200) actual[UPPER188_OUT + 3u] ^= 1u;

    --owner.host_depth;
    owner.pc = 0x9A38u;
    gt6_native_smoothmesh_upper_0188(&owner);
    CHECK(posted == issued && activated189 == activated);
    upper188_enter_leaf(&owner);
    memcpy(expected, actual, sizeof(expected));
    u128 matrix[4];
    CHECK(sm_xform_guard(&owner, owner.gpr, 1, matrix));
    const unsigned before = _mm_getcsr();
    sm_pairs197_mode = 0;
    sm_14480_range(expected, expected, expected + 0x16A40u, UPPER188_IN,
                   UPPER188_OUT, UPPER188_STRIDE, n, matrix[0], matrix[1],
                   matrix[2], matrix[3], owner.gpr[7], 0);
    const unsigned flags = _mm_getcsr();
    _mm_setcsr(before);
    sm_pairs197_mode = 1;
    CHECK(gt6_native_smoothmesh_14480(&owner));
    gt6_job189_leave(&owner);
    CHECK(!memcmp(expected, actual, sizeof(expected)) && flags == _mm_getcsr());
    CHECK(!sm_upper.id && !sm_book189.id && !sm_scope191.owner && retired == 1u);
    const int stale = kind == STALE_INPUT0200 || kind == STALE_MATRIX0200 ||
                      kind == STALE_OUTPUT0200;
    CHECK(finish_status == (!issued ? 0u : stale ? 2u : late ? 3u : corrupt ? 4u : 1u));
}

int main(void)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 3;
    CHECK(_putenv_s("GT6_JOB_LEAD_0197", "0") == 0);
    CHECK(_putenv_s("GT6_JOB_PREP_0192", "0") == 0);
    (void)sm_lead197_on();
    if (!sm_prefix200) {
        setup0200(192u, 0x13220u, 1u, CLEAN0200);
        gt6_job200_ready(&owner, 0x13220u);
        CHECK(!posted && !activated189);
        --owner.host_depth;
        gt6_job189_leave(&owner);
        puts("PREFIX_JOB_0200 ROLLBACK_EARLY=0");
        return 3;
    }
    const uint32_t counts[] = {192u, 196u, 256u};
    const uint32_t loops[] = {0x13220u, 0x13790u};
    for (unsigned mode = 1u; mode <= 2u; ++mode)
        for (unsigned n = 0; n < sizeof(counts) / sizeof(counts[0]); ++n)
            for (unsigned loop = 0; loop < sizeof(loops) / sizeof(loops[0]); ++loop)
                for (unsigned kind = 0; kind < END0200; ++kind)
                    if (kind != SHADOW0200 || mode == 2u)
                        prefix_case0200(counts[n], loops[loop], mode, kind);
    printf("PREFIX_JOB_0200 CASES=%u PREFIX_TILES=2 STALE_ACCEPTED=0 DUP=0 LS=0 FP=0\n", cases);
    return 0;
}
