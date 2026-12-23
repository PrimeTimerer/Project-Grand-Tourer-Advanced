#ifndef GT6_VEHICLE_TRACE_H
#define GT6_VEHICLE_TRACE_H

#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
#define GT6_TRACE86_ALIGN alignas(64)
extern "C" {
#else
#define GT6_TRACE86_ALIGN __declspec(align(64))
#endif

typedef struct GT6_TRACE86_ALIGN TraceEvent86 {
    uint64_t qpc, job_seq, subject_id, payload_ref;
    uint32_t render_seq, scene_epoch, producer_seq, work_units;
    uint32_t bytes, content_gen;
    uint16_t stage, kernel, flags, lane;
} TraceEvent86;

#ifdef __cplusplus
static_assert(sizeof(TraceEvent86) == 64 && alignof(TraceEvent86) == 64);
#else
_Static_assert(sizeof(TraceEvent86) == 64 && _Alignof(TraceEvent86) == 64,
               "TraceEvent86 ABI");
#endif
#undef GT6_TRACE86_ALIGN

enum Gt6TraceStage86 {
    GT6_TRACE86_FRAME_OPEN = 1,
    GT6_TRACE86_JOB_SUBMIT,
    GT6_TRACE86_KERNEL_BEGIN,
    GT6_TRACE86_KERNEL_END,
    GT6_TRACE86_PUT_PUBLISH,
    GT6_TRACE86_FIFO_RESUME,
    GT6_TRACE86_DRAW_USE,
    GT6_TRACE86_GPU_SUBMIT,
    GT6_TRACE86_PRESENT,
    GT6_TRACE86_WORK_NEED,
    GT6_TRACE86_RESULT_READY,
    GT6_TRACE86_RESULT_EXPIRE,
    GT6_TRACE86_HALT_BEGIN,
    GT6_TRACE86_HALT_SATISFIED
};

enum Gt6TraceFlags86 {
    GT6_TRACE86_FROZEN_EXACT = 1,
    GT6_TRACE86_PROVEN = 2
};

typedef struct Gt6VehicleTrace86 Gt6VehicleTrace86;

/*
 * One producer and one consumer per ring. Create before starting either, and
 * stop both before destruction. NULL is the disabled handle. Zero capacity
 * selects 4096. The producer copies supplied immutable bytes before return.
 * bytes describes guest traffic; payload length is independent. payload_ref
 * is assigned by the ring (local sequence starting at 1; zero means absent).
 * pop returns 1 for a record, 0 when empty, and -1 for insufficient payload
 * space (the record remains queued and *payload_size gives the requirement).
 */
Gt6VehicleTrace86 *gt6_trace86_create(int enabled, uint32_t capacity,
                                      uint32_t payload_stride);
void gt6_trace86_destroy(Gt6VehicleTrace86 *ring);
int gt6_trace86_push(Gt6VehicleTrace86 *ring, const TraceEvent86 *event,
                     const void *payload, uint32_t payload_size);
int gt6_trace86_pop(Gt6VehicleTrace86 *ring, TraceEvent86 *event,
                    void *payload, uint32_t capacity, uint32_t *payload_size);
uint64_t gt6_trace86_lost(const Gt6VehicleTrace86 *ring);

/*
 * The sole consumer owns FILE and chooses its location and byte budget.
 * begin, repeated ring drains with stable distinct producer IDs, then stop all
 * producers, final-drain ALL rings, and end. Check each return and fclose.
 * The analyzer rejects incomplete exports and excludes captures with losses.
 *
 * PRESENT.job_seq is the observed display interval in QPC ticks (0 unknown).
 * WORK_NEED.job_seq identifies a request uniquely within its scene.
 * FROZEN_EXACT certifies a complete immutable encoding of kernel revision,
 * operation, format, count, strides, lane masks, precision, ordered
 * length-delimited inputs and dependency versions. Do not set on uncertain
 * input. RESULT_READY and RESULT_EXPIRE reference that request. Every reusable
 * result must have an observed expiry, including at capture shutdown.
 * HALT_BEGIN, HALT_SATISFIED and FIFO_RESUME share a wait ID in job_seq.
 * Set PROVEN on HALT_SATISFIED only for the observed satisfying write;
 * producer_seq names its producer. Zero means unresolved.
 */
int gt6_trace86_export_begin(FILE *file, uint64_t qpc_hz);
int gt6_trace86_export_ring(FILE *file, uint32_t producer_id,
                            Gt6VehicleTrace86 *ring);
int gt6_trace86_export_end(FILE *file);

#ifdef __cplusplus
}
#endif
#endif
