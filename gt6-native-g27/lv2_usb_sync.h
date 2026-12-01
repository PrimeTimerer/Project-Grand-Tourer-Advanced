/* SPDX-License-Identifier: MIT
 * Host-thread-safe wrapper for virtual G27 USB and event syscall #540.
 *
 * Linked into the native GT6 runtime through the SDL2 proxy. It never drives
 * motors independently and must only be used after per-game FFB opt-in.
 */
#ifndef GT6_LV2_USB_SYNC_H
#define GT6_LV2_USB_SYNC_H

#include "lv2_usb_abi.h"
#include "hle_usb_bridge.h"
#include "ffb_pump.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Gt6UsbSync Gt6UsbSync;

Gt6UsbSync *gt6_usb_sync_create(uint8_t *vm, size_t vm_size);
Gt6UsbSync *gt6_usb_sync_create_with_guest_io(size_t address_limit,
                                                void *guest_context,
                                                Gt6UsbGuestRead read_guest,
                                                Gt6UsbGuestWrite write_guest);

/* Lock every guest call and host input/connection mutation. When blocking
 * #540 has no event, a host condition variable waits without spin.
 * Other syscalls ignore block_event. No timed fake/no-event success exists.
 */
Gt6UsbAbiResult gt6_usb_sync_call(Gt6UsbSync *ctx, uint32_t syscall_number,
                                   const uint64_t gpr[32], uint64_t now_ms,
                                   int block_event);
/* cellUsbd HLE path. Shares the same native G27 and decoder with sys_usbd.
 * HLE operations are serialized under the same lock as SDL input and FFB.
 */
int32_t gt6_usb_sync_hle_call(Gt6UsbSync *ctx, Gt6HleUsbOp op,
                              const uint64_t args[8], uint64_t now_ms);
/* Initial session setup for an adapter attached after a game's early Init.
 * The provider runs once under the USB lock and supplies a stable descriptor
 * allocation plus a scheduled callback worker. It must not call USB APIs
 * or wait for that worker. An allocation failure rolls Init back. */
typedef uint32_t (*Gt6HlePrepareSession)(void *opaque);
int32_t gt6_usb_sync_hle_call_prepared(Gt6UsbSync *ctx,Gt6HleUsbOp op,
    const uint64_t args[8],uint64_t now_ms,Gt6HlePrepareSession prepare,void *opaque);
/* Safe snapshot for later PPU LDD attach scheduling; never calls guest code. */
int gt6_usb_sync_hle_find_ldd(Gt6UsbSync *ctx, uint16_t vid, uint16_t pid,
                              Gt6HleLdd *found);
/* Locked, read-only snapshot of the guest's USB driver attach stage.
 * callback_ok alone is insufficient: PPU execution may return nonzero. */
typedef struct {
    uint32_t registered_ldds;
    uint16_t wheel_range_deg;
    uint32_t late_init_recovered;
    uint8_t initialized;
    uint32_t matched_g27;
    uint32_t bound_ops_ea;
    int32_t last_callback_result;
    uint8_t callback_attached;
    uint8_t callback_pending;
    uint8_t callback_in_flight;
    uint8_t callback_kind;
    uint8_t last_callback_kind;
    uint8_t last_callback_seen;
    uint8_t done_pending;
    Gt6HleLdd filters[8];
} Gt6HleLiveStatus;
void gt6_usb_sync_hle_live_status(Gt6UsbSync *ctx, Gt6HleLiveStatus *out);
#ifdef GT6_PERF
typedef struct {
    Gt6HleQueueStats queue;
    uint64_t signals, waits_timed, waits_idle, wakes_signal, wakes_timeout, wakes_error;
} Gt6UsbPerfStats;
void gt6_usb_sync_perf_stats(Gt6UsbSync *ctx,Gt6UsbPerfStats *out);
#endif
/* No guest allocator here: caller owns stable memory until End/Detach. */
int gt6_usb_sync_hle_bind_static_descriptors(Gt6UsbSync *ctx,
                                             uint32_t guest_ea, size_t capacity);
/* Caller MUST be a valid PPU/HLE thread: take under lock, execute OPD
 * externally without that lock, then report guest r3 via complete(). */
int gt6_usb_sync_hle_take_callback(Gt6UsbSync *ctx, Gt6HleCallback *job);
int gt6_usb_sync_hle_complete_callback(Gt6UsbSync *ctx,
                                       const Gt6HleCallback *job, int32_t result);
/* Recheck a dequeued LDD job immediately before calling guest PPU code.
 * Snapshot only: an unplug after the check can still race an already-running
 * guest callback, whose stale result is rejected by complete_callback(). */
int gt6_usb_sync_hle_callback_current(Gt6UsbSync *ctx,
                                      const Gt6HleCallback *job);
/* Inject a REAL PPU guest-call adapter, never a SDL hardware-thread callback.
 * `invoke` must return 1 if it executed the guest OPD and wrote guest r3,
 * 0 on failure. Callback code runs OUTSIDE the USB mutex. Bounded budget
 * limits accidental recursive dispatch. If callback fails, no attach occurs. */
typedef int (*Gt6HleGuestInvoker)(void *opaque, uint32_t opd_ea,
                                   uint32_t device_id, int32_t *guest_result);
unsigned gt6_usb_sync_hle_pump_callbacks(Gt6UsbSync *ctx,
                                         Gt6HleGuestInvoker invoke,
                                         void *opaque, unsigned max_jobs);
/* Transfer DoneCallback(result, count, arg). Same release-lock discipline;
 * this is a separate queue from LDD probe/attach/detach. No PPU is invoked
 * unless a real executor is explicitly passed at a verified guest safe point.
 */
typedef int (*Gt6HleDoneInvoker)(void *opaque, uint32_t opd_ea,
                                 int32_t result, int32_t count,
                                 uint32_t guest_arg);
int gt6_usb_sync_hle_take_done(Gt6UsbSync *ctx, Gt6HleDone *job);
/* Do not invoke a previously dequeued DoneCallback after ClosePipe, End,
 * detach, or a new USB generation. No USB mutex is held during guest code. */
int gt6_usb_sync_hle_done_current(Gt6UsbSync *ctx,
                                  const Gt6HleDone *job);
unsigned gt6_usb_sync_hle_pump_done(Gt6UsbSync *ctx,
                                    Gt6HleDoneInvoker invoke,
                                    void *opaque, unsigned max_jobs);
/* Dedicated USB callback worker only: wait on the same condition variable
 * that HLE calls and SDL hotplug signal. Returns 1 for pending guest work,
 * 0 if the USB context is shutting down. No busy polling or guest execution
 * while holding the mutex. Never called on the SDL or PPU dispatch thread. */
int gt6_usb_sync_hle_wait_work(Gt6UsbSync *ctx);
void gt6_usb_sync_set_connected(Gt6UsbSync *ctx, int connected);
/* Publish a newly opened wheel and its armed motor as one USB state change.
 * The guest can immediately send its initial effects on attachment. */
int gt6_usb_sync_connect_motor(Gt6UsbSync *ctx, Gt6FfbPump *pump, int arm);
void gt6_usb_sync_set_input(Gt6UsbSync *ctx, const Gt6G27Input *input);

/* Serializes motor pump access with guest USB OUT reports. Never starts
 * motors on its own: host must explicitly arm the selected motor backend.
 * A disconnected wheel cannot be armed or ticked. */
int gt6_usb_sync_ffb_enable(Gt6UsbSync *ctx, Gt6FfbPump *pump, int enable);
/* Changes decoder output gain under the same lock as guest USB commands. */
void gt6_usb_sync_ffb_set_gain(Gt6UsbSync *ctx, float gain);
/* 0 = follow the game's effect lifetime, without an artificial USB report TTL. */
void gt6_usb_sync_ffb_set_watchdog(Gt6UsbSync *ctx, uint32_t milliseconds);
int gt6_usb_sync_ffb_tick(Gt6UsbSync *ctx, Gt6FfbPump *pump,
                           float position, float velocity, uint64_t now_ms);
uint64_t gt6_usb_sync_last_ffb_report_ms(Gt6UsbSync *ctx);
/* Atomic snapshot for diagnosing live guest GT6 FFB traffic. */
void gt6_usb_sync_ffb_status(Gt6UsbSync *ctx, uint32_t *accepted,
                              uint32_t *unsupported, uint8_t *command,
                              uint8_t *type, uint8_t *playing_mask);

/* Set shutdown, wake blocked #540 readers, and force USB detach. Call this
 * before joining threads. Only destroy AFTER all callers have stopped; the
 * wrapper cannot safely free memory while another thread still uses it. */
void gt6_usb_sync_shutdown(Gt6UsbSync *ctx);
void gt6_usb_sync_destroy(Gt6UsbSync *ctx);

#ifdef __cplusplus
}
#endif
#endif
