/* Actual pinned loops, standalone, one optional three-way screen. */
#include "batch_source_0204.inc"
#include "pipeline204.inc"

static split_loop0200 const pipe_loops[] = {pipe_split_13220,pipe_split_13790};
static const gt6_pipe_ops204* const pipes[]={&pipe204_ops_13220,&pipe204_ops_13790};
int test_batch_arm204(unsigned arm);
int test_burst_idle204(void);
#define NEED204(x) do { if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); abort(); } } while (0)

/* Force an on-time handoff, without a scheduler or any assumption about
 * worker availability. Compare to the original unmodified lifted producer. */
static void vectors204(void)
{
    static gt6_pipe_input204 input;
    static gt6_pipe_output204 output;
    unsigned cases=0,rejected=0;
    for (unsigned pair=0;pair<2;++pair) for (unsigned n=48u;n<=64u;++n)
    for (unsigned k=0;k<32u;++k) {
        const gt6_pipe_ops204* op=pipes[pair];
        const unsigned pitch=pair ? 32u+16u*(k%3) : 16u+16u*(k%4);
        const unsigned src=(k&8u) ? UPPER188_IN+((k&4u)?pitch*8u:0u) : SOURCE0200;
        const unsigned tail=n/3, head=n-tail;
        for (unsigned a=0;a<2;++a) {
            spu_context* ctx=states+a;
            seed_split0200(ctx,scratch[a],pair,n*4u);
            enter_split0200(ctx,pair,n*4u);
            ctx->gpr[op->src]._u32[0]=src;
            ctx->gpr[4]._u32[0]=pitch;
            ctx->gpr[op->step]._u32[0]=4u*pitch;
            ctx->gpr[pair?54:65]._u32[0]=2u*pitch;
            ctx->gpr[pair?51:64]._u32[0]=3u*pitch;
            if (pair) {
                ctx->gpr[53]._u32[0]=pitch+16u;
                ctx->gpr[52]._u32[0]=2u*pitch+16u;
                ctx->gpr[47]._u32[0]=3u*pitch+16u;
            }
            for (unsigned lane=1;lane<4;++lane) {
                ctx->gpr[op->src]._u32[lane]=k+lane;
                ctx->gpr[op->ctr]._u32[lane]=k*lane;
                ctx->gpr[op->step]._u32[lane]=0xffffffffu-k-lane;
            }
            if (k&16u) {
                for (unsigned j=0;j<n*4u;++j) {
                    u128 v=finite_split0200();
                    v._u32[j&3u]=(j%3u==0) ? 0x7fa00003u : (j%3u==1) ? 0xff800000u : 0x80000000u;
                    spu_ls_write128(ctx,src+j*pitch,v);
                }
            }
        }
        spu_context* ctx=states+1;
        const unsigned before=_mm_getcsr();
        continuations0200=0;
        raw0200[pair](states);
        const unsigned original=_mm_getcsr();
        _mm_setcsr(before);
        const gt6_pipe_owner204 t={op,ctx,pitch,src,UPPER188_IN,head,tail};
        const unsigned size=pipe204_seal(&t,&input,sizeof input);
        NEED204(size && !pipe204_work(&input,size-1,&output,sizeof output));
        NEED204(!pipe204_work(&input,size,&output,64));
        const unsigned bytes=pipe204_work(&input,size,&output,sizeof output);
        NEED204(bytes==offsetof(gt6_pipe_output204,stores)+tail*64u*(1u+pair));
        NEED204(_mm_getcsr()==before);
        op->owner(ctx,head);
        NEED204(op->entry(ctx->gpr,output.join));
        NEED204(pipe204_match(&t,&input,size));
        const unsigned bad=src+(head*4u+k)*pitch+15u+16u*pair;
        ctx->ls[bad]^=1u;
        NEED204(!pipe204_match(&t,&input,size));
        ctx->ls[bad]^=1u;
        output.join[op->ctr]._u32[2]^=1u;
        NEED204(!op->entry(ctx->gpr,output.join));
        output.join[op->ctr]._u32[2]^=1u;
        rejected+=4;
        NEED204(pipe204_stores(&t,&output,0));
        memcpy(ctx->gpr,output.final,sizeof output.final);
        _mm_setcsr(_mm_getcsr()|output.flags);
        NEED204(!memcmp(ctx->gpr,states[0].gpr,sizeof ctx->gpr));
        NEED204(!memcmp(ctx->ls,states[0].ls,SPU_LS_SIZE));
        NEED204(_mm_getcsr()==original);
        ++cases;
    }
    printf("PIPE_VECTORS204 CASES=%u REJECTED=%u REGS=0 LS=0 FP=0\n",cases,rejected);
}

static int local204(void)
{
    unsigned calls=0, applied=0;
    const char* opt=getenv("GT6_BODY_LOCAL_0204");
    const int enabled=!opt || strcmp(opt,"0");
    for (unsigned pair=0; pair<2; ++pair) for (unsigned n=16; n<=64; ++n) {
        for (unsigned arm=0;arm<2;++arm) {
            seed_split0200(states+arm,scratch[arm],pair,4u*n);
            enter_split0200(states+arm,pair,4u*n);
        }
        const unsigned saved=_mm_getcsr();
        continuations0200=0;
        raw0200[pair](states);
        const unsigned flags=_mm_getcsr();
        _mm_setcsr(saved);
        spu_context* ctx=states+1;
        const unsigned page=UPPER188_IN>>SPU_CODE_PAGE_SHIFT;
        const uint64_t bit=UINT64_C(1)<<(page&63u);
        ctx->resident_code_pages[page>>6]|=bit;
        NEED204(!gt6_pipe204(ctx,pipes[pair]));
        ctx->resident_code_pages[page>>6]&=~bit;
        int hit=gt6_pipe204(ctx,pipes[pair]);
        NEED204(hit==enabled);
        if (!hit) raw0200[pair](ctx);
        NEED204(!memcmp(ctx->gpr,states[0].gpr,sizeof ctx->gpr));
        NEED204(!memcmp(ctx->ls,states[0].ls,SPU_LS_SIZE));
        NEED204(_mm_getcsr()==flags);
        ++calls;
        applied+=(unsigned)hit;
    }
    printf("LOCAL204 CASES=%u APPLIED=%u CODE_REJECTED=%u LS=0 REGS=0 FP=0\n",calls,applied,calls);
    return applied ? 0 : 3;
}

enum { PIPE_N=102 };
static struct { unsigned fp; uint8_t ls[SPU_LS_SIZE]; u128 g[128]; } reference[PIPE_N];
typedef struct { uint64_t cycles, ticks, posted, taken, late, stale, bad, cancel, vertices; } totals204;

static void row204(unsigned arm,unsigned mode,unsigned count,int record,int timing,totals204* s)
{
    NEED204(test_batch_arm204(arm==2u?mode:0u));
    uint64_t before[8];
    memcpy(before,sm_pipe204_stats,sizeof before);
    for (unsigned j=0;j<count;++j) {
        const unsigned pair=j&1u,n=192u+4u*((j>>1)%17u);
        spu_context* const ctx=states;
        seed_split0200(ctx,scratch[0],pair,n);
        ctx->pc=0x4030u;
        continuations0200=0;
        ULONG64 c0=0,c1=0;
        LARGE_INTEGER q0={0},q1={0};
        if (timing) NEED204(QueryPerformanceCounter(&q0) && QueryThreadCycleTime(GetCurrentThread(),&c0));
        gt6_job189_enter(ctx);
        ctx->pc=0x99d0u;
        gt6_job189_select(ctx);
        enter_split0200(ctx,pair,n);
        (arm?pipe_loops:staged0200)[pair](ctx);
        --ctx->host_depth;
        ctx->pc=0x9a38u;
        gt6_native_smoothmesh_upper_0188(ctx);
        upper188_enter_leaf(ctx);
        NEED204(gt6_native_smoothmesh_14480(ctx));
        gt6_job189_leave(ctx);
        if (timing) NEED204(QueryThreadCycleTime(GetCurrentThread(),&c1) && QueryPerformanceCounter(&q1));
        NEED204(continuations0200==1u && !sm_upper.id && !sm_book189.id && !gt6_job200_split);
        s->cycles+=c1-c0;
        s->ticks+=(uint64_t)(q1.QuadPart-q0.QuadPart);
        s->vertices+=n;
        if (record) {
            reference[j].fp=_mm_getcsr();
            memcpy(reference[j].g,ctx->gpr,sizeof reference[j].g);
            memcpy(reference[j].ls,ctx->ls,SPU_LS_SIZE);
        } else {
            NEED204(reference[j].fp==_mm_getcsr());
            NEED204(!memcmp(reference[j].g,ctx->gpr,sizeof reference[j].g));
            NEED204(!memcmp(reference[j].ls,ctx->ls,SPU_LS_SIZE));
        }
    }
    s->posted=sm_pipe204_stats[0]+sm_pipe204_stats[1]-before[0]-before[1];
    s->cancel=sm_pipe204_stats[2]-before[2];
    s->taken=sm_pipe204_stats[3]-before[3];
    s->stale=sm_pipe204_stats[4]-before[4];
    s->late=sm_pipe204_stats[5]-before[5];
    s->bad=sm_pipe204_stats[6]-before[6];
    NEED204(s->posted==s->cancel+s->taken+s->late+s->stale+s->bad);
    NEED204(!s->bad && !s->stale && (arm==2u ? !!s->posted : !s->posted));
}

int main(int argc,char** argv)
{
    if (argc!=2) return 2;
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    if (!strcmp(argv[1],"--local")) return local204();
    if (!strcmp(argv[1],"--vectors")) { vectors204(); return 0; }
    const int timing=!strcmp(argv[1],"--bench");
    const unsigned mode=!strcmp(argv[1],"--shadow")?2u:1u;
    if (!timing && mode!=2u && strcmp(argv[1],"--check")) return 2;
    NEED204(!_putenv_s("GT6_JOB_PIPE_0204",mode==2u?"2":"1") &&
            !_putenv_s("GT6_JOB_BOOK_0201","1") && !_putenv_s("GT6_UPPER_BACKOFF_0188","0") &&
            !_putenv_s("GT6_VH_WORKERS","2") && !_putenv_s("GT6_VH_SCHED","1") &&
            !_putenv_s("GT6_VH_VERIFY","0") && !_putenv_s("GT6_VH_TRACE","0"));
    sm_mode=3;
    const ULONGLONG deadline=GetTickCount64()+28000u;
    gt6_wave2_start();
    LARGE_INTEGER hz={0};
    if (timing) NEED204(QueryPerformanceFrequency(&hz));
    for (unsigned pair=0;pair<(timing?4u:1u);++pair) {
        const unsigned count=timing?PIPE_N:34u;
        totals204 s[3]={0};
        for (unsigned k=0;k<3;++k) {
            const unsigned arm=(pair&1u)?2u-k:k;
            row204(arm,mode,count,k==0,timing,s+arm);
            NEED204(GetTickCount64()<deadline);
        }
        printf("PAIR=%u ORDER=%s A_CYCLES=%" PRIu64 " B_CYCLES=%" PRIu64 " C_CYCLES=%" PRIu64
               " A_WALL=%" PRIu64 " B_WALL=%" PRIu64 " C_WALL=%" PRIu64 " HZ=%" PRIu64
               " N=%u VERTICES=%" PRIu64 " ATTEMPT=%" PRIu64 " CANCEL=%" PRIu64 " TAKEN=%" PRIu64
               " LATE=%" PRIu64 " STALE=%" PRIu64 " BAD=%" PRIu64 " DIFF=0\n",
               pair,pair&1u?"CBA":"ABC",s[0].cycles,s[1].cycles,s[2].cycles,
               s[0].ticks,s[1].ticks,s[2].ticks,(uint64_t)hz.QuadPart,count,s[0].vertices,
               s[2].posted,s[2].cancel,s[2].taken,s[2].late,s[2].stale,s[2].bad);
    }
    NEED204(test_burst_idle204());
    gt6_wave2_stop();
    return 0;
}
