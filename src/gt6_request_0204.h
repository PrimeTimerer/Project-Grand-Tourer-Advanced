#ifndef GT6_REQUEST_0204_H
#define GT6_REQUEST_0204_H
#include <stdlib.h>
#include <string.h>

static inline int gt6_req_ready_enabled204()
{
    static const bool enabled=[] {
        const char* setting=getenv("GT6_REQ_READY_0204");
        return setting && !strcmp(setting,"1");
    }();
    return enabled;
}

/* Only the pinned B32A0C call uses this form. Take the callee's memory
 * snapshot here and retain the original context at each read and SC.
 * The caller still sets LR and drains exactly once, in both modes. */
static inline __attribute__((always_inline)) void gt6_req_ready204(ppu_context* ctx)
{
    PPU_MM_SNAP
    ctx->gpr[4]=(uint32_t)ctx->gpr[4]<<4;
    ctx->gpr[0]=vm_read32(ctx->gpr[3]);
    ctx->gpr[11]=(uint32_t)ctx->gpr[5]<<16;
    ctx->gpr[4]=(uint32_t)(ctx->gpr[4]+ctx->gpr[0]+0x40u);

    for (;;) {
        const uint64_t ea=ctx->gpr[4];
        const uint32_t word=vm_read32(ea);
        ctx->gpr[0]=word;
        ctx->reserve_addr=(uint32_t)ea;
        ctx->reserve_value=word;
        const uint32_t previous=word>>16;
        const uint32_t requested=(uint32_t)ctx->gpr[5];
        ctx->gpr[3]=previous;
        ctx->gpr[9]=word&0xffffu;
        ctx->cr=(ctx->cr&~15u)|(previous<requested ? 8u : previous>requested ? 4u : 2u)|(ctx->xer>>31);
        ctx->gpr[0]=ctx->gpr[11]|ctx->gpr[9];
        if (previous>=requested) return;

        const uint64_t addr=ctx->gpr[4];
        const bool stored=ctx->reserve_addr==(uint32_t)addr &&
            ppu_stwcx32(addr,(uint32_t)ctx->reserve_value,(uint32_t)ctx->gpr[0]);
        const uint32_t so=ctx->xer>>31;
        ctx->cr=(ctx->cr&~0xf000000fu)|((so|(stored ? 2u : 0u))<<28)|(stored ? 4u : 2u)|so;
        ctx->reserve_addr=0;
        ctx->gpr[0]=stored ? 0x20000000u : 0u;
        if (stored) {
            ctx->gpr[3]&=0xffffu;
            return;
        }
    }
}
#endif
