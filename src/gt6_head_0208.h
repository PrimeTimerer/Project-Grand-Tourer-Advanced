#pragma once
#include "gt6_publish_0207.h"
#include "gt6_request_0206.h"
#include "gt6_post_0208.h"

// Read once at process startup. The normal model path has no trace counters,
// clock calls, function-local initialization guards or TLS receipt lookup.
static const unsigned gt6_head_mode208=[] {
#if defined(PPU_NO_INLINE_LOADS)
    return 0u;
#else
    const auto off=[](const char* v) { return v && std::strcmp(v,"1"); };
    const auto on=[](const char* v) { return v && !std::strcmp(v,"1"); };
    if (off(std::getenv("GT6_REQ_HEAD_0208")) || off(std::getenv("GT6_REQ_WALK_0207")) ||
        !gt6_req_enabled203()) return 0u;
    return on(std::getenv("GT6_REQ_STATS_0203")) || on(std::getenv("GT6_REQ_TRACE_0206")) ? 2u : 1u;
#endif
}();

template<bool Trace> struct gt6_audit208 {
    explicit gt6_audit208(ppu_context*) {}
    void before() const {}
    void commit(uint64_t,uint32_t) const {}
    void ready_begin() const {}
    void ready_return() const {}
    void ready_skip() const {}
};
template<> struct gt6_audit208<true> : gt6_request206::Queue {
    gt6_post208::Token key{};
    uint64_t enter=0,last=0;
    explicit gt6_audit208(ppu_context* ctx) : Queue(ctx->lr)
    {
        if (active && gt6_post208::active()) {
            key=gt6_post208::take(ctx,static_cast<uint32_t>(ctx->gpr[4]));
            enter=start;
        }
    }
    void before() { if (key.serial) last=gt6_request206::stamp(); }
    void commit(uint64_t retries,uint32_t advanced)
    {
        Queue::commit(retries);
        if (key.serial) gt6_post208::put(key,enter,last,start,advanced,retries);
    }
};

#ifdef OBSERVE203
static thread_local unsigned free208,occupied208;
#endif
// Caller 008EB19C always passes index zero. Retain an exact generic fallback
// for nonzero indices. A failed SC retries the guest load at the SAME EA.
static inline __attribute__((always_inline))
int gt6_first208(ppu_context* ctx,const ppu_mm& mm,uint64_t& scans)
{
#if defined(PPU_NO_INLINE_LOADS)
    (void)ctx; (void)mm; (void)scans;
    return GT6_REQ_OLD203;
#else
    const uint32_t head=static_cast<uint32_t>(ctx->gpr[10]);
    if (__builtin_expect(!mm.vb || (head&3u) || head==mm.poll || !vm_mm_ok(&mm,head,4u),0))
        return GT6_REQ_OLD203;
    const uint32_t ea=vm_read32_mm(&mm,head);
    if (__builtin_expect((ea&7u) || !vm_mm_ok(&mm,ea,8u),0)) {
        ctx->gpr[9]=ea;
        ctx->gpr[5]=1u;
        ctx->gpr[0]=ea;
        return GT6_REQ_READ203;
    }
    const uint64_t word=vm_read64_mm(&mm,ea);
    if (!word) {
#ifdef OBSERVE203
        ++free208;
#endif
        ctx->gpr[9]=ea;
        ctx->gpr[5]=1u;
        ctx->gpr[0]=0;
        ctx->reserve_addr=ea;
        ctx->reserve_value=0;
        ctx->cr=(ctx->cr&~15u)|2u|(ctx->xer>>31);
        return GT6_REQ_CLAIM203;
    }
#ifdef OBSERVE203
    ++occupied208;
#endif
    // The first probe has already consumed the head load. Begin the next
    // probe at +8, reloading the head once per slot even if the base moves.
    return gt6_publish_walk207(ctx,mm,scans,head,0,8u,ea,word);
#endif
}
