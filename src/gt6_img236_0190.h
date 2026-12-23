#ifndef GT6_IMG236_0190_H
#define GT6_IMG236_0190_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"

#ifdef __cplusplus
extern "C" {
#endif
#if defined(_MSC_VER)
__declspec(selectany) void (*g_gt6_perf190_25a00_cb)(
    int admitted, uint32_t reject_reason, uint32_t prefix_iters, uint32_t bytes_copied) = 0;
#else
__attribute__((weak)) void (*g_gt6_perf190_25a00_cb)(
    int admitted, uint32_t reject_reason, uint32_t prefix_iters, uint32_t bytes_copied) = 0;
#endif
#ifdef __cplusplus
}
#endif

#if defined(__AVX2__) && defined(__FMA__) && !defined(SPU_SCALAR_HELPERS)
static int g_gt6_img236_copy_0190 = -1;

static inline void gt6_img236_perf190_note(
    int admitted, uint32_t reject_reason, uint32_t prefix_iters, uint32_t bytes_copied)
{
    void (*const cb)(int, uint32_t, uint32_t, uint32_t) =
        __atomic_load_n(&g_gt6_perf190_25a00_cb, __ATOMIC_RELAXED);
    if (__builtin_expect(cb != 0, 0))
        cb(admitted, reject_reason, prefix_iters, bytes_copied);
}

static inline int gt6_img236_copy_enabled190(void)
{
    int active = __atomic_load_n(&g_gt6_img236_copy_0190, __ATOMIC_RELAXED);
    if (__builtin_expect(active < 0, 0)) {
        const char* value = getenv("GT6_IMG236_COPY_0190");
        active = !(value && value[0] == '0' && value[1] == '\0');
        __atomic_store_n(&g_gt6_img236_copy_0190, active, __ATOMIC_RELAXED);
    }
    return active;
}

/* Bounds below are exclusive. Code pages and SPU quadwords have compatible
 * alignment, so checking the logical interval also covers the RMW envelope. */
static inline int gt6_img236_code190(const spu_context* ctx, uint32_t start, uint32_t end)
{
    const uint32_t last = (end - 1u) >> SPU_CODE_PAGE_SHIFT;
    for (uint32_t page = start >> SPU_CODE_PAGE_SHIFT; page <= last; ++page)
        if (ctx->resident_code_pages[page >> 6] & (UINT64_C(1) << (page & 63u)))
            return 1;
    return 0;
}

/* The lifted 25A00 loop consumes one preferred word per rotated quadword.
 * CWD inserts that word into the destination quadword and preserves its
 * neighbors. At this label only 52/53/55 change across loop iterations.
 * Execute the last iteration in the lifted body to materialize all its
 * scratch GPRs and the original exit state. */
static inline uint32_t gt6_img236_prefix190(spu_context* ctx, u128* dst, u128* src,
    u128* index, u128 limit, u128 header)
{
    const uint32_t count = limit._u32[0] - index->_u32[0];
    if (count <= 1u || count > SPU_LS_SIZE / 132u || !gt6_img236_copy_enabled190()) {
        gt6_img236_perf190_note(0, 1u, 0u, 0u);
        return 0;
    }
    if (g_spu_ls_watch_n != 0) {
        gt6_img236_perf190_note(0, 2u, 0u, 0u);
        return 0;
    }
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    if (g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0) {
        gt6_img236_perf190_note(0, 2u, 0u, 0u);
        return 0;
    }
#endif
    const uint32_t d = dst->_u32[0], s = src->_u32[0];
    if (((d | s) & 3u) || d > SPU_LS_SIZE - count * 132u ||
        s > SPU_LS_SIZE - count * 128u) {
        gt6_img236_perf190_note(0, 3u, 0u, 0u);
        return 0;
    }
    const uint32_t de = d + count * 132u, se = s + count * 128u;
    /* Require disjoint quadword envelopes across the entire loop. */
    if (((de + 15u) & ~15u) > (s & ~15u) && ((se + 15u) & ~15u) > (d & ~15u)) {
        gt6_img236_perf190_note(0, 4u, 0u, 0u);
        return 0;
    }
    if (gt6_img236_code190(ctx, d, de) || gt6_img236_code190(ctx, s, se)) {
        gt6_img236_perf190_note(0, 5u, 0u, 0u);
        return 0;
    }

    const uint32_t prefix = count - 1u;
    const uint32_t be_header = SPU_BSWAP32(header._u32[0]);
    uint8_t* out = ctx->ls + d;
    const uint8_t* in = ctx->ls + s;
    for (uint32_t i = 0; i < prefix; ++i, out += 132u, in += 128u) {
        memcpy(out, &be_header, sizeof be_header);
        memcpy(out + 4u, in, 128u);
    }
    for (unsigned lane = 0; lane < 4u; ++lane) {
        dst->_u32[lane] += prefix * 132u;
        src->_u32[lane] += prefix * 128u;
        index->_u32[lane] += prefix;
    }
    gt6_img236_perf190_note(1, 0u, prefix, prefix * 132u);
    return prefix;
}
#endif
#endif
