#ifndef GT6_IMG224_SCOPE_0200_H
#define GT6_IMG224_SCOPE_0200_H
/* Hooks in the exact, hash-verified img224 translation only. The start
 * denotes host observation at guest entry, not a PPU queue timestamp.
 * No extra LS reads and no effect on guest channel, tag or PC state. */
#include "ps3recomp/include/gcm_producer_0192.h"
#ifdef _WIN32
#include <windows.h>
#endif

static inline uint64_t gt6_img224_tick200(void)
{
#ifdef _WIN32
    LARGE_INTEGER now;
    if (QueryPerformanceCounter(&now)) return (uint64_t)now.QuadPart;
#endif
    return 0;
}

static inline int gt6_img224_active200(void)
{
    return __builtin_expect(__atomic_load_n(&gcm_img224_enabled200, __ATOMIC_ACQUIRE) != 0, 0);
}

static inline void gt6_img224_begin200(const spu_context* ctx)
{
    if (!gt6_img224_active200()) return;
    static uint64_t serial;
    gcm_live224_200* t = &gcm_live224;
    memset(t, 0, sizeof *t);
    const uint32_t job = ctx->gpr[3]._u32[0];
    if (ctx->irq_frame || !ctx->ls || !job || (job & 15u) || job > 0x3ffd0u ||
        ctx->resident_ovl || (uint32_t)ctx->image_id != 0x15b62b86u) return;
    t->span.entry = gt6_img224_tick200();
    if (!t->span.entry) return;
    t->span.id = __atomic_add_fetch(&serial, 1u, __ATOMIC_RELAXED);
    t->context = (uintptr_t)ctx;
    t->ls = (uintptr_t)ctx->ls;
    t->spu = ctx->spu_id;
    t->image = (uint32_t)ctx->image_id;
    t->depth = (uint32_t)ctx->host_depth;
    t->stack = ctx->gpr[1]._u32[0];
    t->job = job;
}

static inline int gt6_img224_live200(const spu_context* ctx)
{
    gcm_live224_200* t = &gcm_live224;
    if (!t->span.id) return 0;
    if ((uintptr_t)ctx != t->context || (uintptr_t)ctx->ls != t->ls || ctx->irq_frame ||
        t->spu != ctx->spu_id || t->image != (uint32_t)ctx->image_id ||
        ctx->resident_ovl || (uint32_t)ctx->host_depth < t->depth) {
        t->span.id = 0;
        t->armed = 0;
        return 0;
    }
    return 1;
}

static inline void gt6_img224_args200(const spu_context* ctx)
{
    if (!gt6_img224_active200() || !gt6_img224_live200(ctx)) return;
    gcm_live224_200* t = &gcm_live224;
    const uint32_t descriptor = ctx->gpr[2]._u32[0];
    if (t->span.args || !descriptor || (descriptor & 15u) || descriptor > 0x3ffe0u ||
        t->depth != (uint32_t)ctx->host_depth || t->stack - 96u != ctx->gpr[1]._u32[0]) {
        t->span.id = 0;
        return;
    }
    t->span.descriptor = descriptor;
    t->span.args = gt6_img224_tick200();
    if (t->span.args < t->span.entry) t->span.id = 0;
}

static inline void gt6_img224_request200(const spu_context* ctx, uint32_t caller)
{
    if (!gt6_img224_active200() || !gt6_img224_live200(ctx)) return;
    gcm_live224_200* t = &gcm_live224;
    if (!t->span.args || t->pending || t->caller ||
        (caller != 0x6488u && caller != 0x69c8u)) {
        t->span.id = 0;
        return;
    }
    t->caller = caller;
    t->span.index = ctx->gpr[103]._u32[0];
    t->span.limit = ctx->gpr[108]._u32[0];
}

static inline void gt6_img224_issue200(const spu_context* ctx)
{
    if (!gt6_img224_active200() || !gt6_img224_live200(ctx)) return;
    gcm_live224_200* t = &gcm_live224;
    t->armed = 0;
    const uint32_t lr = ctx->gpr[0]._u32[0] & 0x3fffcu;
    const uint32_t cmd = ctx->gpr[7]._u32[0] & 0xffffu;
    if (lr != 0x45e0u && lr != 0x6ea8u) return;
    if (ctx->pc != 0x7624u || !t->span.args || t->pending || ctx->mfc_eah ||
        !ctx->mfc_eal || (ctx->mfc_eal & 3u) || ctx->mfc_size != 4u ||
        ctx->mfc_tag >= 32u || ctx->mfc_lsa > 0x3fffcu || (ctx->mfc_lsa & 3u)) {
        t->span.id = 0;
        return;
    }
    t->tag = ctx->mfc_tag;
    t->lsa = ctx->mfc_lsa;
    t->ea = ctx->mfc_eal;
    if (lr == 0x45e0u && cmd == 0x40u && t->caller) {
        t->span.last = gt6_img224_tick200();
        if (!t->span.first) t->span.first = t->span.last;
        if (t->span.last < t->span.args || t->span.last < t->span.observed) {
            t->span.id = 0;
            return;
        }
        t->pending = 1;
    } else if (lr == 0x6ea8u && cmd == 0x22u && !t->caller) {
        t->armed = 1;
    } else t->span.id = 0;
}

static inline void gt6_img224_sent200(const spu_context* ctx)
{
    (void)ctx;
    if (gt6_img224_active200()) gcm_live224.armed = 0;
}

static inline void gt6_img224_observed200(const spu_context* ctx)
{
    if (!gt6_img224_active200() || !gt6_img224_live200(ctx)) return;
    gcm_live224_200* t = &gcm_live224;
    if (!t->pending) return;
    const uint64_t now = gt6_img224_tick200();
    if (ctx->pc != 0x7630u || (ctx->gpr[0]._u32[0] & 0x3fffcu) != 0x45e0u ||
        !(ctx->gpr[3]._u32[0] & (1u << t->tag)) || now < t->span.last ||
        t->span.gets == UINT32_MAX) {
        t->span.id = 0;
        return;
    }
    const uint64_t dt = now - t->span.last;
    t->span.observed = now;
    if (dt > t->span.longest) t->span.longest = dt;
    t->span.get_ticks += dt;
    /* Bounded offsets, relative to this invocation. Never truncate a
     * counter or publish an incomplete history as complete. */
    if (t->span.gets >= GCM_GET_LIMIT200 || now - t->span.entry > UINT32_MAX)
        t->dropped = 1;
    else if (!t->dropped) {
        gcm_get200* interval = gcm_reads200 + t->span.gets;
        interval->begin = (uint32_t)(t->span.last - t->span.entry);
        interval->end = (uint32_t)(now - t->span.entry);
    }
    ++t->span.gets;
    t->span.final_gets += t->caller == 0x69c8u;
    t->caller = t->pending = 0;
}

static inline void gt6_img224_end200(const spu_context* ctx)
{
    (void)ctx;
    if (gt6_img224_active200()) {
        gcm_live224.armed = 0;
        gcm_live224.span.id = 0;
    }
}
#endif
