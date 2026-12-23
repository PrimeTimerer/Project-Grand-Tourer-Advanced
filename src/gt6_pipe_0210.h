#ifndef GT6_PIPE_0210_H
#define GT6_PIPE_0210_H

/* Included by the pinned producer after its packet and guard declarations. */
_Static_assert(sizeof(gt6_pipe_input204)<=16384u, "img249 input exceeds VSPU slot");
_Static_assert(sizeof(gt6_pipe_output204)<=16384u, "img249 output exceeds VSPU slot");

static SPU_THREAD_LOCAL int pipe210_enabled=-1;

static inline int pipe210_partition(unsigned first,unsigned count)
{
    return count>=24u && count<=32u && first+count<=64u &&
        (first==count || first==count+1u);
}

static uint32_t pipe210_work(const void* data,uint32_t bytes,void* result,uint32_t capacity)
{
    if (bytes<offsetof(gt6_pipe_input204,rows)) return 0;
    const gt6_pipe_input204* input=data;
    if (!pipe210_partition(input->first,input->count)) return 0;
    return pipe204_compute(data,bytes,result,capacity,2);
}

static uint32_t pipe210_seal(const void* ptr,void* data,uint32_t capacity)
{
    const gt6_pipe_owner208* early=ptr;
    const gt6_pipe_owner204* task=&early->task;
    gt6_pipe_input204* input=data;
    if (capacity<sizeof *input || !pipe210_partition(task->first,task->count) ||
        !gt6_img249_body_eligible(task->ctx) ||
        !pipe208_startup_input(early,input)) return 0;
    const unsigned seed=task->ops->span, width=16u*(1u+task->ops->pair);
    const unsigned rows=4u*(seed+task->count);
    const uint8_t* src=task->ctx->ls+task->in+4u*(task->first-seed)*task->pitch;
    uint8_t* dst=(uint8_t*)input->rows;
    input->first=task->first;
    input->count=task->count;
    input->pair=task->ops->pair;
    if (task->pitch==width) memcpy(dst,src,rows*width);
    else for (unsigned i=0;i<rows;++i) {
        uint8_t* to=dst+i*width;
        const uint8_t* from=src+i*task->pitch;
        memcpy(to,from,16u);
        if (width==32u) memcpy(to+16u,from+16u,16u);
    }
    return (uint32_t)offsetof(gt6_pipe_input204,rows)+rows*width;
}

static int pipe210_match(const void* ptr,const void* data,uint32_t bytes)
{
    const gt6_pipe_owner204* task=ptr;
    const gt6_pipe_input204* input=data;
    const unsigned width=16u*(1u+task->ops->pair), seed=task->ops->span, rows=4u*task->count;
    if (bytes!=offsetof(gt6_pipe_input204,rows)+(rows+4u*seed)*width ||
        input->first!=task->first || input->count!=task->count ||
        input->pair!=task->ops->pair || !gt6_img249_body_eligible(task->ctx)) return 0;
    const uint8_t* ls=task->ctx->ls+task->in+4u*task->first*task->pitch;
    const uint8_t* frozen=(const uint8_t*)input->rows+4u*seed*width;
    if (task->pitch==width) return !memcmp(ls,frozen,rows*width);
    __m128i different=_mm_setzero_si128();
    for (unsigned i=0;i<rows;++i) {
        const uint8_t* active=ls+i*task->pitch;
        const uint8_t* sealed=frozen+i*width;
        const __m128i l=_mm_loadu_si128((const __m128i*)active);
        const __m128i r=_mm_loadu_si128((const __m128i*)sealed);
        different=_mm_or_si128(different,_mm_xor_si128(l,r));
        if (width==32u) {
            const __m128i ll=_mm_loadu_si128((const __m128i*)(active+16u));
            const __m128i rr=_mm_loadu_si128((const __m128i*)(sealed+16u));
            different=_mm_or_si128(different,_mm_xor_si128(ll,rr));
        }
    }
    return _mm_testz_si128(different,different);
}

/* The hash-pinned 99D0 hook runs immediately after the original descriptor
 * flags read. Derive the 61D8 arguments from the original operands while
 * leaving every guest register untouched. No intervening block writes LS. */
static inline void gt6_pipe210_offer(spu_context* ctx)
{
    if ((gt6_job200_split & GT6_JOB_SPLIT_MASK)!=GT6_JOB204_SPLIT) return;
    if (pipe210_enabled<0) {
        const char* enabled=getenv("GT6_JOB_WIDE_0210");
        pipe210_enabled=enabled && !strcmp(enabled,"1");
    }
    if (!pipe210_enabled) return;
    pipe204_config();
    if (!pipe204_mode || !gt6_img249_body_0192_on(ctx) ||
        (_mm_getcsr() & ~63u)!=SPU_MXCSR_RZFZ) return;
    const u128* g=ctx->gpr;
    const u128 vertices=spu_ori(g[83],0), index=spu_shlqbyi(g[80],0);
    const u128 stride=spu_ori(g[92],0), matrix=spu_shlqbyi(g[16],0);
    const uint32_t n=vertices._u32[0]/4u, pitch=stride._u32[0], mat=matrix._u32[0];
    if (n<48u || n>64u || (vertices._u32[0] & 3u) || (mat & 15u) || mat>SPU_LS_SIZE-64u) return;
    const u128 flags=spu_andi(spu_rotmi(spu_and(spu_rotqbyi(g[58],14),g[69]),-5),1);
    /* r9 is set to zero on this edge, so only the 6260/6278 pair is reachable. */
    const unsigned pair=!spu_xsbh(spu_ceqbi(flags,0))._u16[0];
    const gt6_pipe_ops204* op=pair ? &pipe204_ops_13790 : &pipe204_ops_13220;
    const u128 base=spu_a(spu_ila(0x21720),spu_sf(spu_ila(0x21F0),spu_link(0x61F0)));
    const u128 start=spu_a(spu_a(spu_mpyh(stride,index),spu_mpyu(index,stride)),base);
    const unsigned out=start._u32[0], width=16u*(1u+pair);
    if (out>=SPU_LS_SIZE || pitch>4096u) return;
    const unsigned in=out+4u*op->span*pitch;
    if (!pipe204_span(pitch,width,n,in,out) ||
        pipe204_code(ctx,out,(vertices._u32[0]-1u)*pitch+width)) return;
    const unsigned count=n/2u;
    const gt6_pipe_owner208 early={{op,ctx,pitch,in,out,n-count,count},
                                  {start,stride,vertices,matrix}};
    (void)gt6_job208_offer(ctx,vertices._u32[0],pair,pipe210_work,pipe210_seal,&early,count);
}
#endif
