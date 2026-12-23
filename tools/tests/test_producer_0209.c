#include <windows.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "spu_context.h"
#include "spu_helpers.h"
#include "gt6_job_0189.h"

volatile int g_spu_direct=1;
uint8_t g_spu_stack_reset_hint[1024];
int g_spu_ls_watch_n;
SPU_THREAD_LOCAL uint32_t gt6_job200_split;
static unsigned prefix_calls, fused_calls, fused_groups;

void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_overlay_note_ls_write(spu_context* ctx,uint32_t address,uint32_t size)
{
    ctx->dcache_residency=ctx->dcache_residency*31u+address+size;
}
void spu_ls_watch_slow(uint32_t addr,int write,const uint8_t* bytes,uint32_t pc,uint32_t lr)
{
    (void)addr; (void)write; (void)bytes; (void)pc; (void)lr;
}
void gt6_job200_ready(spu_context* ctx,uint32_t loop) { (void)ctx; (void)loop; ++prefix_calls; }
uint64_t gt6_job204_detach(spu_context* ctx,uint32_t n) { (void)ctx; (void)n; return 0; }
uint64_t gt6_job208_detach(spu_context* ctx,uint32_t n,unsigned pair,int* early)
{
    (void)ctx; (void)n; (void)pair; (void)early; return 0;
}
int gt6_job204_activate(uint64_t id,w2_compute fn,gt6_batch204_seal seal,const void* owner,uint32_t cost)
{
    (void)id; (void)fn; (void)seal; (void)owner; (void)cost;
    abort();
}
int gt6_job204_take(uint64_t id,void* out,uint32_t expected,gt6_batch204_match match,const void* owner)
{
    (void)id; (void)out; (void)expected; (void)match; (void)owner;
    abort();
}
void gt6_job204_finish(uint64_t id,unsigned status,unsigned pair)
{
    (void)id; (void)status; (void)pair;
    abort();
}

#include "producer0209.inc"

static void gt6_producer_probe209(unsigned n,unsigned pair)
{
    (void)pair;
    ++fused_calls;
    fused_groups+=n;
}

typedef void (*Entry209)(spu_context*);
static const Entry209 entries209[]={jobmod_9039b3cc346b_e0030_spu_func_00013080,
                                   jobmod_9039b3cc346b_e0030_spu_func_00013598};
static spu_context initial209,base209,fused209;
static uint8_t external_a209[SPU_LS_SIZE],external_b209[SPU_LS_SIZE];
static uint32_t rng209=0x209FFA12u;
enum { MATRIX209=0x16700u, OUT209=0x24000u };

static uint32_t random209(void)
{
    rng209^=rng209<<13; rng209^=rng209>>17; rng209^=rng209<<5;
    return rng209;
}

static void seed209(unsigned pair,unsigned n,unsigned rem,unsigned pitch,unsigned corpus)
{
    spu_context* const ctx=&initial209;
    memset(ctx,0,sizeof *ctx);
    ctx->ls=ctx->ls_store;
    for (unsigned at=0;at<SPU_LS_SIZE;at+=4u) {
        const uint32_t rand=random209();
        const uint32_t word = corpus==1u ?
            ((rand&0x807fffffu) | ((120u+(rand&7u))<<23)) : rand;
        spu_ls_write32(ctx,at,word);
    }
    for (unsigned r=0;r<128u;++r)
        for (unsigned lane=0;lane<4u;++lane) ctx->gpr[r]._u32[lane]=random209();
    ctx->pc=pair ? 0x13598u : 0x13080u;
    ctx->steps=100u;
    ctx->host_depth=2u;
    ctx->image_id=249;
    ctx->gpr[0]=spu_link(0x9A38u);
    ctx->gpr[3]._u32[0]=OUT209;
    ctx->gpr[4]._u32[0]=pitch;
    ctx->gpr[5]._u32[0]=4u*n+rem;
    ctx->gpr[6]._u32[0]=MATRIX209;
    spu_ls_write128(ctx,0x165A0u,spu__x8_st(_mm_setr_epi32(0x08090a0b,0x18191a1b,0x0c0d0e0f,0x1c1d1e1f)));
    spu_ls_write128(ctx,0x165B0u,spu__x8_st(_mm_setr_epi32(0x00010203,0x10111213,0x04050607,0x14151617)));
    if (corpus==2u) {
        const u128 special=spu__x8_st(_mm_setr_epi32(0x7F800000u,0x80000000u,0x7FC12345u,0x00000001u));
        for (unsigned at=0;at<64u;at+=16u) spu_ls_write128(ctx,MATRIX209+at,special);
    }
    g_spu_direct=1;
    g_spu_ls_watch_n=0;
    g_spu_fix_count=0;
    gt6_job200_split=0;
    memset(g_spu_stack_reset_hint,0,sizeof g_spu_stack_reset_hint);
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
#endif
}

static void setup209(spu_context* ctx,uint8_t* external)
{
    memcpy(ctx,&initial209,sizeof *ctx);
    ctx->ls=external ? external : ctx->ls_store;
    if (external) memcpy(external,initial209.ls_store,SPU_LS_SIZE);
    SPU__TRAMP(ctx)=NULL;
}

static unsigned drain209(spu_context* ctx,Entry209 call)
{
    unsigned trace=0;
    do {
        SPU__TRAMP(ctx)=NULL;
        call(ctx);
        call=SPU__TRAMP(ctx);
        if (call) trace=trace*33u+ctx->pc;
    } while (call);
    return trace;
}

static int compare209(unsigned pair,unsigned groups,unsigned row,int external,unsigned csr)
{
    setup209(&base209,external ? external_a209 : NULL);
    setup209(&fused209,external ? external_b209 : NULL);
    gt6_producer_fuse_0209_mode=0;
    const unsigned begin_prefix=prefix_calls, begin_fused=fused_calls, begin_groups=fused_groups;
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    const int read_diag=g_spu_ls_rdiag,write_diag=g_spu_ls_wdiag;
#endif
    _mm_setcsr(csr);
    const unsigned baseline_trace=drain209(&base209,entries209[pair]);
    const unsigned expected_flags=_mm_getcsr(), expected_prefix=prefix_calls-begin_prefix;
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    g_spu_ls_rdiag=read_diag;
    g_spu_ls_wdiag=write_diag;
#endif
    _mm_setcsr(csr);
    gt6_producer_fuse_0209_mode=-1;
    const unsigned actual_trace=drain209(&fused209,entries209[pair]);
    if (memcmp(base209.ls,fused209.ls,SPU_LS_SIZE)) {
        fprintf(stderr,"PRODUCER0209 row=%u pair=%u LS_DIFF\n",row,pair);
        return 0;
    }
    base209.ls=fused209.ls=NULL;
    if (memcmp(&base209,&fused209,sizeof base209) || _mm_getcsr()!=expected_flags ||
        actual_trace!=baseline_trace || prefix_calls-begin_prefix!=2u*expected_prefix ||
        fused_calls-begin_fused!=(groups!=0u) || fused_groups-begin_groups!=groups) {
        fprintf(stderr,"PRODUCER0209 row=%u pair=%u CONTEXT_FP_TRACE_OR_ADMISSION_DIFF got=%u expected=%u\n",
                row,pair,fused_groups-begin_groups,groups);
        return 0;
    }
    return 1;
}

static int verify209(void)
{
    const char* env=getenv("GT6_PRODUCER_FUSE_0209");
    const unsigned active=!(env && !strcmp(env,"0"));
    const char* extra=getenv("GT6_PRODUCER_PAIR_0209");
    unsigned vectors=0,rejected=0;
    for (unsigned pair=0;pair<2u;++pair) {
        for (unsigned n=16u;n<=64u;++n)
            for (unsigned rem=0;rem<4u;++rem) {
                seed209(pair,n,rem,(pair ? 32u : 16u)+16u*(n%5u),(n+rem)%3u);
                if (!compare209(pair,active*(!pair || (extra && !strcmp(extra,"1")))*n,vectors++,(int)(n&1u),SPU_MXCSR_RZFZ|(n&4u))) return 1;
            }
        for (unsigned check=0;check<16u;++check) {
            seed209(pair,48u,0u,32u,1u);
            unsigned csr=SPU_MXCSR_RZFZ;
            switch (check) {
            case 0: initial209.gpr[5]._u32[0]=3u; break;
            case 1: initial209.gpr[5]._u32[0]=4u*65u; break;
            case 2: ++initial209.gpr[4]._u32[0]; break;
            case 3: initial209.gpr[3]._u32[0]=SPU_LS_SIZE-64u; break;
            case 4: initial209.ls[0x165A0u]^=1u; break;
            case 5: initial209.ls[0x165B0u]^=1u; break;
            case 6: {
                const unsigned page=OUT209>>SPU_CODE_PAGE_SHIFT;
                initial209.resident_code_pages[page>>6]|=UINT64_C(1)<<(page&63u);
                break;
            }
            case 7: initial209.irq_frame=&initial209; break;
            case 8: initial209.int_enable=initial209.event_status=initial209.event_mask=1u; break;
            case 9: initial209.steps=0; break;
            case 10: g_spu_ls_watch_n=1; break;
            case 11: g_spu_direct=0; break;
            case 12: g_spu_stack_reset_hint[((pair ? 0x13790u : 0x13220u)>>2)&1023u]=1u; break;
            case 13: g_spu_stack_reset_hint[((pair ? 0x13670u : 0x13080u)>>2)&1023u]=1u; break;
            case 14: gt6_job200_split=(48u-16u)|GT6_JOB204_SPLIT; break;
            case 15: csr&=~_MM_ROUND_MASK; break;
            }
            if (!compare209(pair,0,vectors++,0,csr)) return 1;
            ++rejected;
        }
    }
    printf("PRODUCER0209 VECTORS=%u REJECTED=%u FUSED=%u GROUPS=%u DIFFS=0\n",
           vectors,rejected,fused_calls,fused_groups);
    return 0;
}

static uint32_t hash209(const spu_context* ctx)
{
    uint32_t value=(uint32_t)ctx->pc;
    for (unsigned i=0;i<SPU_LS_SIZE;++i) value=(value^ctx->ls[i])*16777619u;
    for (unsigned r=0;r<128u;++r)
        for (unsigned lane=0;lane<4u;++lane) value=(value^ctx->gpr[r]._u32[lane])*16777619u;
    return value;
}

static int bench209(void)
{
    enum { CALLS209=900 };
    const ULONGLONG deadline=GetTickCount64()+12500u;
    for (unsigned trial=0;trial<16u;++trial) {
        uint32_t previous=0;
        const unsigned pair=trial&3u,track=(trial>>2)&1u,groups=trial&8u ? 64u : 48u;
        seed209(track,groups,0u,32u,1u);
        for (unsigned arm=0;arm<2u;++arm) {
            const unsigned active=(pair+arm)&1u;
            setup209(&fused209,NULL);
            gt6_producer_fuse_0209_mode=(int)(active*2u);
            _mm_setcsr(SPU_MXCSR_RZFZ);
            const unsigned before=fused_groups;
            ULONG64 begin,end;
            if (!QueryThreadCycleTime(GetCurrentThread(),&begin)) return 2;
            for (unsigned call=0;call<CALLS209;++call) {
                /* Rewrite output overlaps this invocation's source. Restore
                 * the changed bytes so the next workload has the same inputs. */
                memcpy(fused209.ls+OUT209,initial209.ls+OUT209,groups*4u*32u);
                memcpy(fused209.gpr,initial209.gpr,sizeof fused209.gpr);
                fused209.pc=initial209.pc;
                if (drain209(&fused209,entries209[track])) return 1;
                if (!(call&31u) && GetTickCount64()>=deadline) return 3;
            }
            if (!QueryThreadCycleTime(GetCurrentThread(),&end)) return 2;
            const uint32_t hash=hash209(&fused209);
            const unsigned actual=fused_groups-before;
            if (actual!=active*CALLS209*groups || (arm && hash!=previous)) return 1;
            previous=hash;
            printf("PRODUCER_SCREEN0209 PAIR=%u ARM=%c LOOP=%x CYCLES=%llu CALLS=%u "
                   "VERTICES=%u FUSED_GROUPS=%u TRANSFERS_AVOIDED=%u HASH=%08x\n",
                   pair,(int)('A'+active),track ? 0x13790u : 0x13220u,end-begin,CALLS209,
                   CALLS209*groups*4u,actual,active*CALLS209*(1u+track),hash);
        }
    }
    return 0;
}

int main(int argc,char** argv)
{
    spu__rz_mark(1);
    if (argc==2 && !strcmp(argv[1],"--bench")) return bench209();
    return argc==1 ? verify209() : 2;
}
