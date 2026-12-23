#ifndef GT6_JOB_0189_H
#define GT6_JOB_0189_H
#include "gt6_wave2_0186.h"
#include "gt6_batch_0204.h"
struct spu_context;
#ifdef __cplusplus
extern "C" {
#endif

/* img249 invocation, eligible batch, and normal return in the staged lift.
 * No LS pointer crosses the executor boundary. */
void gt6_job189_enter(struct spu_context* ctx);
void gt6_job189_select(struct spu_context* ctx);
#ifdef SPU_THREAD_LOCAL
/* Low bits are groups left at the one callback. 0203 needs eight groups
 * of four complete vertices before the owner can publish its snapshot. */
extern SPU_THREAD_LOCAL uint32_t gt6_job200_split;
enum { GT6_JOB200_GROUPS = 32, GT6_JOB201_GROUPS = 16, GT6_JOB201_SPLIT = 0x100u,
       GT6_JOB203_GROUPS = 8, GT6_JOB203_SPLIT = 0x200u,
       GT6_JOB204_SPLIT = 0x400u, GT6_JOB_SPLIT_MASK = 0x700u };
static inline uint32_t gt6_job_split_done(uint32_t plan)
{
    if (plan & GT6_JOB203_SPLIT) return GT6_JOB203_GROUPS;
    return (plan & GT6_JOB201_SPLIT) ? GT6_JOB201_GROUPS : GT6_JOB200_GROUPS;
}
static inline uint32_t gt6_job_split_at(uint32_t groups)
{
    const uint32_t plan = gt6_job200_split;
    const uint32_t stop = plan & ~(uint32_t)GT6_JOB_SPLIT_MASK;
    const uint32_t flags = plan & GT6_JOB_SPLIT_MASK;
    if (flags & (flags - 1u)) return 0;
    return stop && groups == stop + gt6_job_split_done(plan) ? stop : 0u;
}
void gt6_job200_ready(struct spu_context* ctx, uint32_t loop);
#endif
void gt6_job189_leave(struct spu_context* ctx);
int gt6_job189_mode(void);
uint64_t gt6_job189_book(int at_entry);
int gt6_job189_expired(uint64_t id);
int gt6_job189_activate(uint64_t id, w2_compute fn, const void* const* inputs,
    const uint32_t* sizes, uint32_t n, uint32_t cost_us);
int gt6_job202_activate(uint64_t id, w2_compute fn, const void* input,
    uint32_t bytes, uint32_t cost_us);
int gt6_job204_activate(uint64_t id, w2_compute fn, gt6_batch204_seal seal,
    const void* owner, uint32_t cost_us);
int gt6_job204_take(uint64_t id, void* out, uint32_t expected,
    gt6_batch204_match match, const void* owner);
uint64_t gt6_job204_detach(struct spu_context* ctx, uint32_t vertices);
void gt6_job204_finish(uint64_t ticket, unsigned status, unsigned pair);
/* packet_ea is zero when unknown. A local-store context address is not an EA. */
typedef void (*gt6_job189_enter_obs_fn)(uint32_t spu_id, uint32_t image_id,
    uint32_t overlay_id, uint32_t pc, uint32_t packet_ea);
void gt6_job189_set_enter_obs_hook(gt6_job189_enter_obs_fn fn);

#ifdef __cplusplus
}
#endif
#endif
