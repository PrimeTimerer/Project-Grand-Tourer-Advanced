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

void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_overlay_note_ls_write(spu_context* ctx,uint32_t address,uint32_t size)
{
    ctx->dcache_residency=ctx->dcache_residency*31u+address+size;
}
void spu_ls_watch_slow(uint32_t addr,int write,const uint8_t* bytes,uint32_t pc,uint32_t lr)
{
    (void)addr; (void)write; (void)bytes; (void)pc; (void)lr;
}
void gt6_job200_ready(spu_context* ctx,uint32_t loop) { (void)ctx; (void)loop; abort(); }

#include "pipe0210.inc"

enum { LIMIT210=16384, MATR210=0x16700u };
enum Case210 { HIT210, MISS210, STALE_ROWS210, STALE_START210, SHADOW210, PADDING210, BAD_MASK210 };
static _Alignas(64) uint8_t packet210[LIMIT210],result210[LIMIT210],witness210[LIMIT210];
static unsigned mode210,expected_pair210,offered210,bytes210,output210,cost210,status210;
static unsigned owner_direct210,packed_seals210,pitched_seals210;
static uint64_t rows_saved210;
static int attached210,has_result210;

#define CHECK210(expr) do { if (!(expr)) { \
    fprintf(stderr,"PIPE0210 line=%d case=%u pair=%u check=%s\n",__LINE__,mode210,expected_pair210,#expr); \
    abort(); \
} } while(0)

static void gt6_producer_probe209(unsigned n,unsigned pair)
{
    CHECK210(n>=48u && n<=64u && pair==expected_pair210);
    ++owner_direct210;
}

int gt6_job208_offer(spu_context* ctx,uint32_t vertices,unsigned pair,w2_compute compute,
                     gt6_batch204_seal seal,const void* owner,uint32_t cost)
{
    ++offered210;
    cost210=cost;
    CHECK210(offered210==1u && pair==expected_pair210 && vertices>=192u && vertices<=256u);
    CHECK210(ctx->pc==0x99D0u && !attached210);
    const unsigned before=_mm_getcsr();
    bytes210=seal(owner,packet210,sizeof packet210);
    if (!bytes210) {
        CHECK210(mode210==BAD_MASK210);
        gt6_job200_split=0;
        return 0;
    }
    attached210=1;
    memcpy(witness210,packet210,bytes210);
    const gt6_pipe_input204* input=(const gt6_pipe_input204*)packet210;
    CHECK210(input->count==cost && input->first==vertices/4u-cost && input->pair==pair);
    if (compute==pipe210_work) {
        const gt6_pipe_owner208* task=owner;
        if (task->task.pitch==16u*(1u+pair)) ++packed_seals210;
        else ++pitched_seals210;
        rows_saved210+=4u*(input->count+task->task.ops->span)*(1u+pair);
    }
    if (mode210!=MISS210) {
        output210=compute(packet210,bytes210,result210,sizeof result210);
        CHECK210(output210==offsetof(gt6_pipe_output204,stores)+cost*(1u+pair)*64u);
        CHECK210(_mm_getcsr()==before && !memcmp(witness210,packet210,bytes210));
        has_result210=1;
    }
    return 1;
}

uint64_t gt6_job208_detach(spu_context* ctx,uint32_t n,unsigned pair,int* early)
{
    CHECK210(pair==expected_pair210 && n>=192u && n<=256u && ctx->host_depth==2u);
    CHECK210(ctx->pc==(pair ? 0x13790u : 0x13220u));
    if (!attached210) return 0;
    *early=1;
    gt6_job200_split=0;
    return 1u;
}

uint64_t gt6_job204_detach(spu_context* ctx,uint32_t n)
{
    (void)ctx; (void)n;
    abort();
}

int gt6_job204_activate(uint64_t id,w2_compute fn,gt6_batch204_seal seal,const void* owner,uint32_t cost)
{
    (void)id; (void)fn; (void)seal; (void)owner; (void)cost;
    abort();
}

int gt6_job204_take(uint64_t id,void* out,uint32_t expected,gt6_batch204_match match,const void* owner)
{
    CHECK210(id==1u && attached210 && !memcmp(witness210,packet210,bytes210));
    if (!has_result210) return 0;
    CHECK210(expected==output210);
    if (!match(owner,packet210,bytes210)) {
        CHECK210(mode210==STALE_ROWS210);
        return -1;
    }
    CHECK210(mode210!=STALE_ROWS210);
    memcpy(out,result210,output210);
    return 1;
}

void gt6_job204_finish(uint64_t id,unsigned status,unsigned pair)
{
    CHECK210(id==1u && attached210 && pair==expected_pair210);
    attached210=0;
    status210=status;
}

typedef void (*Entry210)(spu_context*);
static const Entry210 entries210[]={jobmod_9039b3cc346b_e0030_spu_func_00013080,
                                   jobmod_9039b3cc346b_e0030_spu_func_00013598};
static spu_context reference210,candidate210;
static uint32_t random210=0xa720fb2du;

static uint32_t rng210(void)
{
    random210^=random210<<13;random210^=random210>>17;random210^=random210<<5;
    return random210;
}

static u128 base210(void)
{
    return spu_a(spu_ila(0x21720),spu_sf(spu_ila(0x21F0),spu_link(0x61F0)));
}

static void seed210(unsigned pair,unsigned n,unsigned pitch)
{
    spu_context* ctx=&reference210;
    memset(ctx,0,sizeof *ctx);
    ctx->ls=ctx->ls_store;
    for (unsigned at=0;at<SPU_LS_SIZE;at+=4u) {
        const uint32_t word=rng210();
        const uint32_t normal=(word&0x807fffffu) | ((120u+(word&7u))<<23);
        spu_ls_write32(ctx,at,normal);
    }
    for (unsigned reg=0;reg<128u;++reg)
        for (unsigned lane=0;lane<4u;++lane) ctx->gpr[reg]._u32[lane]=rng210();
    ctx->pc=0x99D0u;
    ctx->steps=100u;
    ctx->host_depth=1u;
    ctx->image_id=249;
    ctx->gpr[16]._u32[0]=MATR210;
    ctx->gpr[69]=spu_ila(0xFFFF);
    ctx->gpr[58]=spu_rotqbyi(spu_ila(pair*32u),2);
    ctx->gpr[80]._u32[0]=7u+n%3u;
    ctx->gpr[83]._u32[0]=4u*n;
    ctx->gpr[92]._u32[0]=pitch;
    spu_ls_write128(ctx,0x165A0u,spu__x8_st(_mm_setr_epi32(0x08090a0b,0x18191a1b,0x0c0d0e0f,0x1c1d1e1f)));
    spu_ls_write128(ctx,0x165B0u,spu__x8_st(_mm_setr_epi32(0x00010203,0x10111213,0x04050607,0x14151617)));
    if (mode210==BAD_MASK210) ctx->ls[0x165A0u]^=1u;
    memcpy(&candidate210,ctx,sizeof candidate210);
    candidate210.ls=candidate210.ls_store;
}

static unsigned execute210(spu_context* ctx,unsigned pair,unsigned n,unsigned pitch,unsigned count,int candidate)
{
    _mm_setcsr(SPU_MXCSR_RZFZ|4u);
    gt6_job200_split=candidate ? (n-32u)|GT6_JOB204_SPLIT : 0u;
    /* The prior runtime hook remains in the staged lift. With 0210 on it
     * must see the same booking but never publish the same job twice. */
    u128 before[128];
    memcpy(before,ctx->gpr,sizeof before);
    gt6_pipe210_offer(ctx);
    CHECK210(!memcmp(before,ctx->gpr,sizeof before));
    pipe_test_setup210(ctx);
    const unsigned selected=!spu_xsbh(spu_ceqbi(ctx->gpr[8],0))._u16[0];
    CHECK210(selected==pair);
    gt6_pipe208_offer(ctx);

    const u128 index=ctx->gpr[4], stride=ctx->gpr[5], vertices=ctx->gpr[3];
    const u128 out=spu_a(spu_a(spu_mpyh(stride,index),spu_mpyu(index,stride)),base210());
    const unsigned span=pair ? 2u : 3u;
    const unsigned tail=out._u32[0]+4u*(span+n-count)*pitch;
    if (mode210==STALE_ROWS210) ctx->ls[tail+((n&3u)*4u)]^=1u;
    if (mode210==PADDING210) ctx->ls[tail+16u*(1u+pair)]^=1u;
    if (mode210==STALE_START210) memset(ctx->ls+MATR210,0,64u);
    ctx->gpr[0]=spu_link(0x9A38u);
    ctx->gpr[3]=out;
    ctx->gpr[4]=stride;
    ctx->gpr[5]=vertices;
    ctx->pc=pair ? 0x13598u : 0x13080u;
    ctx->host_depth=2u;
    Entry210 fn=entries210[pair];
    do {
        SPU__TRAMP(ctx)=NULL;
        fn(ctx);
        fn=SPU__TRAMP(ctx);
    } while (fn);
    CHECK210(ctx->pc==0x9A38u && !attached210 && !gt6_job200_split);
    return _mm_getcsr();
}

int main(void)
{
    const char* setting=getenv("GT6_JOB_WIDE_0210");
    const unsigned wide=setting && !strcmp(setting,"1");
    unsigned cases=0,groups=0,selected=0,taken=0,stale=0,late=0,rejected=0;
    spu__rz_mark(1);
    g_spu_ls_watch_n=0;
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
#endif
    gt6_producer_fuse_0209_mode=2;
    for (unsigned pair=0;pair<2u;++pair) {
        expected_pair210=pair;
        for (unsigned n=48u;n<=64u;++n) for (unsigned pad=0;pad<3u;++pad) {
            const unsigned pitch=16u*(1u+pair+pad), count=n/(wide ? 2u : 3u);
            for (mode210=HIT210;mode210<=BAD_MASK210;++mode210) {
                if (!pad && mode210==PADDING210) continue;
                offered210=bytes210=output210=cost210=status210=0u;
                attached210=has_result210=0;
                pipe204_config();
                pipe204_mode=mode210==SHADOW210 ? 2 : 1;
                seed210(pair,n,pitch);
                const unsigned ref=execute210(&reference210,pair,n,pitch,count,0);
                CHECK210(!offered210);
                const unsigned actual=execute210(&candidate210,pair,n,pitch,count,1);
                CHECK210(offered210==1u && cost210==count && ref==actual && !attached210);
                reference210.ls=candidate210.ls=NULL;
                CHECK210(!memcmp(&reference210,&candidate210,sizeof reference210));
                const unsigned expected=mode210==BAD_MASK210 ? 0u : mode210==MISS210 ? 3u :
                    (mode210==STALE_ROWS210 || mode210==STALE_START210) ? 2u : 1u;
                CHECK210(status210==expected);
                ++cases;
                selected+=bytes210!=0u;
                groups+=bytes210 ? count : 0u;
                taken+=status210==1u;
                stale+=status210==2u;
                late+=status210==3u;
                rejected+=mode210==BAD_MASK210;
            }
        }
    }
    CHECK210(owner_direct210>0u && (!wide || (packed_seals210 && pitched_seals210)));
    printf("PIPE0210 WIDE=%u CASES=%u SEALED=%u GROUPS=%u TAKE=%u STALE=%u MISS=%u "
           "REJECT=%u PACKED=%u PITCHED=%u RAW_QWORDS=%llu DIRECT209=%u DIFFS=0\n",
           wide,cases,selected,groups,taken,stale,late,rejected,packed_seals210,pitched_seals210,
           (unsigned long long)rows_saved210,owner_direct210);
    return 0;
}
