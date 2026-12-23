/* Real pinned rewrite loops, identical owner work, one optional AB/BA screen. */
#include "batch_source_0204.inc"

int test_batch_arm204(unsigned arm);

enum { CALLS204=102 };
typedef struct {
    uint64_t owner_cycles, wall_ticks, capture[2], taken, late, bad, vertices;
    unsigned mismatches;
} sample204;
static struct {
    uint8_t ls[SPU_LS_SIZE];
    u128 gpr[128];
    unsigned fp;
} reference204[CALLS204];

static int run204(unsigned arm,unsigned calls,int record,int timing,ULONGLONG deadline,sample204* sample)
{
    if (!test_batch_arm204(arm)) return 0;
    uint64_t before[8];
    memcpy(before,sm_batch204_stats,sizeof before);
    spu_context* const ctx=&states[0];
    for (unsigned i=0;i<calls;++i) {
        if (GetTickCount64()>=deadline) return 0;
        const uint32_t n=192u+4u*((i>>1)%17u);
        const unsigned loop=i&1u;
        seed_split0200(ctx,scratch[0],loop,n);
        ctx->pc=0x4030u;
        continuations0200=0;
        ULONG64 c0=0,c1=0;
        LARGE_INTEGER w0={0},w1={0};
        if (timing && (!QueryPerformanceCounter(&w0) || !QueryThreadCycleTime(GetCurrentThread(),&c0))) return 0;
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
        if (timing && (!QueryThreadCycleTime(GetCurrentThread(),&c1) || !QueryPerformanceCounter(&w1) ||
                       c1<=c0 || w1.QuadPart<=w0.QuadPart)) return 0;
        sample->owner_cycles+=c1-c0;
        sample->wall_ticks+=(uint64_t)(w1.QuadPart-w0.QuadPart);
        sample->vertices+=n;
        if (continuations0200!=1u || sm_upper.id || sm_book189.id || gt6_job200_split) return 0;
        const unsigned fp=_mm_getcsr();
        if (record) {
            memcpy(reference204[i].ls,scratch[0],sizeof scratch[0]);
            memcpy(reference204[i].gpr,ctx->gpr,sizeof ctx->gpr);
            reference204[i].fp=fp;
        } else {
            sample->mismatches+=reference204[i].fp!=fp ||
                memcmp(reference204[i].ls,scratch[0],sizeof scratch[0]) ||
                memcmp(reference204[i].gpr,ctx->gpr,sizeof ctx->gpr);
        }
    }
    sample->capture[0]=sm_batch204_stats[1]-before[1];
    sample->capture[1]=sm_batch204_stats[2]-before[2];
    sample->taken=sm_batch204_stats[4]-before[4];
    sample->late=sm_batch204_stats[6]-before[6];
    sample->bad=sm_batch204_stats[5]+sm_batch204_stats[7]-before[5]-before[7];
    const uint64_t posted=sample->capture[0]+sample->capture[1];
    return posted<=calls && posted==sample->taken+sample->late+sample->bad && (arm || !posted);
}

int main(int argc,char** argv)
{
    const int timing=argc==2 && !strcmp(argv[1],"--bench");
    if (!timing && !(argc==2 && !strcmp(argv[1],"--check"))) return 2;
    if (_putenv_s("GT6_JOB_BATCH_0204","1") || _putenv_s("GT6_JOB_FUSE_0202","0") ||
        _putenv_s("GT6_JOB_EARLY_0203","0") || _putenv_s("GT6_JOB_PREWAKE_0203","0") ||
        _putenv_s("GT6_JOB_BOOK_0201","1") || _putenv_s("GT6_UPPER_BACKOFF_0188","0") ||
        _putenv_s("GT6_JOB_LEAD_0197","0") || _putenv_s("GT6_JOB_PREP_0192","0") ||
        _putenv_s("GT6_VH_WORKERS","2") || _putenv_s("GT6_VH_SCHED","1") ||
        _putenv_s("GT6_VH_TRACE","0") || _putenv_s("GT6_VH_VERIFY","0") || _putenv_s("GT6_VH_VSPU","0")) return 2;
    const ULONGLONG deadline=GetTickCount64()+29000u;
    LARGE_INTEGER hz={0};
    if (timing && !QueryPerformanceFrequency(&hz)) return 2;
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    sm_mode=3;
    gt6_wave2_start();
    int rc=gt6_job189_mode()!=1 || !sm_lead197_on() || sm_batch204!=1;
    for (unsigned pair=0;pair<(timing ? 4u : 1u) && !rc;++pair) {
        const unsigned first=pair&1u, count=timing ? CALLS204 : 34u;
        sample204 value[2]={0};
        if (!run204(first,count,1,timing,deadline,&value[first]) ||
            !run204(first^1u,count,0,timing,deadline,&value[first^1u])) {
            fprintf(stderr,"BATCH_COST_0204 pair=%u incomplete\n",pair);
            rc=1;
            break;
        }
        const sample204* const a=&value[0], *const b=&value[1];
        const uint64_t posted=b->capture[0]+b->capture[1];
        const unsigned diff=a->mismatches+b->mismatches;
        printf("PAIR=%u ORDER=%s A_CYCLES=%" PRIu64 " B_CYCLES=%" PRIu64
            " A_WALL_QPC=%" PRIu64 " B_WALL_QPC=%" PRIu64 " QPC_HZ=%" PRIu64
            " CALLS=%u VERTICES=%" PRIu64 " POSTED=%" PRIu64 " TAKEN=%" PRIu64
            " REFUSED=%" PRIu64 " LATE=%" PRIu64 " BAD=%" PRIu64 " CAP13220=%" PRIu64
            " CAP13790=%" PRIu64 " MISMATCH=%u\n",pair,first?"BA":"AB",
            a->owner_cycles,b->owner_cycles,a->wall_ticks,b->wall_ticks,(uint64_t)hz.QuadPart,
            count,b->vertices,posted,b->taken,count-posted,b->late,b->bad,b->capture[0],b->capture[1],diff);
        rc=diff || a->vertices!=b->vertices || a->bad || b->bad || !b->capture[0] || !b->capture[1];
    }
    gt6_wave2_stop();
    return rc;
}
