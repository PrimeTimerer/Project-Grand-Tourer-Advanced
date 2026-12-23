/* Run the immutable 0188 owner fixture, then add the actual 0189 admission
 * points. The fake pool makes every result and refusal deterministic. */
#define GT6_JOB189_LINK 1
#define main rollback188
#include "test_upper_0188.c"
#undef main

static int enabled189, decline189, expired189;
int gt6_job189_expired(uint64_t id) { CHECK(id == 1); return expired189; }
static unsigned booked189, bound189, activated189;
int gt6_job189_mode(void) { return enabled189; }
uint64_t gt6_job189_book(int at_entry)
{
    if (at_entry) ++booked189;
    else ++bound189;
    return decline189 == 1 ? 0u : 1u;
}
int gt6_job189_activate(uint64_t id, w2_compute fn, const void* const* inputs,
                        const uint32_t* sizes, uint32_t n, uint32_t cost)
{
    CHECK(id == 1 && !posted);
    ++activated189;
    if (decline189 == 2) return 0;
    return gt6_batch187_issue(0x14480u, fn, inputs, sizes, n, cost) == id;
}

enum { NORMAL189, RETRY189, SMALL189, ENTRY_EXIT189, STALE189, LATE189,
       REFUSE189, ARM_FAIL189, STACK189, SHADOW189, NEST189, LARGE189,
       IRQ189, LS189, EDGE189, EXPIRED189, DISABLED189, NCASES189 };
static void one189(unsigned kind)
{
    ++cases;
    const unsigned n = kind == SMALL189 ? 64u : kind == LARGE189 ? 257u :
                       kind == EDGE189 ? 65u : kind == SHADOW189 ? 256u : 199u;
    sm_upper.failures = sm_upper.skip = 0;
    booked189 = bound189 = activated189 = 0;
    posted = collected = retired = finish_status = 0;
    enabled189 = upper_mode = kind == SHADOW189 ? 2 : 1;
    late = kind == LATE189;
    expired189 = kind == EXPIRED189;
    decline189 = kind == REFUSE189 ? 1 : kind == ARM_FAIL189 ? 2 : 0;
    corrupt = w2_on = 0;
    upper188_seed(&owner, actual, n);
    memcpy(expected, actual, sizeof(expected));
    owner.pc = 0x4030u;
    if (kind != RETRY189) gt6_job189_enter(&owner);
    CHECK(booked189 == (kind != RETRY189) && !activated189 && !posted);
    if (kind == ENTRY_EXIT189 || kind == DISABLED189) {
        if (kind == DISABLED189) enabled189 = upper_mode = 0;
        gt6_job189_leave(&owner);
        CHECK(retired && !sm_book189.id);
        return;
    }
    owner.pc = 0x99D0u;
    gt6_job189_select(&owner);
    CHECK(bound189 == (kind == RETRY189 || kind == REFUSE189 || kind == EXPIRED189));
    if (expired189) { CHECK(retired == 1u); retired = 0; }
    CHECK(!activated189 && !posted && !memcmp(actual, expected, sizeof(actual)));
    /* A 61D8-like write must be included even if the job was booked earlier. */
    actual[UPPER188_IN + 2u] ^= 0x12u;
    if (kind == IRQ189) {
        owner.irq_frame = &owner;
        gt6_native_smoothmesh_upper_0188(&owner);
        owner.irq_frame = 0;
        CHECK(!posted && !retired);
    }
    if (kind == NEST189) {
        upper188_seed(&foreign, other, n);
        gt6_native_smoothmesh_upper_0188(&foreign);
        gt6_job189_leave(&foreign);
        CHECK(!posted && !retired);
    }
    if (kind == STACK189) owner.gpr[1]._u32[0] += 16;
    if (kind == LS189) owner.ls = other;
    owner.pc = 0x9A38u;
    gt6_native_smoothmesh_upper_0188(&owner);
    owner.ls = actual;
    owner.gpr[1] = spu_pref_u32(UPPER188_STACK);
    const int eligible = kind != SMALL189 && kind != LARGE189 && kind != REFUSE189 &&
                         kind != STACK189 && kind != LS189;
    const int issued = eligible && kind != ARM_FAIL189;
    CHECK(activated189 == (unsigned)eligible && posted == (unsigned)issued);
    CHECK(!sm_book189.id);
    if (kind == STALE189) actual[UPPER188_IN + 4u] ^= 1u;
    upper188_enter_leaf(&owner);
    memcpy(expected, actual, sizeof(expected));
    const unsigned before = _mm_getcsr();
    u128 matrix[4];
    CHECK(sm_xform_guard(&owner, owner.gpr, 1, matrix));
    sm_14480_range(expected, expected, expected + 0x16A40u, UPPER188_IN,
                   UPPER188_OUT, UPPER188_STRIDE, n, matrix[0], matrix[1], matrix[2],
                   matrix[3], owner.gpr[7], 0);
    const unsigned fp = _mm_getcsr();
    _mm_setcsr(before);
    CHECK(gt6_native_smoothmesh_14480(&owner));
    gt6_job189_leave(&owner);
    CHECK(collected == (unsigned)issued && retired == (kind != REFUSE189));
    CHECK(finish_status == (!issued ? 0u : late ? 3u : kind == STALE189 ? 2u : 1u));
    CHECK(!memcmp(expected, actual, sizeof(actual)) && fp == _mm_getcsr());
    CHECK(!sm_upper.id && !sm_book189.id);
}

#ifndef GT6_TEST_JOB_ENTRY
#define GT6_TEST_JOB_ENTRY main
#endif
int GT6_TEST_JOB_ENTRY(void)
{
    CHECK(!rollback188());
    for (unsigned k = 0; k < NCASES189; ++k) one189(k);
    printf("JOB189 CASES=%u EARLY_RUN=0 LEAKS=0 BYTE_DIFFS=0 FP_DIFFS=0\n", NCASES189);
    return 0;
}
