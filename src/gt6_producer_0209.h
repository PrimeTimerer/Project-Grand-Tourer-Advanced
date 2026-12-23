#ifndef GT6_PRODUCER_0209_H
#define GT6_PRODUCER_0209_H

#include "gt6_pipeline_0204.h"

#if GT6_PIPE204_ACTIVE
enum {
    PRODUCER209_ORIGINAL, PRODUCER209_TAIL, PRODUCER209_TRAMP_MID,
    PRODUCER209_TRAMP_LOOP, PRODUCER209_DIRECT_LOOP
};
static SPU_THREAD_LOCAL int gt6_producer_fuse_0209_mode = -1;

static inline unsigned gt6_producer_groups209(spu_context* ctx,unsigned pair,unsigned pc)
{
    if (__builtin_expect(gt6_producer_fuse_0209_mode < 0,0)) {
        const char* setting=getenv("GT6_PRODUCER_FUSE_0209");
        /* The two-row variant increases pressure on the vector register
         * file. Keep it independent and opt-in even when fusion is on. */
        const char* both=getenv("GT6_PRODUCER_PAIR_0209");
        gt6_producer_fuse_0209_mode=(setting && !strcmp(setting,"0")) ? 0 :
            (both && !strcmp(both,"1")) ? 2 : 1;
    }
    if ((unsigned)gt6_producer_fuse_0209_mode<=pair || gt6_job200_split ||
        ctx->pc!=pc || !gt6_img249_body_0192_on(ctx) || g_spu_fix_count ||
        (_mm_getcsr() & ~63u)!=SPU_MXCSR_RZFZ) return 0;
    pipe204_config();
    const unsigned n=ctx->gpr[5]._u32[0]>>2;
    if (!pipe204_local || n<16u || n>64u) return 0;
    const unsigned pitch=ctx->gpr[4]._u32[0], out=ctx->gpr[3]._u32[0];
    const unsigned width=16u*(1u+pair);
    if (pitch>4096u || out>=SPU_LS_SIZE) return 0;
    const unsigned in=out+4u*(pair ? 2u : 3u)*pitch;
    if (!pipe204_span(pitch,width,n,in,out)) return 0;
    return n;
}

/* Pinned skipped targets are nonzero LS addresses. Evaluate the same
 * conditions as SPU_DIRECT after publishing its PC. The generated cold
 * exit flushes that boundary's register writes and installs its original
 * trampoline, without rechecking a decision that has already been made. */
static inline int gt6_producer_direct209(spu_context* ctx,uint32_t pc)
{
    ctx->pc=pc;
    return g_spu_direct>0 && ctx->steps && !g_spu_stack_reset_hint[(pc>>2)&1023u] &&
        !(ctx->int_enable && (ctx->event_status & ctx->event_mask));
}
#endif
#endif
