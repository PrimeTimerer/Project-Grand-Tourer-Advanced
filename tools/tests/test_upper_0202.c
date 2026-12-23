/* Deterministic owner-path test with the 0189 fake pool. The real executor
 * is exercised separately with the same staged 0201 lift. */
#define GT6_TEST_JOB_ENTRY upper202_previous_fixture
#include "test_job_0189.c"
#undef GT6_TEST_JOB_ENTRY

static unsigned fused202_issued, fused202_computed;

#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED)
static w2_compute op202;
static uint32_t run202(const void* in, uint32_t bytes, void* out, uint32_t capacity)
{
    ++fused202_computed;
    return op202(in, bytes, out, capacity);
}

int gt6_job202_activate(uint64_t id, w2_compute fn, const void* in, uint32_t bytes, uint32_t cost)
{
    CHECK(id == 1u && !posted && fn && cost && bytes == SM_XFORM_HDR + 64u * 32u);
    CHECK(sm_read_le32((const uint8_t*)in) == 64u);
    ++fused202_issued;
    if (decline189 == 2) return 0;
    ++posted;
    op202 = fn;
    saved_tiles = 1u;
    saved_compute = run202;
    saved_sizes[0] = bytes;
    memcpy(saved_inputs[0], in, bytes);
    return 1;
}
#endif

enum {
    NORMAL202, LATE202, STALE_INPUT202, STALE_OUTPUT202, STALE_MAT202,
    WRONG_DEPTH202, WRONG_CURSOR202, FOREIGN202, IRQ202, REFUSED202,
    SHADOW_BAD202, FP_EDGE202, NO_ENTRY202, CASES202
};

static void populate202(uint32_t count, uint32_t stride, int style)
{
    upper188_seed(&owner, actual, count);
    owner.resident_ovl = 55;
    owner.gpr[80] = spu_pref_u32(64u / stride);
    owner.gpr[92] = spu_pref_u32(stride);
    owner.gpr[93] = spu_pref_u32(UPPER188_OUT - 16u * (64u / stride));
    owner.gpr[16] = spu_pref_u32(1u);
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t* const v = actual + UPPER188_IN + i * stride;
        sm_write_be32(v, ((i & 1u) << 31) | (0x3e800001u + 271u * i));
        sm_write_be32(v + 4u, 0xbf300001u + 23u * i);
        sm_write_be32(v + 8u, style == FP_EDGE202 && i == 37u ? 0xff800001u : 0x3f000001u);
        sm_write_be32(v + 12u, 0x7f800001u);
    }
}

static void back_edge202(uint32_t loop, uint32_t count, uint32_t stride)
{
    const unsigned pair = loop == 0x13790u;
    owner.pc = loop;
    ++owner.host_depth;
    owner.gpr[0] = spu_link(0x9A38u);
    owner.gpr[4] = spu_pref_u32(stride);
    owner.gpr[pair ? 38 : 55] = spu_pref_u32((count >> 2) - 16u);
    owner.gpr[pair ? 32 : 50] = spu_pref_u32(0);
    owner.gpr[pair ? 2 : 6] = spu_pref_u32(UPPER188_IN + 64u * stride);
    owner.gpr[pair ? 56 : 66] = spu_pref_u32(4u * stride);
    owner.gpr[pair ? 54 : 65] = spu_pref_u32(2u * stride);
    owner.gpr[pair ? 51 : 64] = spu_pref_u32(3u * stride);
    if (pair) {
        owner.gpr[53] = spu_pref_u32(stride + 16u);
        owner.gpr[52] = spu_pref_u32(2u * stride + 16u);
        owner.gpr[47] = spu_pref_u32(3u * stride + 16u);
    }
}

static void case202(uint32_t count, uint32_t loop, int mode, int fused, int style)
{
    ++cases;
    const uint32_t stride = loop == 0x13790u ? 32u : 16u;
    const unsigned selected = style != WRONG_CURSOR202;
    const unsigned posted_expected = selected && style != REFUSED202;
    const unsigned stale = style == STALE_INPUT202 || style == STALE_OUTPUT202 || style == STALE_MAT202;
    sm_upper.failures = sm_upper.skip = 0;
    booked189 = bound189 = activated189 = posted = collected = retired = finish_status = 0;
    saved_tiles = fused202_issued = fused202_computed = 0;
    enabled189 = upper_mode = mode;
    expired189 = w2_on = 0;
    decline189 = style == REFUSED202 ? 2 : 0;
    late = style == LATE202;
    corrupt = style == SHADOW_BAD202;
    populate202(count, stride, style);
    owner.pc = 0x4030u;
    if (style != NO_ENTRY202) gt6_job189_enter(&owner);
    owner.pc = 0x99D0u;
    gt6_job189_select(&owner);
    CHECK(!posted && !activated189 && !fused202_issued);
    if (style == NO_ENTRY202) {
        CHECK(!booked189 && !bound189 && !sm_book189.id && !gt6_job200_split);
        return;
    }
    CHECK(booked189 == 1u && !bound189 && sm_book189.id);
    CHECK(gt6_job_split_at(count >> 2) == (count >> 2) - 16u);
    back_edge202(loop, count, stride);
    if (style == IRQ202) {
        owner.irq_frame = &owner;
        gt6_job200_ready(&owner, loop);
        owner.irq_frame = NULL;
        CHECK(sm_book189.id && !posted && !retired);
    }
    if (style == WRONG_DEPTH202) {
        ++owner.host_depth;
        gt6_job200_ready(&owner, loop);
        --owner.host_depth;
        CHECK(sm_book189.id && !posted && !retired);
    }
    if (style == WRONG_CURSOR202) owner.gpr[loop == 0x13790u ? 2 : 6]._u32[0] -= stride;
    memcpy(expected, actual, sizeof(expected));
    gt6_job200_ready(&owner, loop);
    gt6_job200_ready(&owner, loop);
    CHECK(!memcmp(expected, actual, sizeof(expected)) && !sm_book189.id && !gt6_job200_split);
    CHECK(posted == posted_expected && !fused202_computed);
    CHECK(fused202_issued == (fused ? selected : 0u) && activated189 == (fused ? 0u : selected));
    if (posted) {
        CHECK(saved_tiles == (fused ? 1u : 2u));
        CHECK(sm_read_le32(saved_inputs[0]) == (fused ? 64u : 32u));
        CHECK(saved_sizes[0] == SM_XFORM_HDR + (fused ? 64u : 32u) * 32u);
        if (!fused) CHECK(sm_read_le32(saved_inputs[1]) == 32u && saved_sizes[1] == saved_sizes[0]);
    }

    for (uint32_t i = 64u; i < count; ++i) actual[UPPER188_IN + i * stride + 3u] ^= 0x41u;
    if (style == STALE_INPUT202) actual[UPPER188_IN + 63u * stride + 3u] ^= 1u;
    if (style == STALE_OUTPUT202) actual[UPPER188_OUT + 17u * 16u + 2u] ^= 1u;
    if (style == STALE_MAT202) actual[UPPER188_MAT + 3u] ^= 1u;
    if (style == FOREIGN202) ++owner.resident_ovl;
    --owner.host_depth;
    owner.pc = 0x9A38u;
    gt6_native_smoothmesh_upper_0188(&owner);
    CHECK(posted == posted_expected);
    upper188_enter_leaf(&owner);

    memcpy(expected, actual, sizeof(expected));
    u128 matrix[4];
    CHECK(sm_xform_guard(&owner, owner.gpr, 1, matrix));
    const unsigned before = _mm_getcsr();
    sm_pairs197_mode = 0;
    sm_14480_range(expected, expected, expected + 0x16A40u, UPPER188_IN,
        UPPER188_OUT, stride, count, matrix[0], matrix[1], matrix[2], matrix[3], owner.gpr[7], 0);
    const unsigned flags = _mm_getcsr();
    _mm_setcsr(before);
    sm_pairs197_mode = 1;
    CHECK(gt6_native_smoothmesh_14480(&owner));
    gt6_job189_leave(&owner);

    CHECK(!memcmp(actual, expected, sizeof(expected)) && flags == _mm_getcsr());
    CHECK(!sm_book189.id && !sm_upper.id && !sm_scope191.owner && retired == 1u);
    CHECK(collected == (posted_expected && style != FOREIGN202));
    CHECK(fused202_computed == (fused && collected && !late));
    CHECK(finish_status == (!posted_expected || style == FOREIGN202 ? 0u : stale ? 2u :
        late ? 3u : corrupt ? 4u : 1u));
}

int main(void)
{
    const char* setting = getenv("GT6_JOB_FUSE_0202");
    const int requested = setting && (!strcmp(setting, "1") || !strcmp(setting, "2")) ? setting[0] - '0' : 0;
    int fused = 0;
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 3;
    CHECK(!_putenv_s("GT6_JOB_LEAD_0197", "0"));
    CHECK(!_putenv_s("GT6_JOB_PREP_0192", "0"));
    CHECK(!_putenv_s("GT6_JOB_PREFIX_0200", "0"));
    CHECK(!_putenv_s("GT6_JOB_BOOK_0201", "1"));
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED)
    fused = requested != 0;
#endif
    CHECK(!_putenv_s("GT6_JOB_LEAD_0201", fused ? "0" : "1"));
    for (int tail_first = 0; tail_first <= 1; ++tail_first) {
        CHECK(!_putenv_s("GT6_JOB_TAIL_0201", tail_first ? "1" : "0"));
        sm_lead197_mode = -1;
        CHECK(sm_lead197_on() && sm_lead201);
        const int mode = fused ? requested : 1;
        for (int style = 0; style < CASES202; ++style) {
            if (style == SHADOW_BAD202 && mode != 2) continue;
            case202(192u, 0x13220u, mode, fused, style);
            case202(256u, 0x13790u, mode, fused, style);
        }
    }
    printf("UPPER_0202 CASES=%u MODE=%d TILES=%u LS_DIFF=0 FP_DIFF=0\n", cases, requested, fused ? 1u : 2u);
    return fused ? 0 : 3;
}
