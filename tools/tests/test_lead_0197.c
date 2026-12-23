/* The deterministic 0189 pool computes only on collection. This isolates
 * scheduling and stale-result decisions from OS worker timing. */
#define GT6_TEST_JOB_ENTRY job189_prior
#include "test_job_0189.c"
#undef GT6_TEST_JOB_ENTRY

enum { CLEAN197, STALE197, STALE_M197, STALE_OUT197, NO_RESULT197, RESIDENT197,
       EXIT197, SCOPE197, IRQ197, REJECT197, SHORT197, DEPTH197, SHADOW_BAD197, LAST197 };

static void lead_case197(unsigned kind, unsigned rewrite, unsigned mode)
{
    ++cases;
    sm_upper.skip = sm_upper.failures = 0;
    booked189 = bound189 = activated189 = posted = collected = retired = finish_status = 0;
    enabled189 = upper_mode = (int)mode;
    late = kind == NO_RESULT197;
    expired189 = w2_on = 0;
    decline189 = kind == REJECT197 ? 2 : 0;
    corrupt = kind == SHADOW_BAD197;
    const uint32_t n = kind == SHORT197 ? 64u : (cases & 1u) ? 65u : 199u;
    upper188_seed(&owner, actual, n);
    if (kind == RESIDENT197) owner.image_id = 3;
    owner.pc = 0x4030u;
    owner.gpr[16] = spu_pref_u32(rewrite);
    gt6_job189_enter(&owner);
    CHECK(sm_book189.id && booked189 == 1 && !posted && !activated189);
    owner.pc = 0x99d0u;
    memcpy(expected, actual, sizeof expected);
    gt6_job189_select(&owner);
    const unsigned issued = kind != SHORT197 && kind != REJECT197;
    CHECK(posted == (!rewrite && issued) && !memcmp(expected,actual,sizeof expected));
    if (kind == EXIT197) {
        gt6_job189_leave(&owner);
        CHECK(retired == 1u && !sm_upper.id && !sm_book189.id);
        return;
    }
    if (rewrite) actual[UPPER188_IN+2] ^= 0x21u;
    if (kind == IRQ197) {
        owner.irq_frame = &owner;
        gt6_native_smoothmesh_upper_0188(&owner);
        gt6_job189_leave(&owner);
        owner.irq_frame = NULL;
        CHECK(posted == !rewrite && !retired);
    }
    owner.pc = 0x9a38u;
    gt6_native_smoothmesh_upper_0188(&owner);
    gt6_native_smoothmesh_upper_0188(&owner);
    CHECK(posted == issued && activated189 == (kind != SHORT197) && !sm_book189.id);
    if (kind == STALE197) actual[UPPER188_IN+4] ^= 1;
    if (kind == STALE_M197) actual[UPPER188_MAT] ^= 0x80;
    if (kind == STALE_OUT197) actual[UPPER188_OUT+2] ^= 3;
    if (kind == SCOPE197) owner.gpr[1]._u32[0] += 16u;
    if (kind == DEPTH197) ++owner.host_depth;
    upper188_enter_leaf(&owner);
    memcpy(expected, actual, sizeof expected);
    u128 m[4];
    CHECK(sm_xform_guard(&owner,owner.gpr,1,m));
    const unsigned before = _mm_getcsr();
    sm_pairs197_mode = 0;
    sm_14480_range(expected,expected,expected + 0x16a40u,UPPER188_IN,UPPER188_OUT,
        UPPER188_STRIDE,n,m[0],m[1],m[2],m[3],owner.gpr[7],0);
    const unsigned flags = _mm_getcsr();
    _mm_setcsr(before);
    sm_pairs197_mode = 1;
    CHECK(gt6_native_smoothmesh_14480(&owner));
    gt6_job189_leave(&owner);
    CHECK(!memcmp(expected,actual,sizeof expected) && flags == _mm_getcsr());
    CHECK(!sm_upper.id && !sm_book189.id && !sm_scope191.owner && retired == 1u);
    const unsigned stale = kind == STALE197 || kind == STALE_M197 || kind == STALE_OUT197 || kind == SCOPE197;
    CHECK(finish_status == (!issued || kind == DEPTH197 ? 0u : stale ? 2u : late ? 3u : corrupt ? 4u : 1u));
}

int main(void)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 3;
    _mm_setcsr(SPU_MXCSR_RZFZ);
    spu__rz_mark(1);
    if (!sm_lead197_on()) {
        upper188_seed(&owner,actual,199u);
        upper_mode = enabled189 = 1;
        gt6_job189_enter(&owner);
        gt6_job189_select(&owner);
        CHECK(!posted && !activated189);
        gt6_job189_leave(&owner);
        puts("LEAD197 BEFORE EARLY=0");
        return 3;
    }
    for (unsigned m=1;m<=2;++m)
        for (unsigned rewrite=0;rewrite<2;++rewrite)
            for (unsigned k=0;k<LAST197;++k)
                if (m==2 || k!=SHADOW_BAD197) lead_case197(k,rewrite,m);
    CHECK(sm_lead197_stats[2] && sm_lead197_stats[3]);
    printf("LEAD197 CASES=%u EARLY=%llu POST=%llu STALE_ACCEPTED=0 DUPLICATES=0 LEAKS=0 LS_DIFFS=0 FP_DIFFS=0\n",
           cases,(unsigned long long)sm_lead197_stats[2],(unsigned long long)sm_lead197_stats[3]);
    return 0;
}
