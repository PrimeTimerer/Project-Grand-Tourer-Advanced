#ifndef GT6_VSPU_EXECUTOR_H
#define GT6_VSPU_EXECUTOR_H
#include "gt6_work_scheduler.h"
#include "gt6_batch_0204.h"
#include "ps3recomp/include/rsx_wave2.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Caller initializes switches once before starting producers. An omitted or
 * unknown option always resolves to OFF. No static thread pool or game globals. */
typedef struct gt6_v86_config {
    uint32_t trace, hub, verify, reuse, workers, vspu, sched;
    uint32_t rsx_prep, ahead, ib, compute, async_queue, gpu_verify;
} gt6_v86_config;
typedef const char* (*gt6_v86_lookup)(void*, const char*);
void gt6_v86_options(gt6_v86_config*, gt6_v86_lookup, void*, uint32_t observed_spare_cores);
uint32_t gt6_v86_core_cap(void);
uint64_t gt6_v86_now_us(void);

enum {
    GT6_V86_SPU=1, GT6_V86_RSX=2, GT6_V86_MAX_BATCH=8, GT6_V86_BYTES=16384,
    GT6_V86_AFFINE=1, GT6_V86_TRI=2, GT6_V86_QUAD=3, GT6_V86_VERTICES=128,
    GT6_V86_RZFZ=0xffc0
};
/* Bit patterns in native SPU register lane order. No LS pointers. */
typedef struct gt6_v86_vec { uint32_t lane[4]; } gt6_v86_vec;
typedef struct gt6_v86_mesh {
    uint32_t op, count, fp_mode, reserved;
    gt6_v86_vec basis[4]; /* 11548 g13/14/15/17; 11590/11698 a/b/c/d */
    gt6_v86_vec weights[GT6_V86_VERTICES];
} gt6_v86_mesh;
typedef struct gt6_v86_span { const void* data; uint32_t bytes; } gt6_v86_span;
/* Inputs are deep-copied bytes, never live pointers. Parents are indexed as in
 * the submitted graph. All views expire on return. Do not block, re-enter the
 * pool or touch mutable guest state. Return bytes written, zero on refusal. */
typedef uint32_t (*gt6_v86_compute)(gt6_v86_span input, const gt6_v86_span* parents,
                                   uint32_t mask, void* output, uint32_t capacity);
uint32_t gt6_v86_mesh_kernel(gt6_v86_span, const gt6_v86_span*, uint32_t, void*, uint32_t);
typedef struct gt6_v86_task {
    gt6_w86_node node;
    uint32_t kind;
    gt6_v86_span input;
    gt6_v86_compute compute;
} gt6_v86_task;
typedef struct gt6_v86_pool gt6_v86_pool;
typedef struct gt6_v86_ticket { uint64_t epoch, generation; uint32_t slot; } gt6_v86_ticket;
typedef struct gt6_v86_counters {
    uint64_t accepted, refused, executed_spu, executed_rsx, published, discarded;
    uint64_t taken, missed, pending, running, observed_choices, priority_changes;
} gt6_v86_counters;

gt6_v86_pool* gt6_v86_create(const gt6_v86_config*, uint64_t epoch);
int gt6_v86_advance(gt6_v86_pool*, uint64_t next_epoch);
int gt6_v86_submit(gt6_v86_pool*, uint64_t epoch, const gt6_v86_task*, uint32_t n,
                   uint32_t blocked_mask, gt6_v86_ticket*);
/* One copied input, no graph allocation, never wait for worker admission. */
int gt6_v86_submit_leaf(gt6_v86_pool*, uint64_t epoch, uint32_t kind,
                        w2_compute, gt6_v86_span, uint32_t cost_us,
                        uint64_t need_us, uint32_t urgent, gt6_v86_ticket*);
uint32_t gt6_v86_take_leaf(gt6_v86_pool*,gt6_v86_ticket,void*,uint32_t capacity);
/* Independent, immutable tiles with one shared deadline and one lifetime.
 * Zero return on contention, stale generation, partial completion or late read. */
int gt6_v86_reserve187(gt6_v86_pool*,uint64_t epoch,w2_compute,
                       const gt6_v86_span*,uint32_t n,uint32_t cost_us,
                       uint64_t need_us,uint32_t urgent,gt6_v86_ticket*);
/* A dormant booking holds one pending credit until activation, release or
 * expiry. expire_us is an absolute deadline in the gt6_v86_now_us clock.
 * Activation copies all tiles and keeps the original ticket and deadline.
 * Both operations make one attempt to acquire the pool gate. */
int gt6_v86_book189(gt6_v86_pool*,uint64_t epoch,uint64_t expire_us,gt6_v86_ticket*);
int gt6_v86_activate189(gt6_v86_pool*,gt6_v86_ticket,w2_compute,
                        const gt6_v86_span*,uint32_t n,uint32_t cost_us,uint32_t urgent);
/* One owner booking, one scheduling decision and one FP-isolated worker for
 * all tiles. cost_us estimates the whole group. Only collect188 may publish
 * this all-or-nothing result. */
int gt6_v86_activate191(gt6_v86_pool*,gt6_v86_ticket,w2_compute,
                        const gt6_v86_span*,uint32_t n,uint32_t cost_us,uint32_t urgent);
/* 0197 only accepts independent, repeatable pure leaves. On success the
 * return is the worker prefix length. The owner's private scratch then
 * holds ALL tiles. On zero, discard scratch and use the local fallback. */
int gt6_v86_activate197(gt6_v86_pool*,gt6_v86_ticket,w2_compute,
                        const gt6_v86_span*,uint32_t n,uint32_t cost_us,uint32_t urgent);
/* Activate the same dormant booking as a single immutable leaf. Decline
 * when outstanding work including this booking exceeds worker capacity.
 * Use take_leaf once; expiry and generation remain those of the booking. */
int gt6_v86_activate202(gt6_v86_pool*,gt6_v86_ticket,w2_compute,
                        gt6_v86_span,uint32_t cost_us,uint32_t urgent);
/* Opt-in replacement for activate202. If this is the only runnable leaf,
 * wake one sleeper during the copy and use a generation-bound dispatch hint.
 * Conflicting work takes the normal scheduler. Take with gt6_v86_take_leaf. */
int gt6_v86_activate203(gt6_v86_pool*,gt6_v86_ticket,w2_compute,
                        gt6_v86_span,uint32_t cost_us,uint32_t urgent);
/* Seal directly into the dormant slot after admission. One worker, one
 * packed input and one deadline. Take checks the exact owned input before
 * copying private output. Return 1 on success, -1 stale, or 0 unavailable. */
int gt6_v86_activate204(gt6_v86_pool*,gt6_v86_ticket,w2_compute,
                        gt6_batch204_seal,const void* owner,uint32_t cost_us,uint32_t urgent,
                        uint32_t early);
int gt6_v86_take204(gt6_v86_pool*,gt6_v86_ticket,void* out,uint32_t expected,
                    gt6_batch204_match,const void* owner);
/* Independently sealed producer packets can share a worker dispatch. The
 * nonzero producer token is opaque and must also be supplied at collection.
 * No grouping delay; 0/-1/1 keep 0204 meaning. -2 did not consume the ticket
 * (gate busy or wrong producer), so its original owner may retire it. */
int gt6_v86_activate205(gt6_v86_pool*,gt6_v86_ticket,w2_compute,
                        gt6_batch204_seal,const void* owner,uint32_t cost_us,uint32_t urgent,
                        uint32_t early,uint64_t producer);
int gt6_v86_take205(gt6_v86_pool*,gt6_v86_ticket,void* out,uint32_t expected,
                    gt6_batch204_match,const void* owner,uint64_t producer);
/* Reservations receive a producer and a bounded cohort BEFORE any input
 * is copied. The owner seals straight into its own leased packet. No queue
 * mutex is held during that operation; an unsealed leaf is never runnable.
 * The producer token represents a distinct synchronous owner, not a car ID.
 * Take with gt6_v86_take205 and the identical token, or release on failure. */
typedef struct gt6_v86_car206 {
    uint64_t run;
    uint32_t race,view,owner,generation;
    uint64_t input_plan;
} gt6_v86_car206;
typedef struct gt6_v86_input206 {
    uint64_t offered, admitted, batches, members, largest, early, refused;
    uint64_t certified, car_batches, car_members, preplanned, plan_batches, plan_members;
    uint64_t started_members,started_batches,wakes;
} gt6_v86_input206;
int gt6_v86_book206(gt6_v86_pool*,uint64_t epoch,uint64_t expire,uint64_t producer,gt6_v86_ticket*);
int gt6_v86_activate206(gt6_v86_pool*,gt6_v86_ticket,w2_compute,gt6_batch204_seal,
                        const void* owner,uint32_t cost_us,uint32_t urgent,uint64_t producer);
int gt6_v86_activate_car206(gt6_v86_pool*,gt6_v86_ticket,w2_compute,gt6_batch204_seal,
                            const void* owner,uint32_t cost_us,uint32_t urgent,uint64_t producer,
                            const gt6_v86_car206* car);
int gt6_v86_input_stats206(gt6_v86_pool*,gt6_v86_input206*);
/* Opt-in immutable leaf booking. Only certified members of the same upstream
 * input plan can share a dispatch. Owner seals/takes with the 0206 API. */
int gt6_v86_book207(gt6_v86_pool*,uint64_t epoch,uint64_t expire,uint64_t producer,gt6_v86_ticket*);
/* One sealed car leaf. When the pool has no other ready work, hand the
 * exact generation to one worker. Competing work restores normal ranking. */
int gt6_v86_book210(gt6_v86_pool*,uint64_t epoch,uint64_t expire,uint64_t producer,gt6_v86_ticket*);
typedef struct gt6_v86_graph210 {
    uint64_t booked, targeted, solo_hints, solo_claims;
} gt6_v86_graph210;
int gt6_v86_graph_stats210(gt6_v86_pool*,gt6_v86_graph210*);
typedef struct gt6_v86_cohort207 {
    uint64_t dispatches, claimed, started, slot_scans, yielded, largest;
} gt6_v86_cohort207;
int gt6_v86_cohort_stats207(gt6_v86_pool*,gt6_v86_cohort207*);
typedef struct gt6_v86_group205 {
    uint64_t pairs, combined, early_taken, yielded, skipped, refused;
} gt6_v86_group205;
int gt6_v86_group_stats205(gt6_v86_pool*,gt6_v86_group205*);
void gt6_v86_burst204(gt6_v86_pool*,uint32_t microseconds);
int gt6_v86_burst_stats204(gt6_v86_pool*,uint64_t* waits,uint64_t* arrivals,uint32_t* active);
/* Optional once per selected dormant reservation. A hint does not publish
 * input, activate work, extend a deadline or make a waiting thread spin. */
int gt6_v86_alert203(gt6_v86_pool*,gt6_v86_ticket);
/* One producer and one worker observe the same generation under the gate.
 * Clock is in microseconds. These counters describe sealed host packets. */
typedef struct gt6_v86_queue204 {
    uint64_t posted, claimed, wait_us, max_us, suppressed;
} gt6_v86_queue204;
int gt6_v86_queue_stats204(gt6_v86_pool*, gt6_v86_queue204*);
/* Early notifications = early_wakes + alerts - joined - suppressed.
 * An alert that meets an awake watcher is different from an alert joined
 * with a direct publication. These counts do not imply execution. */
int gt6_v86_dispatch203_stats(gt6_v86_pool*,uint64_t* early_wakes,uint64_t* direct_claims);
int gt6_v86_alert203_stats(gt6_v86_pool*,uint64_t* alerts,uint64_t* joined);
uint32_t gt6_v86_collect197(gt6_v86_pool*,gt6_v86_ticket,void* out,uint32_t pitch,
                            const uint32_t* expected,uint32_t tiles);
uint32_t gt6_v86_read187(gt6_v86_pool*,gt6_v86_ticket,uint32_t index,void*,uint32_t capacity);
void gt6_v86_release187(gt6_v86_pool*,gt6_v86_ticket);
/* One owner acquisition. Check every tile before writing any private output.
 * A successful collection also retires this reservation. */
int gt6_v86_collect188(gt6_v86_pool*,gt6_v86_ticket,void* out,uint32_t pitch,
                       const uint32_t* expected,uint32_t tiles);
int gt6_v86_boost(gt6_v86_pool*, gt6_v86_ticket, uint32_t blocked_mask);
/* status is non-consuming: -1 invalid/failed/spent, 0 pending, 1 ready.
 * take consumes the opportunity once even on an early miss. Owner falls back
 * immediately on 0. Never wait for status in the production draw/SPU path. */
int gt6_v86_status(gt6_v86_pool*, gt6_v86_ticket, uint32_t index);
uint32_t gt6_v86_take(gt6_v86_pool*, gt6_v86_ticket, uint32_t index, void*, uint32_t capacity);
int gt6_v86_retire(gt6_v86_pool*, gt6_v86_ticket);
int gt6_v86_stats(gt6_v86_pool*, gt6_v86_counters*);
/* Single engine draw owner. Keep each issued job stationary until release;
 * drain before advance or destroy. In verification mode take/finish return
 * comparison bytes only: the caller must always commit the original result. */
struct rsx0186_callbacks;
int gt6_v86_rsx_callbacks(gt6_v86_pool*, struct rsx0186_callbacks*);
/* Stop external callers before destroy. Running callbacks return before free. */
void gt6_v86_destroy(gt6_v86_pool*);

#ifdef __cplusplus
}
#endif
#endif
