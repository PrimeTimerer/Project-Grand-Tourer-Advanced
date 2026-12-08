/* SPDX-License-Identifier: MIT */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "lv2_usb_sync.h"
#include "perf_metrics.h"
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef CRITICAL_SECTION UsbMutex;
typedef CONDITION_VARIABLE UsbCondition;
static int lock_init(UsbMutex *m) { return !!InitializeCriticalSectionEx(m, 0, 0); }
static void lock_destroy(UsbMutex *m) { DeleteCriticalSection(m); }
static void lock_enter(UsbMutex *m) { EnterCriticalSection(m); }
static void lock_leave(UsbMutex *m) { LeaveCriticalSection(m); }
static int cond_init(UsbCondition *c) { InitializeConditionVariable(c); return 1; }
static void cond_destroy(UsbCondition *c) { (void)c; }
static void cond_signal(UsbCondition *c) { WakeAllConditionVariable(c); }
static int cond_wait(UsbCondition *c, UsbMutex *m)
{
    return !!SleepConditionVariableCS(c, m, INFINITE);
}
static uint64_t usb_now_ms(void)
{
#ifdef GT6_USB_QPC_CLOCK
    return gt6_perf_ms_clock();
#else
    return (uint64_t)GetTickCount64();
#endif
}
static int cond_wait_ms(UsbCondition *c, UsbMutex *m, uint32_t ms)
{
    if (SleepConditionVariableCS(c,m,ms)) return 1;
    return GetLastError()==ERROR_TIMEOUT ? 2 : 0;
}
#else
#include <errno.h>
#include <pthread.h>
typedef pthread_mutex_t UsbMutex;
typedef pthread_cond_t UsbCondition;
static int lock_init(UsbMutex *m) { return pthread_mutex_init(m, NULL) == 0; }
static void lock_destroy(UsbMutex *m) { (void)pthread_mutex_destroy(m); }
static void lock_enter(UsbMutex *m) { (void)pthread_mutex_lock(m); }
static void lock_leave(UsbMutex *m) { (void)pthread_mutex_unlock(m); }
static int cond_init(UsbCondition *c) { return pthread_cond_init(c, NULL) == 0; }
static void cond_destroy(UsbCondition *c) { (void)pthread_cond_destroy(c); }
static void cond_signal(UsbCondition *c) { (void)pthread_cond_broadcast(c); }
static int cond_wait(UsbCondition *c, UsbMutex *m)
{
    return pthread_cond_wait(c, m) == 0;
}
static uint64_t usb_now_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) return 0;
    return (uint64_t)now.tv_sec * 1000u +
           (uint64_t)now.tv_nsec / 1000000u;
}
static int cond_wait_ms(UsbCondition *c, UsbMutex *m, uint32_t ms)
{
    struct timespec deadline;
    if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) return 0;
    deadline.tv_sec += ms / 1000u;
    deadline.tv_nsec += (long)(ms % 1000u) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) {
        ++deadline.tv_sec;
        deadline.tv_nsec -= 1000000000L;
    }
    const int rc = pthread_cond_timedwait(c, m, &deadline);
    return rc==0 ? 1 : rc==ETIMEDOUT ? 2 : 0;
}
#endif

static void usb_lock_enter(UsbMutex *m)
{
    GT6_PERF_BEGIN(lock_begin);
    lock_enter(m);
    GT6_PERF_END(GT6_PERF_USB_LOCK_WAIT,lock_begin);
}

struct Gt6UsbSync {
    UsbMutex mutex;
    UsbCondition condition;
    Gt6Lv2Usb usb;
    Gt6HleUsb hle;
    int shutdown;
    int explicit_end_seen;
    int recovered_init_pending;
    uint32_t late_init_recovered;
#ifdef GT6_PERF
    Gt6UsbPerfStats perf;
#endif
};

/* All call sites already own the USB mutex. */
static void usb_notify(Gt6UsbSync *ctx)
{
#ifdef GT6_PERF
    ++ctx->perf.signals;
#endif
    cond_signal(&ctx->condition);
}

#ifdef GT6_PERF
void gt6_usb_sync_perf_stats(Gt6UsbSync *ctx,Gt6UsbPerfStats *out)
{
    memset(out,0,sizeof *out);
    if (!ctx) return;
    /* Do not charge observation itself to USB lock-wait telemetry. */
    lock_enter(&ctx->mutex);
    *out=ctx->perf;
    out->queue=ctx->hle.queue_stats;
    lock_leave(&ctx->mutex);
}
#endif

static Gt6UsbSync *create(void)
{
    Gt6UsbSync *ctx = (Gt6UsbSync*)calloc(1, sizeof *ctx);
    if (!ctx) return NULL;
    if (!lock_init(&ctx->mutex)) {
        free(ctx);
        return NULL;
    }
    if (!cond_init(&ctx->condition)) {
        lock_destroy(&ctx->mutex);
        free(ctx);
        return NULL;
    }
    return ctx;
}

Gt6UsbSync *gt6_usb_sync_create(uint8_t *vm, size_t vm_size)
{
    if (!vm || !vm_size) return NULL;
    Gt6UsbSync *ctx = create();
    if (ctx) {
        gt6_lv2_usb_init(&ctx->usb, vm, vm_size);
        gt6_hle_usb_init(&ctx->hle, &ctx->usb);
        ctx->hle.enforce_input_liveness = 1;
    }
    return ctx;
}

Gt6UsbSync *gt6_usb_sync_create_with_guest_io(size_t address_limit,
                                                void *guest_context,
                                                Gt6UsbGuestRead read_guest,
                                                Gt6UsbGuestWrite write_guest)
{
    if (!address_limit || !read_guest || !write_guest) return NULL;
    Gt6UsbSync *ctx = create();
    if (ctx) {
        gt6_lv2_usb_init_with_guest_io(&ctx->usb, address_limit,
                                       guest_context, read_guest, write_guest);
        gt6_hle_usb_init(&ctx->hle, &ctx->usb);
        ctx->hle.enforce_input_liveness = 1;
    }
    return ctx;
}

static Gt6UsbAbiResult unavailable(void)
{
    Gt6UsbAbiResult r = { GT6_LV2_INVALID, 1, 0 };
    return r;
}

Gt6UsbAbiResult gt6_usb_sync_call(Gt6UsbSync *ctx, uint32_t syscall_number,
                                   const uint64_t gpr[32], uint64_t now_ms,
                                   int block_event)
{
    if (!ctx || !gpr) return unavailable();
    usb_lock_enter(&ctx->mutex);
    Gt6UsbAbiResult r;
    if (ctx->shutdown) {
        r=unavailable();
    } else {
        do {
            r=gt6_usb_abi_call(&ctx->usb, syscall_number, gpr, now_ms);
            if (r.must_wait && syscall_number==540 && block_event) {
                /* cond_wait releases the mutex atomically. Producers signal
                 * under that same mutex, preventing lost USB event wakeups. */
                if (!cond_wait(&ctx->condition, &ctx->mutex)) {
                    r=unavailable();
                    break;
                }
                if (ctx->shutdown) {
                    r=unavailable();
                    break;
                }
            } else {
                break;
            }
        } while (1);
        if (syscall_number!=540) usb_notify(ctx);
    }
    lock_leave(&ctx->mutex);
    return r;
}

static int32_t hle_unavailable(Gt6HleUsbOp op)
{
    /* Pointer-returning firmware functions use NULL, never a status code
     * which the caller could interpret as an effective address. */
    return op==GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR ||
           op==GT6_HLE_USB_GET_PRIVATE_DATA ? 0 : (int32_t)0x80110001u;
}

int32_t gt6_usb_sync_hle_call(Gt6UsbSync *ctx, Gt6HleUsbOp op,
                              const uint64_t args[8], uint64_t now_ms)
{
    if (!ctx || !args) return (int32_t)0x80110004u;
    usb_lock_enter(&ctx->mutex);
    const int32_t result = ctx->shutdown ? hle_unavailable(op) :
        gt6_hle_usb_call(&ctx->hle, op, args, now_ms);
    usb_notify(ctx); /* LDD registration / queued transfer done */
    lock_leave(&ctx->mutex);
    return result;
}

int32_t gt6_usb_sync_hle_call_prepared(Gt6UsbSync *ctx,Gt6HleUsbOp op,
    const uint64_t args[8],uint64_t now_ms,Gt6HlePrepareSession prepare,void *opaque)
{
    if (!ctx || !args || !prepare) return (int32_t)0x80110004u;
    GT6_PERF_BEGIN(service_begin);
    usb_lock_enter(&ctx->mutex);
    GT6_PERF_BEGIN(hold_begin);
    int32_t result=hle_unavailable(op);
    if (!ctx->shutdown) {
        const int add=op==GT6_HLE_USB_LDD_ADD || op==GT6_HLE_USB_LDD_ADD2;
        const int late=add && !ctx->hle.initialized && !ctx->explicit_end_seen;
        if (op==GT6_HLE_USB_INIT && ctx->recovered_init_pending && ctx->hle.initialized) {
            /* If Init arrives after the recovered startup, acknowledge
             * that same session once without throwing its registrations away. */
            ctx->recovered_init_pending=0;
            result=0;
        } else if ((op==GT6_HLE_USB_INIT && !ctx->hle.initialized) || late) {
            const uint64_t none[8]={0};
            result=gt6_hle_usb_call(&ctx->hle,GT6_HLE_USB_INIT,none,now_ms);
            if (result==0) {
                const uint32_t page=prepare(opaque);
                if (!page || !gt6_hle_usb_bind_static_descriptors(&ctx->hle,page,59)) {
                    (void)gt6_hle_usb_call(&ctx->hle,GT6_HLE_USB_END,none,now_ms);
                    result=(int32_t)0x80110003u;
                } else {
                    ctx->explicit_end_seen=0;
                    ctx->recovered_init_pending=late;
                    if (late) {
                        ++ctx->late_init_recovered;
                        result=gt6_hle_usb_call(&ctx->hle,op,args,now_ms);
                    }
                }
            }
        } else {
            result=gt6_hle_usb_call(&ctx->hle,op,args,now_ms);
            if (op==GT6_HLE_USB_END && result==0) {
                ctx->explicit_end_seen=1;
                ctx->recovered_init_pending=0;
            }
        }
        usb_notify(ctx);
    }
    GT6_PERF_END(GT6_PERF_USB_HLE_LOCK_HOLD,hold_begin);
    lock_leave(&ctx->mutex);
    GT6_PERF_END(GT6_PERF_USB_HLE_SERVICE,service_begin);
    return result;
}

int gt6_usb_sync_hle_find_ldd(Gt6UsbSync *ctx, uint16_t vid, uint16_t pid,
                              Gt6HleLdd *found)
{
    if (!ctx || !found) return 0;
    usb_lock_enter(&ctx->mutex);
    const int result = !ctx->shutdown &&
        gt6_hle_usb_find_ldd(&ctx->hle, vid, pid, found);
    lock_leave(&ctx->mutex);
    return result;
}

void gt6_usb_sync_hle_live_status(Gt6UsbSync *ctx, Gt6HleLiveStatus *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    if (!ctx) return;
    usb_lock_enter(&ctx->mutex);
    if (!ctx->shutdown) {
        const Gt6HleUsb *hle = &ctx->hle;
        out->initialized=hle->initialized;
        out->wheel_range_deg=ctx->usb.bus.wheel.wheel_range_deg;
        out->late_init_recovered=ctx->late_init_recovered;
        for (unsigned i = 0; i < 8; ++i) {
            const Gt6HleLdd *ldd = &hle->ldds[i];
            if (!ldd->ops_ea) continue;
            out->filters[out->registered_ldds++]=*ldd;
            if (ldd->vendor == GT6_G27_VID &&
                ldd->product_min <= GT6_G27_PID &&
                ldd->product_max >= GT6_G27_PID)
                ++out->matched_g27;
        }
        out->bound_ops_ea = hle->bound_ops_ea;
        out->callback_attached = hle->callback_attached;
        out->callback_pending = hle->callback_pending;
        out->callback_in_flight = hle->callback_in_flight;
        out->callback_kind = (uint8_t)hle->callback.kind;
        out->last_callback_result = hle->last_callback_result;
        out->last_callback_kind = hle->last_callback_kind;
        out->last_callback_seen = hle->last_callback_seen;
        out->done_pending = hle->done_count;
    }
    lock_leave(&ctx->mutex);
}

int gt6_usb_sync_hle_bind_static_descriptors(Gt6UsbSync *ctx,
                                             uint32_t guest_ea, size_t capacity)
{
    if (!ctx) return 0;
    usb_lock_enter(&ctx->mutex);
    const int result = !ctx->shutdown &&
        gt6_hle_usb_bind_static_descriptors(&ctx->hle, guest_ea, capacity);
    lock_leave(&ctx->mutex);
    return result;
}

int gt6_usb_sync_hle_take_callback(Gt6UsbSync *ctx, Gt6HleCallback *job)
{
    if (!ctx || !job) return 0;
    usb_lock_enter(&ctx->mutex);
    const int result = !ctx->shutdown &&
        gt6_hle_usb_take_callback(&ctx->hle, job);
    lock_leave(&ctx->mutex);
    return result;
}

int gt6_usb_sync_hle_complete_callback(Gt6UsbSync *ctx,
                                       const Gt6HleCallback *job, int32_t result)
{
    if (!ctx || !job) return 0;
    usb_lock_enter(&ctx->mutex);
    const int applied = !ctx->shutdown &&
        gt6_hle_usb_complete_callback(&ctx->hle, job, result, usb_now_ms());
    if (applied) usb_notify(ctx); /* PROBE may queue ATTACH */
    lock_leave(&ctx->mutex);
    return applied;
}

int gt6_usb_sync_hle_callback_current(Gt6UsbSync *ctx,
                                      const Gt6HleCallback *job)
{
    if (!ctx || !job) return 0;
    usb_lock_enter(&ctx->mutex);
    const Gt6HleUsb *hle = &ctx->hle;
    const int valid = !ctx->shutdown && hle->initialized &&
        hle->callback_in_flight &&
        hle->callback_generation == job->generation &&
        hle->bound_ops_ea == job->ops_ea &&
        hle->callback.kind == job->kind &&
        hle->callback.opd_ea == job->opd_ea;
    lock_leave(&ctx->mutex);
    return valid;
}

unsigned gt6_usb_sync_hle_pump_callbacks(Gt6UsbSync *ctx,
                                         Gt6HleGuestInvoker invoke,
                                         void *opaque, unsigned max_jobs)
{
    if (!ctx || !invoke) return 0;
    if (max_jobs > 4) max_jobs = 4;
    unsigned executed = 0;
    for (; executed < max_jobs; ++executed) {
        Gt6HleCallback job;
        if (!gt6_usb_sync_hle_take_callback(ctx, &job)) break;
        /* Unplug/unregister may have invalidated a dequeued callback
         * before the worker reached the actual guest invocation. */
        if (!gt6_usb_sync_hle_callback_current(ctx, &job)) continue;
        int32_t guest_result = -1;
        /* No USB lock is held here; safe for a guest callback to re-enter
         * HLE USB or alter the wheel connection state. */
        const int invoked = invoke(opaque, job.opd_ea, job.device_id,
                                   &guest_result);
        (void)gt6_usb_sync_hle_complete_callback(ctx, &job,
                                                  invoked ? guest_result : -1);
        if (!invoked) { ++executed; break; }
    }
    return executed;
}

int gt6_usb_sync_hle_take_done(Gt6UsbSync *ctx, Gt6HleDone *job)
{
    if (!ctx || !job) return 0;
    usb_lock_enter(&ctx->mutex);
    const int taken = !ctx->shutdown &&
        gt6_hle_usb_take_done(&ctx->hle, job, usb_now_ms());
    lock_leave(&ctx->mutex);
    return taken;
}

int gt6_usb_sync_hle_done_current(Gt6UsbSync *ctx,
                                  const Gt6HleDone *job)
{
    if (!ctx || !job) return 0;
    usb_lock_enter(&ctx->mutex);
    const Gt6HleUsb *hle = &ctx->hle;
    int valid = !ctx->shutdown && hle->initialized &&
        ctx->usb.bus.connected &&
        hle->done_generation == job->generation;
    if (valid) {
        valid = 0;
        for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i)
            if (hle->opened[i] && hle->opened[i] == job->pipe_id) {
                valid = 1;
                break;
            }
    }
    lock_leave(&ctx->mutex);
    return valid;
}

unsigned gt6_usb_sync_hle_pump_done(Gt6UsbSync *ctx,
                                    Gt6HleDoneInvoker invoke,
                                    void *opaque, unsigned max_jobs)
{
    if (!ctx || !invoke) return 0;
    if (max_jobs > GT6_HLE_DONE_CAPACITY) max_jobs = GT6_HLE_DONE_CAPACITY;
    unsigned executed = 0;
    for (; executed < max_jobs; ++executed) {
        Gt6HleDone job;
        if (!gt6_usb_sync_hle_take_done(ctx, &job)) break;
        /* ClosePipe/End/unplug can race a ticket already taken by this
         * worker. Do not invoke its guest OPD if it has become obsolete. */
        if (!gt6_usb_sync_hle_done_current(ctx, &job)) continue;
        /* Guest code runs WITHOUT the USB mutex, allowing callback code to
         * re-enter cellUsbd. Missing executors never fake a completion. */
#ifdef GT6_PERF
        const uint64_t done_begin=gt6_perf_stamp();
        if (job.deferred_input) {
            static uint64_t previous_in;
            if (previous_in) gt6_perf_record(GT6_PERF_USB_IN_GAP,previous_in,done_begin);
            previous_in=done_begin;
        }
#endif
        const int invoked=invoke(opaque,job.opd_ea,job.result,job.count,job.guest_arg);
#ifdef GT6_PERF
        const Gt6PerfMetric done_metric=job.deferred_input ? GT6_PERF_USB_DONE_IN :
            job.interrupt_out ? GT6_PERF_USB_DONE_OUT : GT6_PERF_USB_DONE_CONTROL;
        gt6_perf_record(done_metric,done_begin,gt6_perf_stamp());
#endif
        if (!invoked) {
            ++executed;
            break;
        }
    }
    return executed;
}

int gt6_usb_sync_hle_wait_work(Gt6UsbSync *ctx)
{
    if (!ctx) return 0;
    usb_lock_enter(&ctx->mutex);
    while (!ctx->shutdown) {
        if (ctx->hle.initialized && ctx->hle.callback_pending) break;
        const uint64_t now = usb_now_ms();
        const uint32_t retry = gt6_hle_usb_probe_retry_delay_ms(&ctx->hle,now);
        const uint32_t done = gt6_hle_usb_done_delay_ms(&ctx->hle,now);
        const uint32_t delay = retry<done ? retry : done;
        if (delay == 0) break;
        /* Wait until the next 2-ms interrupt-IN completion, but wake early
         * for detach/attach/new OUT work. A static IN completion must not
         * generate a 500-kHz PPU callback loop. */
        GT6_PERF_BEGIN(wait_begin);
#ifdef GT6_PERF
        if (delay==UINT32_MAX) ++ctx->perf.waits_idle;
        else ++ctx->perf.waits_timed;
#endif
        const int woke=delay == UINT32_MAX ?
              cond_wait(&ctx->condition, &ctx->mutex) :
              cond_wait_ms(&ctx->condition, &ctx->mutex, delay);
        GT6_PERF_END(GT6_PERF_USB_COND_WAIT,wait_begin);
#ifdef GT6_PERF
        if (woke==1) ++ctx->perf.wakes_signal;
        else if (woke==2) ++ctx->perf.wakes_timeout;
        else ++ctx->perf.wakes_error;
#endif
        if (!woke) {
            lock_leave(&ctx->mutex);
            return 0;
        }
    }
    const int ready = !ctx->shutdown;
    lock_leave(&ctx->mutex);
    return ready;
}

void gt6_usb_sync_set_connected(Gt6UsbSync *ctx, int connected)
{
    if (!ctx) return;
    usb_lock_enter(&ctx->mutex);
    if (!ctx->shutdown) {
        gt6_lv2_usb_set_connected(&ctx->usb, connected);
        gt6_hle_usb_connection_changed(&ctx->hle, connected);
        usb_notify(ctx);
    }
    lock_leave(&ctx->mutex);
}

int gt6_usb_sync_connect_motor(Gt6UsbSync *ctx, Gt6FfbPump *pump, int arm)
{
    if (!ctx || !pump) return GT6_PUMP_FAULT;
    usb_lock_enter(&ctx->mutex);
    int result = GT6_PUMP_FAULT;
    if (!ctx->shutdown && !ctx->usb.bus.connected) {
        gt6_lv2_usb_set_connected(&ctx->usb, 1);
        result = gt6_ffb_pump_enable(pump, &ctx->usb.bus.wheel.ffb, arm);
        gt6_hle_usb_connection_changed(&ctx->hle, 1);
        usb_notify(ctx);
    }
    lock_leave(&ctx->mutex);
    return result;
}

void gt6_usb_sync_set_input(Gt6UsbSync *ctx, const Gt6G27Input *input)
{
    if (!ctx || !input) return;
    usb_lock_enter(&ctx->mutex);
    if (!ctx->shutdown) {
#ifdef GT6_USB_COALESCE
        const uint64_t now=usb_now_ms();
        const uint32_t before=gt6_hle_usb_done_delay_ms(&ctx->hle,now);
        gt6_lv2_usb_set_input(&ctx->usb,input);
        gt6_hle_usb_note_host_input(&ctx->hle,now);
        /* New sample can turn an 8-ms keepalive into a 2-ms changed
         * frame. Wake only if the next deadline moved earlier. */
        if (gt6_hle_usb_done_delay_ms(&ctx->hle,now)<before)
            usb_notify(ctx);
#else
        gt6_lv2_usb_set_input(&ctx->usb, input);
        gt6_hle_usb_note_host_input(&ctx->hle, usb_now_ms());
#endif
    }
    lock_leave(&ctx->mutex);
}

int gt6_usb_sync_ffb_enable(Gt6UsbSync *ctx, Gt6FfbPump *pump, int enable)
{
    if (!ctx || !pump) return GT6_PUMP_FAULT;
    usb_lock_enter(&ctx->mutex);
    const int can_arm = !ctx->shutdown && ctx->usb.bus.connected;
    const int result = gt6_ffb_pump_enable(pump, &ctx->usb.bus.wheel.ffb,
                                           enable && can_arm);
    lock_leave(&ctx->mutex);
    return result;
}

void gt6_usb_sync_ffb_set_gain(Gt6UsbSync *ctx, float gain)
{
    if (!ctx) return;
    usb_lock_enter(&ctx->mutex);
    if (!ctx->shutdown) gt6_ffb_set_gain(&ctx->usb.bus.wheel.ffb, gain);
    lock_leave(&ctx->mutex);
}

void gt6_usb_sync_ffb_set_watchdog(Gt6UsbSync *ctx, uint32_t milliseconds)
{
    if (!ctx) return;
    usb_lock_enter(&ctx->mutex);
    if (!ctx->shutdown) gt6_ffb_set_watchdog(&ctx->usb.bus.wheel.ffb, milliseconds);
    lock_leave(&ctx->mutex);
}

int gt6_usb_sync_ffb_tick(Gt6UsbSync *ctx, Gt6FfbPump *pump,
                           float position, float velocity, uint64_t now_ms)
{
    if (!ctx || !pump) return GT6_PUMP_FAULT;
    usb_lock_enter(&ctx->mutex);
    const int active = !ctx->shutdown && ctx->usb.bus.connected;
    const float scale = pump->native_mode ?
        gt6_vusb_g27_range_scale(&ctx->usb.bus.wheel) : 1.f;
    Gt6Ffb snap;
    if (active) {
        snap = ctx->usb.bus.wheel.ffb;
    } else {
        gt6_ffb_enable(&ctx->usb.bus.wheel.ffb, 0);
    }
    lock_leave(&ctx->mutex);

    if (!active) {
        gt6_ffb_pump_emergency_stop(pump, NULL);
        return pump->faulted ? GT6_PUMP_FAULT : GT6_PUMP_IDLE;
    }

    /* Phase 1 wheel sampling captures now_ms before releasing pad_lock; the
     * 125 Hz guest liblgff thread can stamp a newer last_report_ms before
     * Phase 2 snapshots FFB state. Clamp forward so a fresh burst never
     * triggers a spurious force_zero() / SDL_HapticStopEffect(). */
    if (snap.received && now_ms < snap.last_report_ms)
        now_ms = snap.last_report_ms;

    /* Call the motor backend outside ctx->mutex so synchronous DirectInput
     * or HID-PID I/O (2-15 ms) never stalls guest USB transfers or GT6's
     * main thread waiting on liblgff_sem. */
    const int result = gt6_ffb_pump_tick_snapshot(
        pump, &snap, position * scale, velocity * scale, now_ms);
    if (result == GT6_PUMP_FAULT) {
        usb_lock_enter(&ctx->mutex);
        gt6_ffb_enable(&ctx->usb.bus.wheel.ffb, 0);
        lock_leave(&ctx->mutex);
    }
    return result;
}

uint64_t gt6_usb_sync_last_ffb_report_ms(Gt6UsbSync *ctx)
{
    if (!ctx) return 0;
    usb_lock_enter(&ctx->mutex);
    const uint64_t result = ctx->usb.bus.connected && ctx->usb.bus.wheel.ffb.received ?
                            ctx->usb.bus.wheel.ffb.last_report_ms : 0;
    lock_leave(&ctx->mutex);
    return result;
}

void gt6_usb_sync_ffb_status(Gt6UsbSync *ctx, uint32_t *accepted,
                              uint32_t *unsupported, uint8_t *command,
                              uint8_t *type, uint8_t *playing_mask)
{
    if (!ctx) return;
    usb_lock_enter(&ctx->mutex);
    const Gt6Ffb *ffb=&ctx->usb.bus.wheel.ffb;
    if (accepted) *accepted=ffb->accepted_reports;
    if (unsupported) *unsupported=ffb->unsupported_reports;
    if (command) *command=ffb->last_command;
    if (type) *type=ffb->last_force_type;
    if (playing_mask) {
        uint8_t mask=0;
        for (unsigned i=0;i<GT6_FFB_SLOT_COUNT;i++)
            if (ffb->slots[i].playing) mask|=(uint8_t)(1u<<i);
        *playing_mask=mask;
    }
    lock_leave(&ctx->mutex);
}

void gt6_usb_sync_shutdown(Gt6UsbSync *ctx)
{
    if (!ctx) return;
    usb_lock_enter(&ctx->mutex);
    if (!ctx->shutdown) {
        ctx->shutdown=1;
        const uint64_t noargs[8] = {0};
        (void)gt6_hle_usb_call(&ctx->hle, GT6_HLE_USB_END, noargs, 0);
        gt6_lv2_usb_set_connected(&ctx->usb, 0);
        usb_notify(ctx);
    }
    lock_leave(&ctx->mutex);
}

void gt6_usb_sync_destroy(Gt6UsbSync *ctx)
{
    if (!ctx) return;
    /* Do not destroy before any existing guest/host caller threads exit. */
    gt6_usb_sync_shutdown(ctx);
    cond_destroy(&ctx->condition);
    lock_destroy(&ctx->mutex);
    free(ctx);
}
