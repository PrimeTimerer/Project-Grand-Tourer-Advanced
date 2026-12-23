/* The runner adapts the deterministic 0202 owner fixture to two widths. */
#include <stdint.h>
static uint32_t prefix203;
#include "early_owner.inc"

static void gate203(int mode, int mode_change)
{
    const uint32_t count=192u, loop=0x13220u;
    ++cases;
    sm_upper.failures=sm_upper.skip=0;
    booked189=bound189=activated189=posted=collected=retired=finish_status=0;
    fused202_issued=fused202_computed=0;
    enabled189=upper_mode=mode;
    expired189=decline189=w2_on=late=corrupt=0;
    populate202(count,16u,NORMAL202);
    owner.pc=0x4030u;
    gt6_job189_enter(&owner);
    owner.pc=0x99d0u;
    gt6_job189_select(&owner);
    CHECK(sm_book189.id && booked189==1u && !bound189);
    back_edge202(loop,count,16u);
    memcpy(expected,actual,sizeof expected);
    if (mode_change) upper_mode=3-mode;
    else expired189=1;
    gt6_job200_ready(&owner,loop);
    CHECK(!posted && !activated189 && !fused202_issued && !fused202_computed);
    CHECK(!memcmp(actual,expected,sizeof expected));
    if (mode_change) CHECK(sm_book189.id && !retired);
    else CHECK(!sm_book189.id && retired==1u);
    gt6_job189_leave(&owner);
    CHECK(!sm_book189.id && !sm_upper.id && !sm_scope191.owner && !gt6_job200_split && retired==1u);
}

int main(void)
{
    const char* flag=getenv("GT6_JOB_EARLY_0203");
    const int early=flag && (!strcmp(flag,"1") || !strcmp(flag,"2")) ? flag[0]-'0' : 0;
    const int mode=early ? early : 1;
    prefix203=early ? 32u : 64u;
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    sm_mode=3;
    CHECK(!_putenv_s("GT6_JOB_LEAD_0197","0") && !_putenv_s("GT6_JOB_LEAD_0201","0") &&
          !_putenv_s("GT6_JOB_PREP_0192","0") && !_putenv_s("GT6_JOB_PREFIX_0200","0") &&
          !_putenv_s("GT6_JOB_BOOK_0201","1") && !_putenv_s("GT6_JOB_FUSE_0202",early ? "0" : "1"));
    for (int tail=0;tail<=1;++tail) {
        CHECK(!_putenv_s("GT6_JOB_TAIL_0201",tail ? "1" : "0"));
        sm_lead197_mode=-1;
        CHECK(sm_lead197_on() && sm_lead201 && sm_fuse202==mode && sm_early203==early);
        for (int style=0;style<CASES202;++style) {
            if (style==SHADOW_BAD202 && mode!=2) continue;
            case202(192u,0x13220u,mode,1,style);
            case202(256u,0x13790u,mode,1,style);
        }
        gate203(mode,0);
        if (early) gate203(mode,1);
    }
    printf("EARLY_0203 MODE=%d PREFIX=%u CASES=%u LS_DIFF=0 FP_DIFF=0\n",early,prefix203,cases);
    return 0;
}
