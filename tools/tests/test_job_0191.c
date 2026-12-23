/* Run in separate processes with GT6_JOB_AHEAD_0191=0 and =2. */
#define GT6_TEST_JOB_ENTRY job189_main
#include "test_job_0189.c"
#undef GT6_TEST_JOB_ENTRY

enum { OUTSIDE191, READY191, STALE191, LEAVE_BOOKED191, LEAVE_ARMED191, WRONG_RESIDENT191, WRONG_LS191 };

static void clear191(void)
{
    CHECK(!sm_scope191.owner && !sm_book189.id && !sm_upper.id);
    sm_upper.failures = sm_upper.skip = 0;
    booked189 = bound189 = activated189 = 0;
    posted = collected = retired = finish_status = 0;
    enabled189 = upper_mode = 1;
    decline189 = expired189 = late = corrupt = w2_on = 0;
}

static void verify_leaf191(void)
{
    upper188_enter_leaf(&owner);
    memcpy(expected, actual, sizeof(expected));
    const unsigned before = _mm_getcsr();
    u128 matrix[4];
    CHECK(sm_xform_guard(&owner, owner.gpr, 1, matrix));
    sm_14480_range(expected, expected, expected + 0x16A40u, UPPER188_IN,
                   UPPER188_OUT, UPPER188_STRIDE, owner.gpr[83]._u32[0],
                   matrix[0], matrix[1], matrix[2], matrix[3], owner.gpr[7], 0);
    const unsigned fp = _mm_getcsr();
    _mm_setcsr(before);
    CHECK(gt6_native_smoothmesh_14480(&owner));
    CHECK(!memcmp(expected, actual, sizeof(actual)) && fp == _mm_getcsr());
}

static void one191(unsigned kind, int enabled)
{
    const uint32_t resident = 0x15B62B86u;
    ++cases;
    clear191();
    upper188_seed(&owner, actual, 199u);
    owner.image_id = (int)resident;
    owner.resident_ovl = 0x10030;
    memcpy(expected, actual, sizeof(expected));
    const int entered = kind != OUTSIDE191;
    const unsigned booked = entered && enabled;
    if (entered) {
        /* Simulate the entry hook emitted only by full-hash staging. */
        owner.pc = 0x4030u;
        gt6_job189_enter(&owner);
        CHECK((sm_scope191.owner == &owner) == enabled);
    }
    CHECK(booked189 == booked && !bound189 && !posted && !activated189);
    if (kind == LEAVE_BOOKED191) {
        owner.pc = 0x40DCu;
        gt6_job189_leave(&owner);
        CHECK(!sm_scope191.owner && !sm_book189.id);
    }
    if (kind == WRONG_RESIDENT191) owner.image_id ^= 1;
    if (kind == WRONG_LS191) {
        memcpy(other, actual, sizeof(other));
        owner.ls = other;
    }
    owner.pc = 0x99D0u;
    gt6_job189_select(&owner);
    CHECK(!bound189 && !posted && !activated189 && !memcmp(expected, actual, sizeof(actual)));

    /* Model the guarded producer's LS write between selection and 9A38. */
    owner.pc = 0x61D8u;
    const uint32_t produced = SPU_BSWAP32(0x3f400000u);
    memcpy(owner.ls + UPPER188_IN, &produced, sizeof(produced));
    memcpy(expected, owner.ls, sizeof(expected));
    owner.pc = 0x9A38u;
    gt6_native_smoothmesh_upper_0188(&owner);
    const unsigned issued = enabled && (kind == READY191 || kind == STALE191 || kind == LEAVE_ARMED191);
    CHECK(activated189 == issued && posted == issued);
    CHECK(!memcmp(expected, owner.ls, sizeof(expected)));
    owner.image_id = (int)resident;
    owner.ls = actual;
    if (kind == LEAVE_ARMED191) {
        owner.pc = 0x40DCu;
        gt6_job189_leave(&owner);
        CHECK(!sm_scope191.owner && !sm_upper.id);
    }
    if (kind == STALE191) actual[UPPER188_IN] ^= 1u;
    verify_leaf191();
    owner.pc = 0x40DCu;
    gt6_job189_leave(&owner);
    const unsigned consumed = issued && kind != LEAVE_ARMED191;
    CHECK(collected == consumed && retired == booked);
    CHECK(finish_status == (consumed ? (kind == STALE191 ? 2u : 1u) : 0u));
    CHECK(!sm_scope191.owner && !sm_book189.id && !sm_upper.id);
    owner.pc = 0x99D0u;
    gt6_job189_select(&owner);
    owner.pc = 0x9A38u;
    gt6_native_smoothmesh_upper_0188(&owner);
    CHECK(!bound189 && posted == issued && activated189 == issued);
}

int main(void)
{
    const char* mode = getenv("GT6_JOB_AHEAD_0191");
    CHECK(mode && (!strcmp(mode, "0") || !strcmp(mode, "2")));
    const int enabled = !strcmp(mode, "2");
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 1;
    for (unsigned kind = OUTSIDE191; kind <= WRONG_LS191; ++kind)
        one191(kind, enabled);
    printf("JOB191 MODE=%s CASES=%u BYTE_DIFFS=0 FP_DIFFS=0 LEAKS=0\n", mode, cases);
    return 0;
}
