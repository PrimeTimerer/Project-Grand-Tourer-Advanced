/* Reuse the deterministic 0189 pool and run the real SmoothMesh owner paths.
 * The fixture supplies LS after the verified lifted back edge, and never waits. */
#define GT6_TEST_JOB_ENTRY lead201_previous_fixture
#include "test_job_0189.c"
#undef GT6_TEST_JOB_ENTRY

enum {
    LEAD_CLEAN, LEAD_IRQ, LEAD_CURSOR, LEAD_STALE, LEAD_LATE,
    LEAD_OVERLAY, LEAD_REFUSED, LEAD_SHADOW_BAD, LEAD_NO_ENTRY, LEAD_EXPIRED, LEAD_END
};

static void lead_modes(const char* lead, const char* prefix)
{
    CHECK(_putenv_s("GT6_JOB_LEAD_0201", lead) == 0);
    CHECK(_putenv_s("GT6_JOB_PREFIX_0200", prefix) == 0);
    sm_lead197_mode = -1;
}

static void lead_case(uint32_t n, uint32_t loop, int mode, unsigned kind, uint32_t groups)
{
    ++cases;
    const unsigned early = groups == GT6_JOB201_GROUPS;
    const unsigned skip_entry = kind == LEAD_NO_ENTRY;
    const unsigned entry = early && sm_book_entry201 && !skip_entry;
    const unsigned renew = kind == LEAD_EXPIRED && entry;
    const unsigned pair = loop == 0x13790u;
    const uint32_t vertices = groups * 4u;
    const uint32_t stop = (n >> 2) - groups;
    sm_upper.skip = sm_upper.failures = 0;
    booked189 = bound189 = activated189 = posted = collected = retired = finish_status = 0;
    saved_tiles = 0;
    enabled189 = upper_mode = mode;
    expired189 = w2_on = 0;
    decline189 = kind == LEAD_REFUSED ? 2 : 0;
    late = kind == LEAD_LATE;
    corrupt = kind == LEAD_SHADOW_BAD;

    upper188_seed(&owner, actual, n);
    owner.pc = 0x4030u;
    owner.resident_ovl = 55;
    owner.gpr[16] = spu_pref_u32(1u);
    if (!skip_entry) gt6_job189_enter(&owner);
    CHECK(booked189 == entry && !activated189 && !posted);
    owner.pc = 0x99D0u;
    expired189 = (int)renew;
    gt6_job189_select(&owner);
    if (skip_entry) {
        CHECK(!booked189 && !bound189 && !sm_book189.id && !gt6_job200_split);
        return;
    }
    CHECK(bound189 == 1u - entry + renew && sm_book189.id && !posted);
    CHECK(retired == renew);
    expired189 = 0;
    retired = 0;
    CHECK(gt6_job_split_at(n >> 2) == stop);
    CHECK(!gt6_job_split_at((n >> 2) - 1u));

    owner.pc = loop;
    ++owner.host_depth;
    owner.gpr[0] = spu_link(0x9A38u);
    owner.gpr[4] = spu_pref_u32(UPPER188_STRIDE);
    owner.gpr[pair ? 38 : 55] = spu_pref_u32(stop);
    owner.gpr[pair ? 32 : 50] = spu_pref_u32(0);
    owner.gpr[pair ? 2 : 6] = spu_pref_u32(UPPER188_IN + vertices * UPPER188_STRIDE);
    owner.gpr[pair ? 56 : 66] = spu_pref_u32(4u * UPPER188_STRIDE);
    owner.gpr[pair ? 54 : 65] = spu_pref_u32(2u * UPPER188_STRIDE);
    owner.gpr[pair ? 51 : 64] = spu_pref_u32(3u * UPPER188_STRIDE);
    if (pair) {
        owner.gpr[53] = spu_pref_u32(UPPER188_STRIDE + 16u);
        owner.gpr[52] = spu_pref_u32(2u * UPPER188_STRIDE + 16u);
        owner.gpr[47] = spu_pref_u32(3u * UPPER188_STRIDE + 16u);
    }

    if (kind == LEAD_IRQ) {
        owner.irq_frame = &owner;
        gt6_job200_ready(&owner, loop);
        owner.irq_frame = NULL;
        CHECK(!posted && !retired && sm_book189.id);
    }
    if (kind == LEAD_CURSOR) owner.gpr[pair ? 2 : 6]._u32[0] -= UPPER188_STRIDE;
    memcpy(expected, actual, sizeof(expected));
    gt6_job200_ready(&owner, loop);
    gt6_job200_ready(&owner, loop);
    const unsigned armed = kind != LEAD_CURSOR;
    const unsigned issued = armed && kind != LEAD_REFUSED;
    CHECK(activated189 == armed && posted == issued && !sm_book189.id);
    CHECK(!memcmp(expected, actual, sizeof(expected)));
    if (issued) {
        CHECK(saved_tiles == 2u && sm_upper.prefix_vertices == vertices);
        for (unsigned tile = 0; tile < saved_tiles; ++tile) {
            CHECK(sm_read_le32(saved_inputs[tile]) == vertices / 2u);
            CHECK(saved_sizes[tile] == SM_XFORM_HDR + (vertices / 2u) * 32u);
        }
    }

    /* Emulate the remaining writes. A change exactly at the next cursor
     * belongs to the owner tail. The previous vertex must invalidate. */
    for (uint32_t i = vertices; i < n; ++i)
        actual[UPPER188_IN + i * UPPER188_STRIDE + 3u] ^= 0x41u;
    if (kind == LEAD_STALE)
        actual[UPPER188_IN + (vertices - 1u) * UPPER188_STRIDE + 3u] ^= 1u;
    if (kind == LEAD_OVERLAY) ++owner.resident_ovl;
    --owner.host_depth;
    owner.pc = 0x9A38u;
    gt6_native_smoothmesh_upper_0188(&owner);
    CHECK(posted == issued && activated189 == armed);

    upper188_enter_leaf(&owner);
    memcpy(expected, actual, sizeof(expected));
    u128 matrix[4];
    CHECK(sm_xform_guard(&owner, owner.gpr, 1, matrix));
    const unsigned before = _mm_getcsr();
    sm_pairs197_mode = 0;
    sm_14480_range(expected, expected, expected + 0x16A40u, UPPER188_IN,
        UPPER188_OUT, UPPER188_STRIDE, n, matrix[0], matrix[1], matrix[2],
        matrix[3], owner.gpr[7], 0);
    const unsigned flags = _mm_getcsr();
    _mm_setcsr(before);
    sm_pairs197_mode = 1;
    CHECK(gt6_native_smoothmesh_14480(&owner));
    gt6_job189_leave(&owner);
    CHECK(!memcmp(actual, expected, sizeof(expected)) && flags == _mm_getcsr());
    CHECK(!sm_book189.id && !sm_upper.id && !sm_scope191.owner && retired == 1u);
    CHECK(collected == (issued && kind != LEAD_OVERLAY));
    CHECK(finish_status == (!issued || kind == LEAD_OVERLAY ? 0u : kind == LEAD_STALE ? 2u :
        kind == LEAD_LATE ? 3u : kind == LEAD_SHADOW_BAD ? 4u : 1u));
}

int main(void)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 3;
    CHECK(_putenv_s("GT6_JOB_LEAD_0197", "0") == 0);
    CHECK(_putenv_s("GT6_JOB_PREP_0192", "0") == 0);
    lead_modes("0", "1");
    lead_case(192u, 0x13220u, 1, LEAD_CLEAN, GT6_JOB200_GROUPS);
    lead_modes("1", "0");
    if (!sm_lead197_on() || !sm_lead201) return 3;
    const uint32_t counts[] = {192u, 196u, 256u};
    const uint32_t loops[] = {0x13220u, 0x13790u};
    for (unsigned variant = 0; variant < 4; ++variant) {
      CHECK(!_putenv_s("GT6_JOB_BOOK_0201", (variant & 1) ? "1" : "0"));
      CHECK(!_putenv_s("GT6_JOB_TAIL_0201", (variant & 2) ? "1" : "0"));
      lead_modes("1", "0");
      CHECK(sm_lead197_on());
      for (int mode = 1; mode <= 2; ++mode)
        for (unsigned i = 0; i < sizeof(counts) / sizeof(counts[0]); ++i)
            for (unsigned j = 0; j < sizeof(loops) / sizeof(loops[0]); ++j)
                for (unsigned kind = 0; kind < LEAD_END; ++kind)
                    if (kind != LEAD_SHADOW_BAD || mode == 2)
                        lead_case(counts[i], loops[j], mode, kind, GT6_JOB201_GROUPS);
    }
    printf("LEAD_0201 CASES=%u GROUPS=16 TILES=2 VERTICES=64 LS_DIFF=0 FP_DIFF=0\n", cases);
    return 0;
}
