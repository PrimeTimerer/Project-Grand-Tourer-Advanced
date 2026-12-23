/* Use test_job_0189.c's deterministic pool and native compile flags.
 * Run in separate processes with GT6_JOB_PREP_0192=0 and =1. */
#define GT6_TEST_JOB_ENTRY job189_main
#include "test_job_0189.c"
#undef GT6_TEST_JOB_ENTRY

enum {
    READY192, CONTIGUOUS192, ODD_STRIDE192, INPUT192, OUTPUT192, MATRIX192,
    SCALE192, COUNTER192, POINTER192, SHORT192, EXPIRED192, LATE192, NCASES192
};

static void one192(unsigned kind, int prep)
{
    ++cases;
    sm_upper.failures = sm_upper.skip = 0;
    booked189 = bound189 = activated189 = 0;
    posted = collected = retired = finish_status = 0;
    enabled189 = upper_mode = 1;
    decline189 = expired189 = corrupt = w2_on = 0;
    late = kind == LATE192;
    const uint32_t n = kind == SHORT192 ? 64u : 199u;
    upper188_seed(&owner, actual, n);
    uint32_t stack = UPPER188_STACK;
    const uint32_t stride = kind == CONTIGUOUS192 ? 16u :
                            kind == ODD_STRIDE192 ? 17u : UPPER188_STRIDE;
    const uint32_t in = 0x21820u + 2u * stride;
    owner.gpr[92] = spu_pref_u32(stride);
    /* Only +1D0 overlaps. +360 would alias the same input at its start. */
    if (kind == COUNTER192) stack = in + (n - 1u) * stride - 0x1D0u;
    if (kind == POINTER192) stack = UPPER188_OUT - 0x360u;
    if (stack != UPPER188_STACK) {
        const u128 saved_scale = sm_load(actual + UPPER188_STACK + 0x1E0u);
        sm_save(actual + stack + 0x1E0u, saved_scale);
        owner.gpr[1] = spu_pref_u32(stack);
    }
    const int issued = kind != SHORT192 && kind != POINTER192 &&
        !(prep && (kind == COUNTER192 || kind == EXPIRED192));
    const int stale = kind == INPUT192 || kind == OUTPUT192 || kind == MATRIX192 ||
        kind == SCALE192 || kind == COUNTER192;
    owner.pc = 0x4030u;
    gt6_job189_enter(&owner);
    CHECK(booked189 == (unsigned)!prep && !posted);
    owner.pc = 0x99D0u;
    gt6_job189_select(&owner);
    CHECK(bound189 == (unsigned)(prep && kind != SHORT192) && !posted);
    if (kind == EXPIRED192) expired189 = 1;

    owner.pc = 0x9A38u;
    memcpy(expected, actual, sizeof(expected));
    gt6_native_smoothmesh_upper_0188(&owner);
    CHECK(posted == (unsigned)issued && activated189 == (unsigned)issued);
    CHECK(!memcmp(expected, actual, sizeof(actual)));

    actual[stack + 0x1D0u + 2u] ^= 1u;
    actual[stack + 0x360u + 2u] ^= 1u;
    if (kind == INPUT192) actual[in + (n - 1u) * stride + 2u] ^= 1u;
    if (kind == OUTPUT192) actual[UPPER188_OUT + (n - 1u) * 16u + 2u] ^= 1u;
    if (kind == MATRIX192) actual[UPPER188_MAT] ^= 0x80u;
    if (kind == SCALE192) actual[stack + 0x1E0u] ^= 0x80u;

    upper188_enter_leaf(&owner);
    owner.gpr[4]._u32[0] = in;
    owner.gpr[7] = sm_load(actual + stack + 0x1E0u);
    memcpy(expected, actual, sizeof(expected));
    const unsigned before = _mm_getcsr();
    u128 matrix[4];
    CHECK(sm_xform_guard(&owner, owner.gpr, 1, matrix));
    sm_14480_range(expected, expected, expected + 0x16A40u, in, UPPER188_OUT,
        stride, n, matrix[0], matrix[1], matrix[2], matrix[3], owner.gpr[7], 0);
    const unsigned fp = _mm_getcsr();
    _mm_setcsr(before);
    CHECK(gt6_native_smoothmesh_14480(&owner));
    CHECK(!memcmp(expected, actual, sizeof(actual)) && fp == _mm_getcsr());
    gt6_job189_leave(&owner);
    CHECK(!sm_scope191.owner && !sm_book189.id && !sm_upper.id);
    CHECK(retired == (unsigned)(!prep || kind != SHORT192));
    CHECK(collected == (unsigned)(issued && kind != SCALE192));
    CHECK(finish_status == (!issued ? 0u : late ? 3u : stale ? 2u : 1u));
}

int main(void)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 1;
    const int prep = sm_job_prep_0192_on();
    for (unsigned kind = 0; kind < NCASES192; ++kind) one192(kind, prep);
    printf("JOB192 PREP=%d CASES=%u BYTE_DIFFS=0 FP_DIFFS=0 LEAKS=0\n", prep, cases);
    return 0;
}
