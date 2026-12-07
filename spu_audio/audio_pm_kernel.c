/* SGX JobChain's yield API is LS 0x838, an interior continuation of the
 * primary kernel's function at 0x820. Entering 0x820 again would call the
 * policy before performing the requested yield. Preserve exactly the lifted
 * 0x838 suffix and reuse the original kernel's remaining functions. */
#include "spu_helpers.h"

extern void spu_begin_image(int image_id);
extern void spu_register_function(uint32_t lsa, void (*fn)(spu_context*));
extern void spu_register_stack_reset_entry(uint32_t lsa, int image_id);

extern void spu_055d662ecafc95ebdcf34c886d98878fd2ab32d7e12447c590596f14423d6985_spu_func_00000290(spu_context*);
extern void spu_055d662ecafc95ebdcf34c886d98878fd2ab32d7e12447c590596f14423d6985_spu_func_000006E8(spu_context*);
extern void spu_055d662ecafc95ebdcf34c886d98878fd2ab32d7e12447c590596f14423d6985_spu_func_00000848(spu_context*);

static void gt6_audio_pm_kernel_yield_838(spu_context* ctx)
{
    /* 0838: ila r1,0x3FFD0; 083C: fsmbi r3,0. This replaces the
     * caller's guest stack, so the registered entry discards its host drains. */
    ctx->gpr[1] = spu_ila(0x3FFD0);
    ctx->gpr[3] = spu_fsmbi(0x0);
    ctx->gpr[0] = spu_link(0x844);
    {
        int32_t saved_image = (int32_t)ctx->image_id;
        ++ctx->host_depth;
        spu_055d662ecafc95ebdcf34c886d98878fd2ab32d7e12447c590596f14423d6985_spu_func_00000290(ctx);
        spu_drain_call(ctx, 0x844);
        --ctx->host_depth;
        spu_img_restore(ctx, saved_image);
    }
    ctx->gpr[0] = spu_link(0x848);
    {
        int32_t saved_image = (int32_t)ctx->image_id;
        ++ctx->host_depth;
        spu_055d662ecafc95ebdcf34c886d98878fd2ab32d7e12447c590596f14423d6985_spu_func_000006E8(ctx);
        spu_drain_call(ctx, 0x848);
        --ctx->host_depth;
        spu_img_restore(ctx, saved_image);
    }
    SPU_DIRECT(ctx, 0x848,
        spu_055d662ecafc95ebdcf34c886d98878fd2ab32d7e12447c590596f14423d6985_spu_func_00000848);
}

/* Called only after the optional SGX policy's verified registration succeeds.
 * The runtime matches both address and the resolved primary-image function
 * before resetting; ordinary policy returns at 0x465C/0x4678 retain their
 * matched host call frames. This is LLE execution (policy_mode remains zero). */
void gt6_audio_pm_register_kernel_yield(void)
{
    const int primary_image = 274060898; /* 0x1055D662 */
    spu_begin_image(primary_image);
    spu_register_function(0x838, gt6_audio_pm_kernel_yield_838);
    spu_begin_image(0);
    spu_register_stack_reset_entry(0x838, primary_image);
}
