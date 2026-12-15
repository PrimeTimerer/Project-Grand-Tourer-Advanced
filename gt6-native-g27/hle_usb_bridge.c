/* SPDX-License-Identifier: MIT */
#include "hle_usb_bridge.h"
#include "perf_metrics.h"
#include <string.h>

/* Actual PS3 libusbd error ABI: independent PS3DK cell/usbd/error.h.
 * The current ps3recomp cellUsbd.h stub INCORRECTLY names several values. */
#define HLE_OK          ((int32_t)0)
#define HLE_NOINIT      ((int32_t)0x80110001u)
#define HLE_BUSY        ((int32_t)0x80110002u) /* ALREADY_INITIALIZED */
#define HLE_BADARG      ((int32_t)0x80110004u) /* INVALID_PARAM */
#define HLE_BAD_TRANSFER ((int32_t)0x80110005u)
#define HLE_LDD_FULL     ((int32_t)0x80110007u)
#define HLE_PIPE_FULL    ((int32_t)0x8011000Bu)
#define HLE_IOREQ_FULL   ((int32_t)0x8011000Eu)
#define HLE_DUPLICATE   ((int32_t)0x80110006u) /* LDD_ALREADY_REGISTERED */
#define HLE_NO_LDD      ((int32_t)0x80110009u) /* LDD_NOT_FOUND */
#define HLE_NODEVICE    ((int32_t)0x8011000Au) /* DEVICE_NOT_FOUND */
#define HLE_NOPIPE      ((int32_t)0x8011000Du) /* PIPE_NOT_FOUND */
#define HLE_TRANSFER    ((int32_t)0x801100FFu) /* FATAL: fail-closed */

static void be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t read_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

static int guest_range(const Gt6Lv2Usb *usb, uint32_t ea, size_t len)
{
    return usb && ea >= 0x10000u && len <= usb->vm_size &&
           (uint64_t)ea + len <= usb->vm_size &&
           (uint64_t)ea + len <= UINT32_MAX;
}

static int guest_read(const Gt6Lv2Usb *usb, uint32_t ea, void *data, size_t len)
{
    if (!guest_range(usb, ea, len)) return 0;
    if (usb->guest_read) return usb->guest_read(usb->guest_context, ea, data, len) == 0;
    if (!usb->vm) return 0;
    memcpy(data, usb->vm + ea, len);
    return 1;
}

static int guest_write(const Gt6Lv2Usb *usb, uint32_t ea, const void *data, size_t len)
{
    if (!guest_range(usb, ea, len)) return 0;
    if (usb->guest_write) return usb->guest_write(usb->guest_context, ea, data, len) == 0;
    if (!usb->vm) return 0;
    memcpy(usb->vm + ea, data, len);
    return 1;
}

static int32_t write_count(Gt6HleUsb *hle, uint32_t ea, uint32_t n)
{
    uint8_t bytes[4];
    if (!ea) return HLE_OK; /* transferred pointer is optional */
    be32(bytes, n);
    return guest_write(hle->usb, ea, bytes, sizeof bytes) ? HLE_OK : HLE_BADARG;
}

static int known_pipe(const Gt6HleUsb *hle, uint32_t id)
{
    if (!hle || !id) return 0;
    for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i)
        if (hle->opened[i] == id) return 1;
    return 0;
}

#ifdef GT6_PERF
static unsigned queued_kind(const Gt6HleDone *job)
{
    return job->deferred_input ? GT6_QUEUE_IN :
           job->interrupt_out ? GT6_QUEUE_OUT : GT6_QUEUE_CONTROL;
}

static void note_canceled(Gt6HleUsb *hle,const Gt6HleDone *job)
{
    unsigned kind=queued_kind(job);
    ++hle->queue_stats.canceled[kind];
    --hle->queue_stats.pending[kind];
}
#endif

static void clear_done(Gt6HleUsb *hle)
{
#ifdef GT6_PERF
    for (unsigned i=0;i<hle->done_count;i++)
        note_canceled(hle,&hle->done[(hle->done_head+i)%GT6_HLE_DONE_CAPACITY]);
#endif
    ++hle->done_generation;
    hle->done_head = 0;
    hle->done_count = 0;
    memset(hle->done, 0, sizeof hle->done);
    memset(hle->next_interrupt_in_ms, 0, sizeof hle->next_interrupt_in_ms);
#if defined(GT6_PERF) || defined(GT6_USB_COALESCE)
    memset(hle->last_in,0,sizeof hle->last_in);
#endif
}

static void cancel_done_for_pipe(Gt6HleUsb *hle, uint32_t pipe)
{
    /* Closing EP0 must not silently discard an unrelated pending interrupt
     * completion. Repack this tiny fixed ring in FIFO order under USB lock. */
    Gt6HleDone retained[GT6_HLE_DONE_CAPACITY];
    uint8_t count = 0;
    for (unsigned i = 0; i < hle->done_count; ++i) {
        const Gt6HleDone *job = &hle->done[(hle->done_head + i) %
                                             GT6_HLE_DONE_CAPACITY];
        if (job->pipe_id != pipe) retained[count++] = *job;
#ifdef GT6_PERF
        else note_canceled(hle,job);
#endif
    }
    memset(hle->done, 0, sizeof hle->done);
    memcpy(hle->done, retained, (size_t)count * sizeof retained[0]);
    hle->done_head = 0;
    hle->done_count = count;
}

static int completion_slot_available(const Gt6HleUsb *hle,int deferred_input)
{
    unsigned count=0;
    for (unsigned i=0;i<hle->done_count;i++) {
        const Gt6HleDone *job=&hle->done[(hle->done_head+i)%GT6_HLE_DONE_CAPACITY];
        if (!!job->deferred_input==!!deferred_input) ++count;
    }
    /* GT5 reserves eight interrupt reads separately from 64 control/OUT
     * requests. A busy steering stream must never starve FFB completions. */
    return count<(deferred_input ? GT6_HLE_IN_CAPACITY : GT6_HLE_CONTROL_OUT_CAPACITY);
}

static int input_is_stale(const Gt6HleUsb *hle,uint64_t now_ms)
{
    return hle->enforce_input_liveness &&
        (!hle->host_input_observed || now_ms < hle->last_host_input_ms ||
         now_ms-hle->last_host_input_ms>GT6_HLE_INPUT_STALE_MS);
}

static Gt6UsbStatus sample_deferred_input(const Gt6HleUsb *hle,
                                        const Gt6HleDone *done,
                                        uint8_t *input,size_t *length,uint64_t now_ms)
{
    if (input_is_stale(hle,now_ms)) {
        Gt6VirtualG27 neutral;
        gt6_vusb_g27_init(&neutral);
        neutral.wheel_range_deg=hle->usb->bus.wheel.wheel_range_deg;
        return gt6_vusb_g27_interrupt_in(&neutral,GT6_G27_EP_IN,input,
                                         done->input_capacity,length);
    }
    return gt6_wheel_bus_interrupt_in(&hle->usb->bus,done->pipe_id,input,
                                      done->input_capacity,length);
}

#if defined(GT6_PERF) || defined(GT6_USB_COALESCE)
static int input_pipe_index(const Gt6HleUsb *hle,uint32_t pipe)
{
    for (unsigned i=0;i<GT6_WHEEL_BUS_PIPES;i++)
        if (hle->opened[i]==pipe) return (int)i;
    return -1;
}

static int same_input_report(const Gt6HleUsb *hle,int slot,const uint8_t *report,size_t length)
{
    if (slot<0 || !hle->last_in[slot].valid ||
        hle->last_in[slot].size!=length) return 0;
    for (size_t i=0;i<length;i++)
        if (hle->last_in[slot].bytes[i]!=report[i]) return 0;
    return 1;
}
#endif

#ifdef GT6_USB_COALESCE
/* An experimental rate policy. Never discard an accepted ticket; preserve
 * FIFO per IN pipe, and keep OUT/EP0 independent. The interval is measured
 * from the actual previous completion frame so late wakeups cannot burst. */
static uint64_t effective_ready_ms(const Gt6HleUsb *hle,unsigned index,uint64_t now_ms)
{
    const Gt6HleDone *entry=&hle->done[(hle->done_head+index)%GT6_HLE_DONE_CAPACITY];
    if (!entry->deferred_input) return entry->ready_ms;
    for (unsigned i=0;i<index;i++) {
        const Gt6HleDone *earlier=&hle->done[(hle->done_head+i)%GT6_HLE_DONE_CAPACITY];
        if (earlier->deferred_input && earlier->pipe_id==entry->pipe_id) return UINT64_MAX;
    }
    const int slot=input_pipe_index(hle,entry->pipe_id);
    if (slot<0 || !hle->last_in[slot].valid) return entry->ready_ms;
    uint8_t report[GT6_G27_INPUT_LEN];
    size_t length=0;
    const int same=sample_deferred_input(hle,entry,report,&length,now_ms)==GT6_USB_OK &&
                         same_input_report(hle,slot,report,length);
    const uint64_t interval=same ? 8u : 2u;
    const uint64_t last=hle->last_in[slot].when_ms;
    const uint64_t next=last<=UINT64_MAX-interval ? last+interval : UINT64_MAX;
    return next>entry->ready_ms ? next : entry->ready_ms;
}
#endif

uint32_t gt6_hle_usb_done_delay_ms(const Gt6HleUsb *hle, uint64_t now_ms)
{
    if (!hle || !hle->initialized || !hle->usb ||
        !hle->usb->bus.connected || !hle->done_count) return UINT32_MAX;
    /* USB pipes are independent: an IN waiting for its frame must not
     * hold back a ready EP0 or OUT completion behind it in FIFO order. */
    uint64_t next_ms = UINT64_MAX;
    for (unsigned i = 0; i < hle->done_count; ++i) {
#ifdef GT6_USB_COALESCE
        const uint64_t ready=effective_ready_ms(hle,i,now_ms);
#else
        const uint64_t ready=hle->done[(hle->done_head+i)%GT6_HLE_DONE_CAPACITY].ready_ms;
#endif
        if (ready<=now_ms) return 0;
        if (ready<next_ms) next_ms=ready;
    }
    const uint64_t delay = next_ms - now_ms;
    return delay >= UINT32_MAX ? UINT32_MAX-1u : (uint32_t)delay;
}

int gt6_hle_usb_take_done(Gt6HleUsb *hle, Gt6HleDone *done,
                          uint64_t now_ms)
{
    if (!done || gt6_hle_usb_done_delay_ms(hle, now_ms) != 0) return 0;
    for (unsigned i = 0; i < hle->done_count; ++i) {
        const unsigned at = (hle->done_head + i) % GT6_HLE_DONE_CAPACITY;
#ifdef GT6_USB_COALESCE
        const uint64_t ready=effective_ready_ms(hle,i,now_ms);
#else
        const uint64_t ready=hle->done[at].ready_ms;
#endif
        if (ready>now_ms) continue;
        *done = hle->done[at];
#ifdef GT6_PERF
        const unsigned kind=queued_kind(done);
        ++hle->queue_stats.taken[kind];
        --hle->queue_stats.pending[kind];
        if (done->deferred_input) {
            if (now_ms>ready) {
                const uint64_t late=now_ms-ready;
                ++hle->queue_stats.in_late_count;
                if (late>hle->queue_stats.in_late_max_ms)
                    hle->queue_stats.in_late_max_ms=late;
            }
            if (input_is_stale(hle,now_ms)) ++hle->queue_stats.in_stale_neutral;
        }
#endif
        /* Keep the relative order of remaining transfers. Tiny fixed queue
         * (bounded), so compacting is cheaper and simpler than a second heap. */
        for (unsigned j = i + 1; j < hle->done_count; ++j) {
            const unsigned dst = (hle->done_head + j - 1) %
                                 GT6_HLE_DONE_CAPACITY;
            const unsigned src = (hle->done_head + j) %
                                 GT6_HLE_DONE_CAPACITY;
            hle->done[dst] = hle->done[src];
        }
        const unsigned tail = (hle->done_head + hle->done_count - 1) %
                              GT6_HLE_DONE_CAPACITY;
        memset(&hle->done[tail], 0, sizeof hle->done[tail]);
        --hle->done_count;
        if (done->deferred_input) {
            /* The USB host samples the wheel on the polling frame, not at
             * transfer submission. The caller holds the shared USB lock:
             * G29 input updates cannot race this read of the virtual G27. */
            uint8_t input[64];
            size_t length = 0;
            const Gt6UsbStatus status=sample_deferred_input(hle,done,input,&length,now_ms);
            if (status == GT6_USB_OK &&
                length <= done->input_capacity &&
                (!length || guest_write(hle->usb, done->input_ea,
                                        input, length))) {
                done->result = HLE_OK;
                done->count = (int32_t)length;
#if defined(GT6_PERF) || defined(GT6_USB_COALESCE)
                const int slot=input_pipe_index(hle,done->pipe_id);
                if (slot>=0 && length<=GT6_G27_INPUT_LEN) {
                    const int identical=same_input_report(hle,slot,input,length);
                    GT6_PERF_EVENT(identical ? GT6_PERF_USB_IN_UNCHANGED : GT6_PERF_USB_IN_CHANGED);
                    (void)identical;
                    memcpy(hle->last_in[slot].bytes,input,length);
                    hle->last_in[slot].size=(uint8_t)length;
                    hle->last_in[slot].when_ms=now_ms;
                    hle->last_in[slot].valid=1;
                }
#endif
            } else {
                /* A disconnected pipe or an invalidated guest buffer must
                 * not generate an apparent successful input transfer. */
                done->result = status == GT6_USB_UNSUPPORTED ? 4 : HLE_TRANSFER;
                done->count = 0;
#ifdef GT6_PERF
                ++hle->queue_stats.in_write_failed;
#endif
            }
        }
        return 1;
    }
    return 0;
}

void gt6_hle_usb_init(Gt6HleUsb *hle, Gt6Lv2Usb *usb)
{
    if (!hle) return;
    memset(hle, 0, sizeof *hle);
    hle->usb = usb;
}

void gt6_hle_usb_note_host_input(Gt6HleUsb *hle, uint64_t now_ms)
{
    if (!hle || !hle->initialized) return;
    hle->last_host_input_ms = now_ms;
    hle->host_input_observed = 1;
}

int gt6_hle_usb_find_ldd(const Gt6HleUsb *hle, uint16_t vid, uint16_t pid,
                         Gt6HleLdd *found)
{
    if (!hle || !hle->initialized || !found) return 0;
    for (unsigned i = 0; i < 8; ++i) {
        const Gt6HleLdd *ldd = &hle->ldds[i];
        if (ldd->ops_ea && ldd->vendor == vid &&
            pid >= ldd->product_min && pid <= ldd->product_max) {
            *found = *ldd;
            return 1;
        }
    }
    return 0;
}

static void clear_callback_session(Gt6HleUsb *hle)
{
    ++hle->callback_generation;
    hle->bound_ops_ea = 0;
    hle->bound_probe_ea = 0;
    hle->bound_attach_ea = 0;
    hle->bound_detach_ea = 0;
    hle->callback_pending = 0;
    hle->callback_in_flight = 0;
    hle->callback_attached = 0;
    hle->probe_retry_ms = 0;
    memset(&hle->callback, 0, sizeof hle->callback);
}

static void stage_callback(Gt6HleUsb *hle, Gt6HleCallbackKind kind,
                           uint32_t opd_ea)
{
    hle->callback.kind = kind;
    hle->callback.opd_ea = opd_ea;
    hle->callback.ops_ea = hle->bound_ops_ea;
    hle->callback.device_id = GT6_WHEEL_BUS_DEVICE_ID;
    hle->callback.generation = hle->callback_generation;
    hle->callback_pending = 1;
    hle->callback_in_flight = 0;
}

static void stage_probe_if_matching(Gt6HleUsb *hle)
{
    if (!hle->initialized || !hle->usb->bus.connected || hle->bound_ops_ea)
        return;
    const Gt6HleLdd *chosen=NULL;
    unsigned chosen_slot=0;
    /* Prefer a different driver after rejection, not another filter for
     * the same driver. If none exists, retry the original after backoff. */
    for (unsigned pass=0;pass<2 && !chosen;pass++) {
        for (unsigned n=0;n<8;n++) {
            const unsigned i=(hle->probe_cursor+n)%8;
            const Gt6HleLdd *entry=&hle->ldds[i];
            if (entry->ops_ea && entry->vendor==GT6_G27_VID &&
                GT6_G27_PID>=entry->product_min && GT6_G27_PID<=entry->product_max &&
                (pass || entry->ops_ea!=hle->last_rejected_ops_ea)) {
                chosen=entry;
                chosen_slot=i;
                break;
            }
        }
    }
    if (!chosen) return;
    hle->probe_cursor=(uint8_t)((chosen_slot+1)%8);
    ++hle->callback_generation;
    hle->probe_retry_ms=0;
    hle->bound_ops_ea=chosen->ops_ea;
    hle->bound_probe_ea=chosen->probe_ea;
    hle->bound_attach_ea=chosen->attach_ea;
    hle->bound_detach_ea=chosen->detach_ea;
    /* GT5 permits an optional probe. Only a real ATTACH success can
     * set callback_attached, regardless of presence of a probe. */
    if (chosen->probe_ea)
        stage_callback(hle,GT6_HLE_CALLBACK_PROBE,chosen->probe_ea);
    else
        stage_callback(hle,GT6_HLE_CALLBACK_ATTACH,chosen->attach_ea);
}

uint32_t gt6_hle_usb_probe_retry_delay_ms(Gt6HleUsb *hle, uint64_t now_ms)
{
    if (!hle || !hle->probe_retry_ms) return UINT32_MAX;
    Gt6HleLdd ldd;
    if (!hle->initialized || !hle->usb->bus.connected || hle->bound_ops_ea ||
        !gt6_hle_usb_find_ldd(hle,GT6_G27_VID,GT6_G27_PID,&ldd)) {
        hle->probe_retry_ms=0;
        return UINT32_MAX;
    }
    if (now_ms>=hle->probe_retry_ms) {
        hle->probe_retry_ms=0;
        stage_probe_if_matching(hle);
        return hle->callback_pending ? 0 : UINT32_MAX;
    }
    return (uint32_t)(hle->probe_retry_ms-now_ms);
}

static int32_t close_all(Gt6HleUsb *hle);

static void detach_or_clear(Gt6HleUsb *hle)
{
    clear_done(hle);
    gt6_ffb_reset_effects(&hle->usb->bus.wheel.ffb);
    /* Keep the old detach notification if the physical wheel bounces
     * through another connection change before its driver has finished. */
    if (hle->callback.kind==GT6_HLE_CALLBACK_DETACH &&
        (hle->callback_pending || hle->callback_in_flight)) return;
    const int need_detach = hle->callback_attached && hle->bound_detach_ea;
    const uint32_t ops = hle->bound_ops_ea, detach = hle->bound_detach_ea;
    clear_callback_session(hle); /* invalidate any in-flight PROBE/ATTACH */
    if (need_detach) {
        hle->bound_ops_ea = ops;
        hle->bound_detach_ea = detach;
        stage_callback(hle, GT6_HLE_CALLBACK_DETACH, detach);
    } else {
        close_all(hle);
        hle->private_data_ea = 0;
    }
}

void gt6_hle_usb_connection_changed(Gt6HleUsb *hle, int connected)
{
    if (!hle || !hle->initialized) return;
    if (hle->last_connected == !!connected) return;
    hle->last_connected = !!connected;
    if (!connected) {
        hle->host_input_observed = 0;
        hle->probe_cursor=0;
        hle->last_rejected_ops_ea=0;
        /* The bus has already invalidated every generation. Mirror it in
         * HLE so reconnect cannot exhaust opened[] with stale pipe IDs. */
        close_all(hle);
        detach_or_clear(hle);
    }
    else stage_probe_if_matching(hle);
}

int gt6_hle_usb_take_callback(Gt6HleUsb *hle, Gt6HleCallback *job)
{
    if (!hle || !job || !hle->callback_pending || hle->callback_in_flight)
        return 0;
    *job = hle->callback;
    hle->callback_pending = 0;
    hle->callback_in_flight = 1;
    return 1;
}

int gt6_hle_usb_complete_callback(Gt6HleUsb *hle,
                                   const Gt6HleCallback *job, int32_t result, uint64_t now_ms)
{
    if (!hle || !job || !hle->callback_in_flight ||
        job->generation != hle->callback_generation ||
        job->ops_ea != hle->bound_ops_ea ||
        job->kind != hle->callback.kind ||
        job->opd_ea != hle->callback.opd_ea) return 0;
    hle->callback_in_flight = 0;
    hle->last_callback_result = result;
    hle->last_callback_kind = (uint8_t)job->kind;
    hle->last_callback_seen = 1;
    if (job->kind == GT6_HLE_CALLBACK_PROBE && result == 0 &&
        hle->usb->bus.connected && hle->initialized) {
        stage_callback(hle, GT6_HLE_CALLBACK_ATTACH, hle->bound_attach_ea);
    } else if (job->kind == GT6_HLE_CALLBACK_ATTACH && result == 0 &&
               hle->usb->bus.connected && hle->initialized) {
        hle->callback_attached = 1;
        memset(&hle->callback, 0, sizeof hle->callback);
    } else if (job->kind == GT6_HLE_CALLBACK_DETACH) {
        close_all(hle);
        clear_done(hle);
        gt6_ffb_reset_effects(&hle->usb->bus.wheel.ffb);
        hle->private_data_ea = 0;
        clear_callback_session(hle);
        stage_probe_if_matching(hle); /* physical G29 may have reappeared */
    } else {
        /* A failed attach may already have opened pipes or queued I/O.
         * Clear that session before allowing another real enumeration. */
        close_all(hle);
        clear_done(hle);
        gt6_ffb_reset_effects(&hle->usb->bus.wheel.ffb);
        hle->private_data_ea = 0;
        clear_callback_session(hle);
        hle->last_rejected_ops_ea=job->ops_ea;
        if (hle->initialized && hle->usb->bus.connected)
            hle->probe_retry_ms = now_ms+2000u;
    }
    return 1;
}

int gt6_hle_usb_bind_static_descriptors(Gt6HleUsb *hle, uint32_t ea,
                                        size_t capacity)
{
    enum { DEV_LEN = 18, CFG_LEN = 41, TOTAL_LEN = DEV_LEN + CFG_LEN };
    if (!hle || !hle->usb || !hle->initialized || capacity < TOTAL_LEN ||
        !guest_range(hle->usb, ea, TOTAL_LEN)) return 0;
    /* Reuse the exact virtual device USB descriptors; no copied static data. */
    uint8_t raw[TOTAL_LEN];
    size_t n = 0;
    if (gt6_vusb_g27_descriptor(1, 0, raw, DEV_LEN, &n) != GT6_USB_OK ||
        n != DEV_LEN ||
        gt6_vusb_g27_descriptor(2, 0, raw + DEV_LEN, CFG_LEN, &n) != GT6_USB_OK ||
        n != CFG_LEN || !guest_write(hle->usb, ea, raw, sizeof raw)) return 0;
    hle->static_descriptors_ea = ea;
    hle->static_descriptors_size = TOTAL_LEN;
    return 1;
}

static uint32_t scan_static_descriptor(const Gt6HleUsb *hle,
                                       uint32_t previous, uint8_t type)
{
    if (!hle || !hle->static_descriptors_ea || !hle->usb->bus.connected)
        return 0;
    const uint32_t ea = hle->static_descriptors_ea;
    const unsigned size = hle->static_descriptors_size;
    int after_previous = (previous == 0);
    for (unsigned at = 0; at < size;) {
        uint8_t hdr[2];
        if (!guest_read(hle->usb, ea + at, hdr, sizeof hdr) || hdr[0] < 2 ||
            (unsigned)hdr[0] > size - at) return 0;
        if (after_previous && hdr[1] == type) return ea + at;
        if (previous == ea + at) after_previous = 1;
        at += hdr[0];
    }
    return 0;
}

static int32_t close_all(Gt6HleUsb *hle)
{
    for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i) {
        if (hle->opened[i]) {
            (void)gt6_wheel_bus_close(&hle->usb->bus, hle->opened[i]);
            hle->opened[i] = 0;
        }
    }
    return HLE_OK;
}

int32_t gt6_hle_usb_call(Gt6HleUsb *hle, Gt6HleUsbOp op,
                         const uint64_t a[8], uint64_t now_ms)
{
    if (!hle || !hle->usb || !a) return HLE_BADARG;
    Gt6WheelBus *bus = &hle->usb->bus;
    if (op == GT6_HLE_USB_INIT) {
        if (hle->initialized) return HLE_BUSY;
        memset(hle->ldds, 0, sizeof hle->ldds);
        hle->last_callback_result = 0;
        hle->last_callback_kind = 0;
        hle->last_callback_seen = 0;
        hle->probe_cursor=0;
        hle->last_rejected_ops_ea=0;
        clear_callback_session(hle);
        clear_done(hle);
        hle->last_connected = !!hle->usb->bus.connected;
        hle->static_descriptors_ea = 0;
        hle->static_descriptors_size = 0;
        hle->private_data_ea = 0;
        hle->initialized = 1;
        hle->host_input_observed = 0;
        return HLE_OK;
    }
    if (!hle->initialized)
        return op==GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR ||
               op==GT6_HLE_USB_GET_PRIVATE_DATA ? 0 : HLE_NOINIT;
    if (op == GT6_HLE_USB_END) {
        close_all(hle);
        gt6_ffb_reset_effects(&bus->wheel.ffb);
        clear_done(hle);
        memset(hle->ldds, 0, sizeof hle->ldds);
        clear_callback_session(hle);
        hle->static_descriptors_ea = 0;
        hle->static_descriptors_size = 0;
        hle->private_data_ea = 0;
        hle->initialized = 0;
        hle->host_input_observed = 0;
        return HLE_OK;
    }
    if (op==GT6_HLE_USB_SET_THREAD_PRIORITY2) {
        /* Guest priorities describe the emulated USB stack. The host USB
         * worker has its own scheduling, as in the GT5 implementation. */
        return HLE_OK;
    }
    if (op == GT6_HLE_USB_GET_PRIVATE_DATA) {
        /* API return type is a guest pointer, not a CELL_USBD error. */
        const int detaching = hle->callback.kind == GT6_HLE_CALLBACK_DETACH &&
                              (hle->callback_pending || hle->callback_in_flight);
        return (bus->connected || detaching) &&
               a[0] == GT6_WHEEL_BUS_DEVICE_ID ?
            (int32_t)hle->private_data_ea : 0;
    }
    if (op == GT6_HLE_USB_SET_PRIVATE_DATA) {
        const int detaching = hle->callback.kind == GT6_HLE_CALLBACK_DETACH &&
                              (hle->callback_pending || hle->callback_in_flight);
        if (a[0] != GT6_WHEEL_BUS_DEVICE_ID ||
            (!bus->connected && !detaching))
            return HLE_NODEVICE;
        if (a[1] > UINT32_MAX) return HLE_BADARG;
        hle->private_data_ea = (uint32_t)a[1];
        return HLE_OK;
    }
    if (op == GT6_HLE_USB_GET_DEVICE_SPEED) {
        /* PS3DK cell/usbd: 1 == full-speed USB device. Write one byte. */
        if (a[0] != GT6_WHEEL_BUS_DEVICE_ID || !bus->connected)
            return HLE_NODEVICE;
        if (!a[1] || a[1] > UINT32_MAX) return HLE_BADARG;
        const uint8_t speed = 1;
        return guest_write(hle->usb, (uint32_t)a[1], &speed, 1) ?
            HLE_OK : HLE_BADARG;
    }
    if (op == GT6_HLE_USB_GET_DEVICE_LOCATION) {
        /* PS3 location is seven bytes (USB topology path). RPCS3's LV2
         * sys_usbd_get_device_location uses the same size. This virtual
         * one-port G27 lives at root port 1 with zero downstream hops.
         * No host USB topology is exposed to the guest. */
        if (a[0] != GT6_WHEEL_BUS_DEVICE_ID || !bus->connected)
            return HLE_NODEVICE;
        if (!a[1] || a[1] > UINT32_MAX) return HLE_BADARG;
        const uint8_t location[7] = {1,0,0,0,0,0,0};
        return guest_write(hle->usb, (uint32_t)a[1], location,
                           sizeof location) ? HLE_OK : HLE_BADARG;
    }
    if (op == GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR) {
        /* PS3: ScanStaticDescriptor(device, previous_descriptor, type)
         * returns a pointer to a stable descriptor or NULL. NULL is NOT
         * a success code, unlike unrelated status-returning HLE exports. */
        if (a[0] != GT6_WHEEL_BUS_DEVICE_ID || a[1] > UINT32_MAX ||
            a[2] > UINT8_MAX) return 0;
        return (int32_t)scan_static_descriptor(hle, (uint32_t)a[1],
                                               (uint8_t)a[2]);
    }
    if (op == GT6_HLE_USB_LDD_ADD || op == GT6_HLE_USB_LDD_ADD2 ||
        op == GT6_HLE_USB_LDD_REMOVE) {
        /* PS3 libusbd: RegisterExtraLdd(ops*, VID, PID),
         * RegisterExtraLdd2(ops*, VID, PID_min, PID_max),
         * UnregisterExtraLdd(ops*). Validate the entire guest ops struct.
         * Stage a job only; NEVER invoke PPU guest code from this call. */
        if (!a[0] || a[0] > UINT32_MAX) return HLE_BADARG;
        if (op==GT6_HLE_USB_LDD_REMOVE) {
            int found=0;
            for (unsigned i=0;i<8;i++)
                if (hle->ldds[i].ops_ea==(uint32_t)a[0]) {
                    memset(&hle->ldds[i],0,sizeof hle->ldds[i]);
                    found=1;
                }
            if (!found) return HLE_NO_LDD;
            if (hle->bound_ops_ea==(uint32_t)a[0]) {
                /* GT5's driver tears its state down before unregistering.
                 * Never schedule a callback through a freed LddOps table. */
                close_all(hle);
                clear_done(hle);
                gt6_ffb_reset_effects(&bus->wheel.ffb);
                hle->private_data_ea=0;
                clear_callback_session(hle);
            }
            if (!hle->bound_ops_ea) stage_probe_if_matching(hle);
            return HLE_OK;
        }
        if (a[1]>UINT16_MAX || a[2]>UINT16_MAX ||
            (op==GT6_HLE_USB_LDD_ADD2 && (a[3]>UINT16_MAX || a[2]>a[3])))
            return HLE_BADARG;
        const uint16_t product_max=(uint16_t)(op==GT6_HLE_USB_LDD_ADD2 ? a[3]:a[2]);
        unsigned empty=8;
        for (unsigned i=0;i<8;i++) {
            const Gt6HleLdd *entry=&hle->ldds[i];
            if (!entry->ops_ea && empty==8) empty=i;
            if (entry->ops_ea==(uint32_t)a[0] && entry->vendor==(uint16_t)a[1] &&
                entry->product_min==(uint16_t)a[2] && entry->product_max==product_max)
                return HLE_DUPLICATE;
        }
        if (empty==8) return HLE_LDD_FULL;
        uint8_t ops[16]; /* name, probe, attach, detach as four guest EAs */
        if (!guest_read(hle->usb, (uint32_t)a[0], ops, sizeof ops))
            return HLE_BADARG;
        Gt6HleLdd ldd = {0};
        ldd.ops_ea = (uint32_t)a[0];
        ldd.name_ea = read_be32(ops);
        ldd.probe_ea = read_be32(ops+4);
        ldd.attach_ea = read_be32(ops+8);
        ldd.detach_ea = read_be32(ops+12);
        if (ldd.attach_ea < 0x10000u ||
            (ldd.probe_ea && ldd.probe_ea < 0x10000u) ||
            (ldd.detach_ea && ldd.detach_ea < 0x10000u) ||
            (ldd.name_ea && ldd.name_ea < 0x10000u)) return HLE_BADARG;
        ldd.vendor = (uint16_t)a[1];
        ldd.product_min = (uint16_t)a[2];
        ldd.product_max = product_max;
        hle->ldds[empty] = ldd;
        stage_probe_if_matching(hle);
        return HLE_OK;
    }
    if (op == GT6_HLE_USB_LIST) {
        /* CellUsbdDeviceInfo is 12 bytes; no host-endian struct writes. */
        if (!a[2] || a[2] > UINT32_MAX) return HLE_BADARG;
        const uint32_t count = bus->connected ? 1 : 0;
        if (a[1] && count) {
            if (!a[0] || a[0] > UINT32_MAX) return HLE_BADARG;
            uint8_t device[12] = {0};
            be32(device, GT6_WHEEL_BUS_DEVICE_ID);
            be16(device + 4, GT6_G27_VID);
            be16(device + 6, GT6_G27_PID);
            if (!guest_write(hle->usb, (uint32_t)a[0], device, sizeof device))
                return HLE_BADARG;
        }
        return write_count(hle, (uint32_t)a[2], count);
    }
    if (op == GT6_HLE_USB_OPEN) {
        /* PS3: cellUsbdOpenPipe(deviceId, UsbEndpointDescriptor* ed)
         * returns pipe ID directly. NULL endpoint descriptor means EP0. */
        if (a[0]!=GT6_WHEEL_BUS_DEVICE_ID || !bus->connected) return HLE_NODEVICE;
        if (a[1]>UINT32_MAX) return HLE_BADARG;
        uint8_t ep = 0;
        if (a[1]) {
            uint8_t ed[7]; /* guest PS3 USB endpoint descriptor */
            if (!guest_read(hle->usb, (uint32_t)a[1], ed, sizeof ed) ||
                ed[0] < 7 || ed[1] != 5) return HLE_BADARG;
            ep = ed[2];
        }
        if (ep != 0 && ep != GT6_G27_EP_IN && ep != GT6_G27_EP_OUT)
            return HLE_BADARG;
        unsigned slot = GT6_WHEEL_BUS_PIPES;
        for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i)
            if (!hle->opened[i]) { slot = i; break; }
        if (slot == GT6_WHEEL_BUS_PIPES) return HLE_PIPE_FULL;
        uint32_t pipe = 0;
        if (gt6_wheel_bus_open(bus, (uint32_t)a[0], ep, &pipe) != GT6_USB_OK)
            return HLE_NODEVICE;
        hle->opened[slot] = pipe;
        return (int32_t)pipe;
    }
    if (op == GT6_HLE_USB_CLOSE) {
        if (a[0] > UINT32_MAX || !known_pipe(hle, (uint32_t)a[0]))
            return HLE_NOPIPE;
        if (gt6_wheel_bus_close(bus, (uint32_t)a[0]) != GT6_USB_OK)
            return HLE_NOPIPE;
        for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i)
            if (hle->opened[i] == (uint32_t)a[0]) {
                hle->opened[i] = 0;
                hle->next_interrupt_in_ms[i] = 0;
#if defined(GT6_PERF) || defined(GT6_USB_COALESCE)
                memset(&hle->last_in[i],0,sizeof hle->last_in[i]);
#endif
            }
        cancel_done_for_pipe(hle, (uint32_t)a[0]);
        return HLE_OK;
    }
    if (op == GT6_HLE_USB_BULK || op == GT6_HLE_USB_INTERRUPT ||
        op == GT6_HLE_USB_CONTROL) {
        if (a[0] > UINT32_MAX || !known_pipe(hle, (uint32_t)a[0]))
            return HLE_NOPIPE;
        /* No I/O or motor-state changes if callback delivery has no room.
         * A reserved ticket is delivered LATER by a PPU/HLE safe-point pump. */
        /* A valid guest EA is not necessarily backed by a committed page.
         * Reject an unreadable PPU function descriptor BEFORE an OUT report
         * can alter the FFB decoder or reserve a callback ticket. The
         * checked PPU dispatcher still validates the actual target later. */
        uint8_t callback_opd[8];
        if (a[3] > UINT32_MAX || a[4] > UINT32_MAX ||
            (a[3] && !guest_read(hle->usb, (uint32_t)a[3],
                                  callback_opd, sizeof callback_opd)))
            return HLE_BADARG;
        uint32_t data_ea, length;
        uint8_t ep = 0;
        if (gt6_wheel_bus_pipe_endpoint(bus, (uint32_t)a[0], &ep) != GT6_USB_OK)
            return HLE_NOPIPE;
        if (op==GT6_HLE_USB_BULK) return HLE_BAD_TRANSFER;
        uint8_t request[8] = {0};
        if (op == GT6_HLE_USB_INTERRUPT) {
            data_ea = (uint32_t)a[1]; length = (uint32_t)a[2];
            if (a[1] > UINT32_MAX || a[2] > 64 || a[3] > UINT32_MAX ||
                a[4] > UINT32_MAX)
                return HLE_BADARG;
            if (ep != GT6_G27_EP_IN && ep != GT6_G27_EP_OUT) return HLE_BAD_TRANSFER;
        } else {
            /* PS3: ControlTransfer(pipe, UsbDeviceRequest*, data*, cb, arg).
             * UsbDeviceRequest has an 8-byte BE setup-packet layout. */
            data_ea = (uint32_t)a[2];
            if (a[1] > UINT32_MAX || a[2] > UINT32_MAX ||
                a[3] > UINT32_MAX || a[4] > UINT32_MAX ||
                !a[1] || !guest_read(hle->usb, (uint32_t)a[1],request,8))
                return HLE_BADARG;
            length = (uint32_t)((request[6] << 8) | request[7]);
            if (!(request[0]&0x80) && length>64) return HLE_BADARG;
            if (ep != 0) return HLE_BAD_TRANSFER;
        }
        uint8_t data[256] = {0}; /* >= GT6_G27_REPORT_DESCRIPTOR_LEN (133) and GT6_G27_FEATURE_CALIB_LEN (145) */
        const int is_in = op != GT6_HLE_USB_CONTROL ? !!(ep & 0x80) :
            !!(request[0] & 0x80);
        const int deferred_input = op==GT6_HLE_USB_INTERRUPT && is_in && a[3]!=0;
#ifdef GT6_PERF
        const unsigned kind=op==GT6_HLE_USB_INTERRUPT ?
            (is_in ? GT6_QUEUE_IN : GT6_QUEUE_OUT) : GT6_QUEUE_CONTROL;
#endif
        if (a[3] && !completion_slot_available(hle,deferred_input)) {
#ifdef GT6_PERF
            ++hle->queue_stats.full[kind];
#endif
            return HLE_IOREQ_FULL;
        }
        if (length && (!data_ea || (!is_in && !guest_read(hle->usb, data_ea, data, length)) ||
                       (is_in && !guest_range(hle->usb, data_ea, length))))
            return HLE_BADARG;
        /* IN requests can ask for more than the descriptor contains. USB
         * responds with a short packet; never allocate the guest wLength. */
        const size_t capacity=length<sizeof data ? length : sizeof data;
        size_t n = 0;
        Gt6UsbStatus status;
        if (op == GT6_HLE_USB_CONTROL) {
            GT6_PERF_BEGIN(control_begin);
            status = gt6_wheel_bus_control(bus, (uint32_t)a[0], request[0],
                                          request[1],
                                          (uint16_t)((request[2] << 8) | request[3]),
                                          (uint16_t)((request[4] << 8) | request[5]),
                                          data, capacity, &n, now_ms);
            GT6_PERF_END(GT6_PERF_USB_CONTROL_SERVICE,control_begin);
        } else if (deferred_input)
            status = GT6_USB_OK; /* poll when the reserved frame is due */
        else if (is_in)
            status = gt6_wheel_bus_interrupt_in(bus, (uint32_t)a[0], data, length, &n);
        else {
            GT6_PERF_BEGIN(out_begin);
            status = gt6_wheel_bus_interrupt_out(bus, (uint32_t)a[0], data, length, now_ms);
            GT6_PERF_END(GT6_PERF_USB_OUT_DECODE,out_begin);
            n = status == GT6_USB_OK ? length : 0;
        }
        /* A valid USB request may complete with OHCI_CC_STALL=4 (for
         * example GT6's unsupported HID Feature GET_REPORT). The firmware
         * submission itself succeeds; the guest learns about the STALL
         * from DoneCallback(result=4, count=0, arg), and the wheel remains
         * connected. Reject only host-side invalid/failed submissions. */
        if (status != GT6_USB_OK && status != GT6_USB_UNSUPPORTED) {
            return HLE_TRANSFER;
        }
        if (status == GT6_USB_UNSUPPORTED) n = 0;
        if (is_in && !deferred_input && n &&
            !guest_write(hle->usb, data_ea, data, n))
            return HLE_BADARG;
        if (a[3]) {
            const uint8_t tail = (uint8_t)((hle->done_head + hle->done_count) %
                                           GT6_HLE_DONE_CAPACITY);
            Gt6HleDone *done = &hle->done[tail];
            done->opd_ea = (uint32_t)a[3];
            done->guest_arg = (uint32_t)a[4];
            done->pipe_id = (uint32_t)a[0];
            done->generation = hle->done_generation;
            done->result = status == GT6_USB_UNSUPPORTED ? 4 : HLE_OK;
            done->count = (int32_t)n;
            done->deferred_input = (uint8_t)deferred_input;
#ifdef GT6_PERF
            done->interrupt_out=op==GT6_HLE_USB_INTERRUPT && !is_in;
#endif
            done->input_ea = deferred_input ? data_ea : 0;
            done->input_capacity = deferred_input ? length : 0;
            /* G27 interrupt-IN advertises bInterval=2 ms. Reserve distinct
             * frames even when several transfers queue before a callback;
             * independent OUT/control transfers remain immediately ready. */
            done->ready_ms = 0;
            if (op == GT6_HLE_USB_INTERRUPT && is_in) {
                for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i) {
                    if (hle->opened[i] != (uint32_t)a[0]) continue;
                    uint64_t base = hle->next_interrupt_in_ms[i];
                    if (base < now_ms) base = now_ms;
                    done->ready_ms = base <= UINT64_MAX - 2 ?
                                     base + 2 : UINT64_MAX;
                    hle->next_interrupt_in_ms[i] = done->ready_ms;
                    break;
                }
            }
            ++hle->done_count;
#ifdef GT6_PERF
            Gt6HleQueueStats *stats=&hle->queue_stats;
            ++stats->queued[kind];
            if (++stats->pending[kind]>stats->peak[kind])
                stats->peak[kind]=stats->pending[kind];
            if (hle->done_count>stats->peak_total)
                stats->peak_total=hle->done_count;
#endif
        }
#ifdef GT6_PERF
        else ++hle->queue_stats.sync[kind];
#endif
        /* The caller must explicitly pump DoneCallbacks on a PPU thread;
         * no asynchronous guest code or torque is executed from this path. */
        return HLE_OK;
    }
    return HLE_BADARG;
}
