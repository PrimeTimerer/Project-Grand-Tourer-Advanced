#ifndef GT6_IMG224_0195_H
#define GT6_IMG224_0195_H

#include <stdlib.h>
#include "spu_context.h"

#ifdef SPU_DIRECT_TAILCALLS
static inline int gt6_dma_args_0195_on(int* mode, const char* name)
{
    if (*mode < 0) {
        const char* e = getenv(name);
        *mode = !(e && e[0] == '0' && !e[1]);
    }
    return *mode;
}

/* Opt in only. The reduced dispatch count has mixed measured CPU cost. */
static inline int gt6_img224_tag_on200(int* mode, const char* name)
{
    if (*mode < 0) {
        const char* e = getenv(name);
        *mode = e && e[0] == '1' && !e[1];
    }
    return *mode;
}

/* Preserve SPU_DIRECT's PC publication, checks and trampoline. The ordinary
 * success path continues in the inlined lifted block. */
#define GT6_IMG224_NEXT0195(ctx, PC, FN) do {                                 \
        const uint32_t _dpc = (uint32_t)(PC);                                 \
        (ctx)->pc = _dpc;                                                     \
        if (!(__builtin_expect(g_spu_direct > 0, 1) && (_dpc & SPU_LS_MASK) && \
              (ctx)->steps && !g_spu_stack_reset_hint[(_dpc >> 2) & 1023u] &&   \
              !((ctx)->int_enable && ((ctx)->event_status & (ctx)->event_mask)))) { \
            SPU__TRAMP(ctx) = FN;                                             \
            return;                                                           \
        }                                                                     \
    } while (0)
#endif
#endif
