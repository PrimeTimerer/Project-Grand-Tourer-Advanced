#pragma once
// Only the verified 008EB3F4 -> 00C2E574 model producer. Preserve the
// callee snapshot, reservation and each observable 32-bit store attempt.
#include "gt6_request_0206.h"
namespace gt6_request206 {
inline bool use_counter()
{
    static const bool value=[] {
        char mode[2]{};
        const DWORD n=GetEnvironmentVariableA("GT6_REQ_COUNTER_0206",mode,2);
        return n==0 || (n==1 && mode[0]=='1');
    }();
    return value;
}

static inline __attribute__((always_inline)) void increment(ppu_context* ctx, Model& trace)
{
    PPU_MM_SNAP
    ctx->gpr[9]=0x017c15e0u;
    ctx->gpr[0]=vm_read32(ctx->gpr[9]+0x24u);
    const uint32_t overflow=uint32_t((ctx->xer>>31)&1u);
    const int32_t active=static_cast<int32_t>(ctx->gpr[0]);
    ctx->cr=(ctx->cr&~15u)|(active<0 ? 8u : active ? 4u : 2u)|overflow;
    if (!active) {
        if (trace.active) count(counter_disabled);
        return;
    }
    ctx->gpr[11]=vm_read32(ctx->gpr[9]+0x1cu);
    uint64_t retries=0;
    for (;;) {
        const uint64_t ea=ctx->gpr[11];
        const uint32_t word=vm_read32(ea);
        ctx->reserve_addr=static_cast<uint32_t>(ea);
        ctx->reserve_value=word;
        ctx->gpr[9]=uint64_t(word)+1u;
        const bool ok=ppu_stwcx32(ea,word,word+1u)!=0;
        ctx->reserve_addr=0;
        const uint32_t so=uint32_t((ctx->xer>>31)&1u);
        ctx->gpr[9]=ok ? 0x20000000u : 0u;
        ctx->cr=(ctx->cr&0x0ffffff0u)|(((ok ? 2u : 0u)|so)<<28)|(ok ? 4u : 2u)|so;
        if (ok) break;
        ++retries;
    }
    if (trace.active) {
        count(counter_applied);
        if (retries) totals[counter_applied].retries.fetch_add(retries,std::memory_order_relaxed);
    }
}
}
