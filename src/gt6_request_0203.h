#ifndef GT6_REQUEST_0203_H
#define GT6_REQUEST_0203_H

/* Private to the SHA-pinned job-list insertion loop. The original code has
 * already loaded a nonempty slot. Scan following candidates with register
 * locals, materializing guest state once on the edge back to the lift.
 * The head can move after ANY probe, including after a failed stdcx. */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

enum { GT6_REQ_OLD203, GT6_REQ_READ203, GT6_REQ_CLAIM203 };

/* Count completed requests by caller. A retry can read the same slot twice
 * so the returned index delta is NOT the number of slot reads. Keep the
 * optional accounting behind the existing ready-count notification. */
struct alignas(64) gt6_req_totals203 {
    uint64_t depth[4], reads, retries, scans;
};
static gt6_req_totals203 gt6_req_stats203[2]{};
static void gt6_req_dump203()
{
    for (unsigned i=0; i<2u; ++i) {
        const auto& t=gt6_req_stats203[i];
        const auto get=[](const uint64_t* v) { return __atomic_load_n(v,__ATOMIC_RELAXED); };
        if (get(&t.reads)) fprintf(stderr,
            "[req203] caller=%s first=%llu d1_3=%llu d4_15=%llu d16plus=%llu "
            "slot_reads=%llu cas_retries=%llu fast_scans=%llu\n",
            i ? "00C2B498" : "008EB19C",get(t.depth),get(t.depth+1),get(t.depth+2),
            get(t.depth+3),get(&t.reads),get(&t.retries),get(&t.scans));
    }
}

static inline void gt6_req_note203(uint64_t lr, uint32_t advanced, uint64_t retries,
                                    uint64_t scans)
{
    static const bool report=[] {
        const char* s=getenv("GT6_REQ_STATS_0203");
        return s && !strcmp(s,"1") && !atexit(gt6_req_dump203);
    }();
    if (!report || (lr!=0x008EB19Cu && lr!=0x00C2B498u)) return;
    auto& t=gt6_req_stats203[lr==0x00C2B498u];
    const unsigned bin=advanced<=1u ? 0u : advanced<=4u ? 1u : advanced<=16u ? 2u : 3u;
    __atomic_fetch_add(t.depth+bin,1u,__ATOMIC_RELAXED);
    __atomic_fetch_add(&t.reads,advanced+retries,__ATOMIC_RELAXED);
    if (retries) __atomic_fetch_add(&t.retries,retries,__ATOMIC_RELAXED);
    if (scans) __atomic_fetch_add(&t.scans,scans,__ATOMIC_RELAXED);
}

static inline int gt6_req_enabled203()
{
    static const bool enabled = [] {
        const char* s = getenv("GT6_REQ_SCAN_0203");
        return !s || strcmp(s, "0") != 0;
    }();
    return enabled;
}

static inline int gt6_req_scan203(ppu_context* ctx, const ppu_mm& mm)
{
#if defined(PPU_NO_INLINE_LOADS)
    (void)ctx; (void)mm;
    return GT6_REQ_OLD203;
#else
    const uint32_t head = (uint32_t)ctx->gpr[10];
    if (!mm.vb || (head & 3u) || !vm_mm_ok(&mm, head, 4u) || head == mm.poll ||
        (ctx->lr != 0x008EB19Cu && ctx->lr != 0x00C2B498u) ||
        !gt6_req_enabled203()) return GT6_REQ_OLD203;

    uint64_t offset = ctx->gpr[11];
    uint64_t count = ctx->gpr[5];
    uint64_t last_word = ctx->reserve_value;
    uint32_t last_address = (uint32_t)ctx->reserve_addr;
    for (;;) {
        offset += 8u;
        const uint32_t base = vm_read32_mm(&mm, head);
        ++count;
        const uint64_t sum = offset + base;
        const uint32_t ea = (uint32_t)sum;
        if ((ea & 7u) || !vm_mm_ok(&mm, ea, 8u)) {
            /* The head read has already happened. Resume just BEFORE the
             * original slot load. Preserve the previous reservation and CR
             * even for a mapped-IO callback that inspects this context. */
            ctx->gpr[11] = offset;
            ctx->gpr[5] = count;
            ctx->gpr[0] = sum;
            ctx->gpr[9] = ea;
            ctx->reserve_addr = last_address;
            ctx->reserve_value = last_word;
            ctx->cr = (ctx->cr & ~15u) | ((last_word >> 63) ? 8u : 4u) | (ctx->xer >> 31);
            return GT6_REQ_READ203;
        }
        const uint64_t word = vm_read64_mm(&mm, ea);
        if (!word) {
            ctx->gpr[11] = offset;
            ctx->gpr[5] = count;
            ctx->gpr[0] = 0;
            ctx->gpr[9] = ea;
            ctx->reserve_addr = ea;
            ctx->reserve_value = 0;
            ctx->cr = (ctx->cr & ~15u) | 2u | (ctx->xer >> 31);
            return GT6_REQ_CLAIM203;
        }
        last_address = ea;
        last_word = word;
    }
#endif
}
#endif
