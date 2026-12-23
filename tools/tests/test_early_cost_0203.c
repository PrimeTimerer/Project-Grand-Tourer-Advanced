/* Same pinned loop bodies and production owner path across all three arms.
 * References and seed construction stay outside the owner QTC interval. */
#include "early_source.inc"

void test_early_arm203(unsigned arm);
int test_early_stats203(uint64_t* wakes,uint64_t* claims,uint64_t* alerts,uint64_t* joined);
int test_early_idle203(void);

enum { CALLS203=102 };
typedef struct {
    uint64_t cycles, captures[2], taken, late, bad, wakes, claims, alerts, joined;
    unsigned mismatch;
} cost203;
static struct {
    uint8_t ls[SPU_LS_SIZE];
    u128 gpr[128];
    unsigned fp;
} reference203[CALLS203];

static int arm203(unsigned arm,unsigned calls,int record,int timing,ULONGLONG deadline,cost203* cost)
{
    if (!test_early_idle203()) return 0;
    test_early_arm203(arm);
    sm_early203=arm==1u;
    const uint64_t* const stats=arm==1u ? sm_early203_stats : sm_lead201_stats;
    uint64_t before[8], wakes, claims, alerts, joined;
    memcpy(before,stats,sizeof before);
    if (!test_early_stats203(&wakes,&claims,&alerts,&joined)) return 0;
    spu_context* const ctx=&states[0];
    for (unsigned i=0;i<calls;++i) {
        if (GetTickCount64()>=deadline) return 0;
        const uint32_t n=192u+4u*((i>>1)%17u);
        const unsigned loop=i&1u;
        seed_split0200(ctx,scratch[0],loop,n);
        ctx->pc=0x4030u;
        continuations0200=0;
        ULONG64 begin=0,end=0;
        if (timing && !QueryThreadCycleTime(GetCurrentThread(),&begin)) return 0;
        gt6_job189_enter(ctx);
        ctx->pc=0x99d0u;
        gt6_job189_select(ctx);
        enter_split0200(ctx,loop,n);
        staged0200[loop](ctx);
        --ctx->host_depth;
        ctx->pc=0x9a38u;
        gt6_native_smoothmesh_upper_0188(ctx);
        upper188_enter_leaf(ctx);
        if (!gt6_native_smoothmesh_14480(ctx)) return 0;
        gt6_job189_leave(ctx);
        if (timing && (!QueryThreadCycleTime(GetCurrentThread(),&end) || end<=begin)) return 0;
        cost->cycles+=end-begin;
        if (continuations0200!=1u || sm_upper.id || sm_book189.id || gt6_job200_split) return 0;
        const unsigned fp=_mm_getcsr();
        if (record) {
            memcpy(reference203[i].ls,scratch[0],sizeof scratch[0]);
            memcpy(reference203[i].gpr,ctx->gpr,sizeof ctx->gpr);
            reference203[i].fp=fp;
        } else {
            cost->mismatch+=reference203[i].fp!=fp ||
                memcmp(reference203[i].ls,scratch[0],sizeof scratch[0]) ||
                memcmp(reference203[i].gpr,ctx->gpr,sizeof ctx->gpr);
        }
    }
    if (!test_early_stats203(&cost->wakes,&cost->claims,&cost->alerts,&cost->joined)) return 0;
    cost->wakes-=wakes;
    cost->claims-=claims;
    cost->alerts-=alerts;
    cost->joined-=joined;
    cost->captures[0]=stats[1]-before[1];
    cost->captures[1]=stats[2]-before[2];
    cost->taken=stats[4]-before[4];
    cost->late=stats[6]-before[6];
    cost->bad=stats[5]+stats[7]-before[5]-before[7];
    const uint64_t posted=cost->captures[0]+cost->captures[1];
    return posted<=calls && cost->taken+cost->late+cost->bad==posted &&
        cost->joined<=cost->alerts && cost->joined<=cost->wakes && cost->alerts<=(arm==1u ? calls : 0u) &&
        (arm==1u ? cost->claims<=cost->wakes && cost->wakes<=posted : !cost->wakes && !cost->claims) &&
        (arm!=2u || !posted);
}

int main(int argc,char** argv)
{
    const int timing=argc==2 && !strcmp(argv[1],"--bench");
    if (!timing && !(argc==2 && !strcmp(argv[1],"--check"))) return 2;
    if (_putenv_s("GT6_JOB_FUSE_0202","1") || _putenv_s("GT6_JOB_EARLY_0203","0") ||
        _putenv_s("GT6_JOB_DISPATCH_0203","0") || _putenv_s("GT6_JOB_BOOK_0201","1") ||
        _putenv_s("GT6_JOB_TAIL_0201","1") || _putenv_s("GT6_UPPER_BACKOFF_0188","0") ||
        _putenv_s("GT6_JOB_LEAD_0197","0") || _putenv_s("GT6_JOB_PREP_0192","0") ||
        _putenv_s("GT6_VH_WORKERS","2") || _putenv_s("GT6_VH_SCHED","1") ||
        _putenv_s("GT6_VH_TRACE","0") || _putenv_s("GT6_VH_VERIFY","0") || _putenv_s("GT6_VH_VSPU","0")) return 2;
    const ULONGLONG deadline=GetTickCount64()+29000u;
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    sm_mode=3;
    gt6_wave2_start();
    int rc=gt6_job189_mode()!=1 || !sm_lead197_on() || !sm_fuse202 || sm_early203;
    for (unsigned pair=0;pair<(timing ? 4u : 1u) && !rc;++pair) {
        const unsigned count=timing ? CALLS203 : 34u;
        cost203 result[3]={0};
        for (unsigned turn=0;turn<3u;++turn) {
            const unsigned arm=(pair&1u) ? 2u-turn : turn;
            if (!arm203(arm,count,turn==0,timing,deadline,&result[arm])) {
                fprintf(stderr,"EARLY_COST_0203 pair=%u arm=%c did not complete\n",pair,(int)('A'+arm));
                rc=1;
                break;
            }
        }
        if (rc) break;
        printf("PAIR=%u ORDER=%s A_CYCLES=%" PRIu64 " B_CYCLES=%" PRIu64 " C_CYCLES=%" PRIu64
            " CALLS=%u\n",pair,(pair&1u)?"CBA":"ABC",result[0].cycles,result[1].cycles,result[2].cycles,count);
        for (unsigned arm=0;arm<3u;++arm) {
            const cost203* const r=&result[arm];
            const uint64_t posted=r->captures[0]+r->captures[1];
            printf("PAIR=%u ARM=%c POSTED=%" PRIu64 " TAKEN=%" PRIu64 " REFUSED=%" PRIu64
                " LATE=%" PRIu64 " BAD=%" PRIu64 " CAP13220=%" PRIu64 " CAP13790=%" PRIu64
                " SOLO=%" PRIu64 " DIRECT=%" PRIu64 " ALERTS=%" PRIu64 " JOINED=%" PRIu64 " MISMATCH=%u\n",
                pair,(int)('A'+arm),posted,r->taken,count-posted,
                r->late,r->bad,r->captures[0],r->captures[1],r->wakes,r->claims,r->alerts,r->joined,r->mismatch);
            rc|=r->mismatch!=0 || r->bad!=0;
        }
    }
    gt6_wave2_stop();
    return rc;
}
