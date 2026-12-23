#ifndef GT6_VEHICLE_HUB_H
#define GT6_VEHICLE_HUB_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    GT6_VH_VEHICLE_CAPACITY = 32,
    GT6_VH_DOMAIN_COUNT = 16,
    GT6_VH_ENTRY_CAPACITY = 64,
    GT6_VH_HANDLE_CAPACITY = 256,
    GT6_VH_MAX_SPANS = 16,
    GT6_VH_MAX_PROOF_BYTES = 4096,
    GT6_VH_MAX_RESULT_BYTES = 131072,
    GT6_VH_GPU_QUEUES = 4
};

enum {
    GT6_VH_DOMAIN_ROOT = 1u << 0,
    GT6_VH_DOMAIN_DEFORM = 1u << 1,
    GT6_VH_DOMAIN_MATERIAL = 1u << 2,
    GT6_VH_DOMAIN_POSE = 1u << 3,
    GT6_VH_DOMAIN_ATTACHMENT = 1u << 4,
    GT6_VH_DOMAIN_WHEEL_FL = 1u << 5,
    GT6_VH_DOMAIN_WHEEL_FR = 1u << 6,
    GT6_VH_DOMAIN_WHEEL_RL = 1u << 7,
    GT6_VH_DOMAIN_WHEEL_RR = 1u << 8,
    GT6_VH_DOMAIN_WHEELS = GT6_VH_DOMAIN_WHEEL_FL | GT6_VH_DOMAIN_WHEEL_FR |
                          GT6_VH_DOMAIN_WHEEL_RL | GT6_VH_DOMAIN_WHEEL_RR,
    GT6_VH_DOMAIN_VIEW = 1u << 9
};

typedef struct gt6_vh_vehicle {
    uint64_t scene_epoch;
    uint64_t spawn_generation;
    uint32_t entry_slot;
} gt6_vh_vehicle;

typedef struct gt6_vh_snapshot {
    gt6_vh_vehicle vehicle;
    uint64_t simulation_tick;
    uint64_t render_sample;
    uint64_t versions[GT6_VH_DOMAIN_COUNT];
    uint32_t interpolation_bits;
} gt6_vh_snapshot;

typedef struct gt6_vh_span {
    const void* bytes;
    uint32_t size;
} gt6_vh_span;

typedef struct gt6_vh_request {
    gt6_vh_vehicle vehicle;
    uint64_t render_sample;
    uint32_t domain_mask;
    uint32_t kernel_revision;
    uint32_t output_kind;
    uint32_t output_layout;
    uint32_t fp_mode;
    uint32_t owner_verified;
    const gt6_vh_span* spans;
    uint32_t span_count;
} gt6_vh_request;

typedef struct gt6_vh_handle {
    uint64_t generation;
    uint32_t index;
} gt6_vh_handle;

typedef struct gt6_vh_view {
    gt6_vh_handle lease;
    const void* bytes;
    uint32_t size;
} gt6_vh_view;

typedef enum gt6_vh_status {
    GT6_VH_FALLBACK = 0,
    GT6_VH_BUILD,
    GT6_VH_READY,
    GT6_VH_PENDING
} gt6_vh_status;

/* Off at startup, and remains off if the first result pool allocation fails.
 * Disabling retires all results, preserves in-flight handles, and requires a
 * fresh snapshot before serving requests for each vehicle. */
void gt6_vehicle_hub_configure(uint32_t enabled);
/* Nonzero epochs increase strictly. Advance on scene changes and replay seeks. */
int gt6_vehicle_hub_begin_scene(uint64_t epoch);
/* Nonzero samples increase per spawn. Tick and known domain versions never decrease
 * within one spawn. Zero versions identify domains with unknown dependencies.
 * Callers advance every affected domain before requesting work for that sample. */
int gt6_vehicle_hub_set_snapshot(const gt6_vh_snapshot* snapshot);
int gt6_vehicle_hub_remove_vehicle(gt6_vh_vehicle vehicle);

/* Supply complete, immutable, ordered semantic inputs for this call. This includes
 * operation/format/stride/masks and address meaning where the kernel reads them.
 * Use owner_verified == 1 only with confirmed ownership and a stable input copy.
 * BUILD owns a single writer token, READY owns a read lease, and PENDING falls
 * back to the original path. A view remains immutable until its lease is released. */
gt6_vh_status gt6_vehicle_hub_request(const gt6_vh_request* request,
                                     gt6_vh_handle* out_builder, gt6_vh_view* out_view);
/* Check a live read lease against the current snapshot and exact input proof at
 * consumption. The check does not extend the lease or freeze future updates. */
int gt6_vehicle_hub_validate(gt6_vh_handle lease, const gt6_vh_request* current);
/* Each valid writer token is consumed exactly once, including rejected publication.
 * A retired writer can still register GPU work before publish or cancel. */
int gt6_vehicle_hub_publish(gt6_vh_handle builder, const void* bytes, uint32_t size);
int gt6_vehicle_hub_cancel(gt6_vh_handle builder);
/* Record all queue references before ending the corresponding writer or read lease.
 * Fence timelines are strictly increasing at submission and persistent process-wide.
 * UINT64_MAX is reserved for device removal and cannot retire an entry.
 * Publish only CPU-complete results whose consumers obey any GPU dependencies. */
int gt6_vehicle_hub_note_gpu(gt6_vh_handle handle, uint32_t queue, uint64_t fence);
int gt6_vehicle_hub_release(gt6_vh_handle lease);
void gt6_vehicle_hub_complete_gpu(uint32_t queue, uint64_t fence);

/* Fully self-contained math blocks only. No inferred car IDs or LS pointers.
 * request returns 1 on exact input repeat, 2 when it also copied a ready result,
 * 0 on fresh input, -1 on conflict. Tokens never pin a queue or a cache line. */
int gt6_vehicle_hub_block(uint32_t pc, const void* bytes, uint32_t size, uint64_t frame,
                          uint64_t* token, void* out, uint32_t* capacity);
int gt6_vehicle_hub_complete_block(uint64_t token, const void* result, uint32_t size);

#ifdef __cplusplus
}
#endif

#endif
