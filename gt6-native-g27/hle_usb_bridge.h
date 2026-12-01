/* SPDX-License-Identifier: MIT
 * Work-in-progress cellUsbd HLE route for GT6-specific native recompilation.
 * ABI validation is incomplete: do NOT opt it in for in-game use yet.
 * See integration/CELLUSBD_ABI_AUDIT.md before extending this API.
 */
#ifndef GT6_HLE_USB_BRIDGE_H
#define GT6_HLE_USB_BRIDGE_H

#include "lv2_usb_bridge.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GT6_HLE_USB_INIT,
    GT6_HLE_USB_END,
    GT6_HLE_USB_LIST,
    GT6_HLE_USB_OPEN,
    GT6_HLE_USB_CLOSE,
    GT6_HLE_USB_BULK,
    GT6_HLE_USB_CONTROL,
    GT6_HLE_USB_LDD_ADD,
    GT6_HLE_USB_LDD_REMOVE,
    GT6_HLE_USB_INTERRUPT,
    GT6_HLE_USB_LDD_ADD2,
    GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
    GT6_HLE_USB_GET_PRIVATE_DATA,
    GT6_HLE_USB_SET_PRIVATE_DATA,
    GT6_HLE_USB_GET_DEVICE_SPEED,
    GT6_HLE_USB_GET_DEVICE_LOCATION,
    GT6_HLE_USB_SET_THREAD_PRIORITY2,
    GT6_HLE_USB_OP_COUNT,
} Gt6HleUsbOp;

/* CellUsbdLddOps is four 32-bit guest addresses on PS3, not native pointers.
 * Registration alone NEVER invokes PPU code or attaches a device. */
typedef struct {
    uint32_t ops_ea;
    uint32_t name_ea;
    uint32_t probe_ea;
    uint32_t attach_ea;
    uint32_t detach_ea;
    uint16_t vendor;
    uint16_t product_min;
    uint16_t product_max;
} Gt6HleLdd;

typedef enum {
    GT6_HLE_CALLBACK_PROBE = 1,
    GT6_HLE_CALLBACK_ATTACH = 2,
    GT6_HLE_CALLBACK_DETACH = 3,
} Gt6HleCallbackKind;

/* A job to invoke on a valid PPU thread after releasing Gt6UsbSync's lock.
 * For PROBE/ATTACH, call a guest OPD with arg0=device_id and return its r3
 * as result to complete_callback(). DETACH is likewise guest-executed.
 * This module never invokes guest code. Generation rejects stale results. */
typedef struct {
    Gt6HleCallbackKind kind;
    uint32_t opd_ea;
    uint32_t ops_ea;
    uint32_t device_id;
    uint32_t generation;
} Gt6HleCallback;

/* CellUsbdDoneCallback(int32 result, int32 count, void *arg). The output is
 * only a ticket: PPU guest code must execute elsewhere, outside the USB lock.
 * A disconnected/closed session drops queued tickets before delivery. */
#define GT6_HLE_IN_CAPACITY 8
#define GT6_HLE_CONTROL_OUT_CAPACITY 64
#define GT6_HLE_DONE_CAPACITY (GT6_HLE_IN_CAPACITY+GT6_HLE_CONTROL_OUT_CAPACITY)
/* Do not replay a held pedal or steering input if the host SDL poll stalls. */
#define GT6_HLE_INPUT_STALE_MS 250u
typedef struct {
    uint32_t opd_ea;
    uint32_t guest_arg;
    uint32_t pipe_id;
    uint32_t generation;
    int32_t result;
    int32_t count;
    uint64_t ready_ms; /* interrupt-IN completion respects native G27 bInterval */
    uint32_t input_ea; /* guest input buffer, used only by deferred IN */
    uint32_t input_capacity;
    uint8_t deferred_input; /* sample live wheel state when USB frame is due */
#ifdef GT6_PERF
    uint8_t interrupt_out; /* distinguish immediate OUT vs control completion */
#endif
} Gt6HleDone;

#ifdef GT6_PERF
enum { GT6_QUEUE_IN, GT6_QUEUE_OUT, GT6_QUEUE_CONTROL, GT6_QUEUE_KINDS };
typedef struct {
    uint64_t queued[GT6_QUEUE_KINDS], taken[GT6_QUEUE_KINDS];
    uint64_t sync[GT6_QUEUE_KINDS], full[GT6_QUEUE_KINDS];
    uint64_t canceled[GT6_QUEUE_KINDS];
    uint32_t pending[GT6_QUEUE_KINDS], peak[GT6_QUEUE_KINDS], peak_total;
    uint64_t in_late_count, in_late_max_ms;
    uint64_t in_stale_neutral, in_write_failed;
} Gt6HleQueueStats;
#endif

typedef struct {
    Gt6Lv2Usb *usb; /* owns shared wheel, input state and FFB decoder */
    uint32_t opened[GT6_WHEEL_BUS_PIPES];
    Gt6HleLdd ldds[8];
    uint32_t static_descriptors_ea;
    uint32_t private_data_ea; /* raw guest pointer, never dereferenced */
    uint16_t static_descriptors_size;
    uint32_t callback_generation;
    uint32_t bound_ops_ea;
    uint32_t bound_probe_ea;
    uint32_t bound_attach_ea;
    uint32_t bound_detach_ea;
    uint32_t last_rejected_ops_ea;
    uint8_t probe_cursor;
    /* Most recent guest callback result, including a rejected PROBE. */
    int32_t last_callback_result;
    uint8_t last_callback_kind;
    uint8_t last_callback_seen;
    Gt6HleCallback callback;
    Gt6HleDone done[GT6_HLE_DONE_CAPACITY];
    /* Next per-open-pipe interrupt-IN frame; a backlog must not complete
     * multiple transactions in the same 2-ms USB polling interval. */
    uint64_t next_interrupt_in_ms[GT6_WHEEL_BUS_PIPES];
#if defined(GT6_PERF) || defined(GT6_USB_COALESCE)
    struct {
        uint64_t when_ms;
        uint8_t bytes[GT6_G27_INPUT_LEN];
        uint8_t size;
        uint8_t valid;
    } last_in[GT6_WHEEL_BUS_PIPES];
#endif
    uint64_t last_host_input_ms;
    uint64_t probe_retry_ms;
    uint32_t done_generation;
    uint8_t done_head;
    uint8_t done_count;
    uint8_t callback_pending;
    uint8_t callback_in_flight;
    uint8_t callback_attached;
    uint8_t last_connected;
    uint8_t initialized;
    uint8_t enforce_input_liveness; /* enabled by synchronized host wrapper */
    uint8_t host_input_observed;
#ifdef GT6_PERF
    /* Lifetime counters, mutated only under the USB lock. */
    Gt6HleQueueStats queue_stats;
#endif
} Gt6HleUsb;

void gt6_hle_usb_init(Gt6HleUsb *hle, Gt6Lv2Usb *usb);
/* Caller holds USB lock; only actual fresh host polls refresh the lease. */
void gt6_hle_usb_note_host_input(Gt6HleUsb *hle, uint64_t now_ms);
/* Read-only lookup; no guest callbacks are executed. Zero means no match. */
int gt6_hle_usb_find_ldd(const Gt6HleUsb *hle, uint16_t vid, uint16_t pid,
                         Gt6HleLdd *found);
/* Offline-only guest descriptor staging. Caller MUST own a reserved, stable
 * 59-byte guest allocation. No allocator exists in this model yet. This API
 * is NOT used by the gated native runtime until valid PPU VM allocation. */
int gt6_hle_usb_bind_static_descriptors(Gt6HleUsb *hle, uint32_t guest_ea,
                                        size_t capacity);
/* Lock is held by the Gt6UsbSync wrapper (or the single-threaded test). */
void gt6_hle_usb_connection_changed(Gt6HleUsb *hle, int connected);
int gt6_hle_usb_take_callback(Gt6HleUsb *hle, Gt6HleCallback *job);
int gt6_hle_usb_complete_callback(Gt6HleUsb *hle,
                                   const Gt6HleCallback *job, int32_t result, uint64_t now_ms);
/* Schedule a retry only for a still-present, registered device after a failed callback. */
uint32_t gt6_hle_usb_probe_retry_delay_ms(Gt6HleUsb *hle, uint64_t now_ms);
/* Pop the oldest transfer that is ready at now_ms. A waiting interrupt-IN
 * must not delay independently completed control/OUT transfers. No guest
 * code is ever called; return 0 if nothing is deliverable yet. */
int gt6_hle_usb_take_done(Gt6HleUsb *hle, Gt6HleDone *done,
                          uint64_t now_ms);
/* UINT32_MAX: nothing queued; 0: some transfer ready; >0: earliest due. */
uint32_t gt6_hle_usb_done_delay_ms(const Gt6HleUsb *hle, uint64_t now_ms);
/* Ops OPEN, CONTROL, BULK, INTERRUPT follow observed PS3 ABI register
 * locations, not the invalid prototypes in the port's unpatched stub.
 * The missing PPU guest-memory allocator and proven event-loop safe point
 * mean this remains a UNIT-TEST PROTOTYPE, not a functional HLE integration.
 * Caller must serialize with all mutations of usb->bus (Gt6UsbSync does).
 */
int32_t gt6_hle_usb_call(Gt6HleUsb *hle, Gt6HleUsbOp op,
                         const uint64_t args[8], uint64_t now_ms);

#ifdef __cplusplus
}
#endif
#endif
