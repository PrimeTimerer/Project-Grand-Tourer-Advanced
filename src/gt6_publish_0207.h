#pragma once

#include "gt6_request_0203.h"

// Only reached after the pinned queue prologue and lwsync. Keep the head
// read before *every* probe. No cached index: the SPU can free an earlier
// slot or move the list between two loads.
// Model submissions restart at slot zero (008EB160). The aggregate
// producer (00C2B474) carries its next slot across calls. Retain the
// original first probe there by default: the empty-head case costs more
// with the walk. Explicit 1 covers both pinned callers, 0 disables both.
static inline bool gt6_publish_on207(uint64_t lr)
{
    static const unsigned enabled=[] {
        const char* value=getenv("GT6_REQ_WALK_0207");
        if (!gt6_req_enabled203()) return 0u;
        return !value ? 1u : !strcmp(value,"1") ? 2u : 0u;
    }();
    return (lr==0x008EB19Cu && enabled) || (lr==0x00C2B498u && enabled==2u);
}

#if !defined(PPU_NO_INLINE_LOADS)
// Shared continuation: start describes guest r11 at entry. An already read
// slot is carried in prior_ea/previous, never fetched twice. Keep all loop
// state local until the exact slow-read or store-conditional edge.
static inline __attribute__((always_inline))
int gt6_publish_walk207(ppu_context* ctx,const ppu_mm& mm,uint64_t& scans,
    uint32_t head,uint64_t start,uint64_t offset,uint32_t prior_ea,uint64_t previous)
{
    for (;;) {
        const uint32_t base=vm_read32_mm(&mm,head);
        const uint32_t ea=static_cast<uint32_t>(offset+base);
        if (__builtin_expect((ea&7u) || !vm_mm_ok(&mm,ea,8u),0)) {
            // Head read already issued. Reconstruct the state at B329CC,
            // including the previous reservation seen by a slow-load hook.
            ctx->gpr[0]=offset+base;
            ctx->gpr[9]=ea;
            ctx->gpr[11]=offset;
            ctx->gpr[5]+=1u+((offset-start)>>3);
            if (offset!=start) {
                ctx->reserve_addr=prior_ea;
                ctx->reserve_value=previous;
                ctx->cr=(ctx->cr&~15u)|((previous>>63)?8u:4u)|(ctx->xer>>31);
            }
            return GT6_REQ_READ203;
        }
        const uint64_t word=vm_read64_mm(&mm,ea);
        if (!word) {
            // Only the free slot can reach the guest store-conditional.
            // Preserve its full state and use the original CAS/retry code.
            ctx->gpr[9]=ea;
            ctx->gpr[11]=offset;
            ctx->gpr[5]+=1u+((offset-start)>>3);
            ctx->gpr[0]=0;
            ctx->reserve_addr=ea;
            ctx->reserve_value=0;
            ctx->cr=(ctx->cr&~15u)|2u|(ctx->xer>>31);
            scans+=(offset!=start);
            return GT6_REQ_CLAIM203;
        }
        prior_ea=ea;
        previous=word;
        offset+=8u;
    }
}
#endif

static inline __attribute__((always_inline))
int gt6_publish_probe207(ppu_context* ctx,const ppu_mm& mm,uint64_t& scans)
{
#if defined(PPU_NO_INLINE_LOADS)
    (void)ctx; (void)mm; (void)scans;
    return GT6_REQ_OLD203;
#else
    const uint32_t head=static_cast<uint32_t>(ctx->gpr[10]);
    if (!gt6_publish_on207(ctx->lr) || !mm.vb || (head&3u) || head==mm.poll ||
        !vm_mm_ok(&mm,head,4u))
        return GT6_REQ_OLD203;

    const uint64_t start=ctx->gpr[11];
    return gt6_publish_walk207(ctx,mm,scans,head,start,start,0,0);
#endif
}
