/* SPDX-License-Identifier: MIT
 * Original, host-independent adapter for selected PS3 USB syscall semantics.
 * The external game/runtime dispatch, scheduler and SDL backend are NOT here.
 */
#include "lv2_usb_bridge.h"
#include <string.h>

static int guest_range(const Gt6Lv2Usb *c, uint32_t addr, size_t n)
{
    if (!c || (!c->vm && (!c->guest_read || !c->guest_write))) return 0;
    if (!n) return 1;
    return addr && (uint64_t)addr + (uint64_t)n <= c->vm_size;
}

static int guest_read(Gt6Lv2Usb *c, uint32_t addr, void *dst, size_t n)
{
    if (!guest_range(c, addr, n)) return 0;
    if (!n) return 1;
    if (c->guest_read) return c->guest_read(c->guest_context, addr, dst, n) == 0;
    memcpy(dst, c->vm + addr, n);
    return 1;
}

static int guest_write(Gt6Lv2Usb *c, uint32_t addr, const void *src, size_t n)
{
    if (!guest_range(c, addr, n)) return 0;
    if (!n) return 1;
    if (c->guest_write) return c->guest_write(c->guest_context, addr, src, n) == 0;
    memcpy(c->vm + addr, src, n);
    return 1;
}

static uint16_t read_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static void write_be32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

static void write_be64(uint8_t *p, uint64_t value)
{
    for (int i = 7; i >= 0; --i) { p[i] = (uint8_t)value; value >>= 8; }
}

static int handle_ok(const Gt6Lv2Usb *c, uint32_t handle)
{
    return c && c->initialized && handle == GT6_LV2_USB_HANDLE;
}

static int device_ok(const Gt6Lv2Usb *c, uint32_t handle, uint32_t device)
{
    return handle_ok(c, handle) && c->attached &&
           device == GT6_WHEEL_BUS_DEVICE_ID;
}

static void queue_event(Gt6Lv2Usb *c, uint64_t a, uint64_t b, uint64_t d)
{
    if (c->event_count == GT6_LV2_USB_EVENTS) {
        c->event_start = (c->event_start + 1) % GT6_LV2_USB_EVENTS;
        --c->event_count;
        ++c->dropped_events;
    }
    const size_t dst = (c->event_start + c->event_count) % GT6_LV2_USB_EVENTS;
    c->events[dst].a = a;
    c->events[dst].b = b;
    c->events[dst].c = d;
    ++c->event_count;
}

static void reset_queue(Gt6Lv2Usb *c)
{
    c->event_start = c->event_count = 0;
}

static void resync_attachment(Gt6Lv2Usb *c)
{
    const int visible = c->initialized && c->registered && c->bus.connected;
    if (visible && !c->attached) {
        c->attached = 1;
        queue_event(c, GT6_LV2_USB_ATTACH, GT6_WHEEL_BUS_DEVICE_ID, 0);
    } else if (!visible && c->attached) {
        c->attached = 0;
        /* LDD unregistration can detach a logical device while the physical
         * G29 stays connected. Invalidate every guest pipe on both paths. */
        if (c->bus.connected) {
            gt6_wheel_bus_connect(&c->bus, 0);
            gt6_wheel_bus_connect(&c->bus, 1);
        }
        /* Never deliver stale completion events following unplug. */
        reset_queue(c);
        memset(c->transfers, 0, sizeof c->transfers);
        queue_event(c, GT6_LV2_USB_DETACH, GT6_WHEEL_BUS_DEVICE_ID, 0);
    }
}

void gt6_lv2_usb_init(Gt6Lv2Usb *c, uint8_t *vm, size_t size)
{
    if (!c) return;
    memset(c, 0, sizeof *c);
    c->vm = vm;
    c->vm_size = size;
    gt6_wheel_bus_init(&c->bus);
}

void gt6_lv2_usb_init_with_guest_io(Gt6Lv2Usb *c, size_t limit,
                                    void *context, Gt6UsbGuestRead rd,
                                    Gt6UsbGuestWrite wr)
{
    if (!c) return;
    gt6_lv2_usb_init(c, NULL, limit);
    c->guest_context = context;
    c->guest_read = rd;
    c->guest_write = wr;
}

void gt6_lv2_usb_set_connected(Gt6Lv2Usb *c, int connected)
{
    if (!c) return;
    gt6_wheel_bus_connect(&c->bus, connected);
    resync_attachment(c);
}

void gt6_lv2_usb_set_input(Gt6Lv2Usb *c, const Gt6G27Input *input)
{
    if (!c || !input) return;
    gt6_vusb_g27_set_input(&c->bus.wheel, input);
}

int32_t gt6_lv2_usb_initialize(Gt6Lv2Usb *c, uint32_t handle_ea)
{
    if (!c || !guest_range(c, handle_ea, 4)) return GT6_LV2_BAD_MEMORY;
    if (c->initialized) return GT6_LV2_BUSY;
    uint8_t handle_be[4];
    write_be32(handle_be, GT6_LV2_USB_HANDLE);
    if (!guest_write(c, handle_ea, handle_be, sizeof handle_be))
        return GT6_LV2_BAD_MEMORY;
    c->initialized = 1;
    c->registered = c->attached = 0;
    c->next_transfer = 1;
    reset_queue(c);
    memset(c->transfers, 0, sizeof c->transfers);
    return GT6_LV2_OK;
}

int32_t gt6_lv2_usb_finalize(Gt6Lv2Usb *c, uint32_t handle)
{
    if (!handle_ok(c, handle)) return GT6_LV2_INVALID;
    c->initialized = c->registered = c->attached = 0;
    reset_queue(c);
    memset(c->transfers, 0, sizeof c->transfers);
    /* Cancel every open pipe and hardware force effect. */
    gt6_wheel_bus_connect(&c->bus, 0);
    return GT6_LV2_OK;
}

int32_t gt6_lv2_usb_register_extra_ldd(Gt6Lv2Usb *c, uint32_t handle,
                                       uint32_t name_ea, uint16_t name_len,
                                       uint16_t vendor, uint16_t pid_min,
                                       uint16_t pid_max)
{
    if (!handle_ok(c, handle)) return GT6_LV2_INVALID;
    if (!name_len || name_len > 64 ||
        !guest_range(c, name_ea, name_len))
        return GT6_LV2_BAD_MEMORY;
    char name[64];
    if (!guest_read(c, name_ea, name, name_len))
        return GT6_LV2_BAD_MEMORY;
    if (pid_min > pid_max) return GT6_LV2_INVALID;
    /* The caller supplies USB VID/PID bounds; never expose our simulated
     * wheel to an unrelated LDD or to the general USB device list. */
    if (vendor == GT6_G27_VID && pid_min <= GT6_G27_PID &&
        pid_max >= GT6_G27_PID) {
        c->registered = 1;
        resync_attachment(c);
    }
    return GT6_LV2_OK;
}

int32_t gt6_lv2_usb_unregister_ldd(Gt6Lv2Usb *c, uint32_t handle)
{
    if (!handle_ok(c, handle)) return GT6_LV2_INVALID;
    c->registered = 0;
    resync_attachment(c);
    return GT6_LV2_OK;
}

int32_t gt6_lv2_usb_get_device_list(Gt6Lv2Usb *c, uint32_t handle,
                                    uint32_t list_ea, uint32_t max_devices)
{
    if (!handle_ok(c, handle)) return GT6_LV2_INVALID;
    if (!c->attached || !max_devices) return 0;
    if (!guest_range(c, list_ea, 4)) return GT6_LV2_BAD_MEMORY;
    /* UsbInternalDevice: device_high, device_low, unk3, unk4. */
    const uint8_t device[4] = {0, GT6_WHEEL_BUS_DEVICE_ID, 2, 0x40};
    if (!guest_write(c, list_ea, device, sizeof device))
        return GT6_LV2_BAD_MEMORY;
    return 1;
}

static int32_t descriptors(uint8_t *dst, size_t cap)
{
    /* ps3recomp's native binding must validate the actual aggregate layout
     * against GT6 before this descriptor packet is considered stable. */
    const uint8_t kinds[] = { 1, 2 }; /* device + configuration tree */
    uint8_t data[64];
    size_t offset = 0;
    for (size_t i = 0; i < sizeof kinds; ++i) {
        size_t n = 0;
        if (gt6_vusb_g27_descriptor(kinds[i], 0,
                data + offset, sizeof data - offset, &n) != GT6_USB_OK)
            return GT6_LV2_UNSUPPORTED;
        offset += n;
    }
    if (dst) memcpy(dst, data, cap < offset ? cap : offset);
    return (int32_t)offset;
}

int32_t gt6_lv2_usb_get_descriptor_size(Gt6Lv2Usb *c, uint32_t handle,
                                        uint32_t device_id)
{
    if (!device_ok(c, handle, device_id)) return GT6_LV2_INVALID;
    return descriptors(NULL, 0);
}

int32_t gt6_lv2_usb_get_descriptor(Gt6Lv2Usb *c, uint32_t handle,
                                   uint32_t device_id, uint32_t dst_ea,
                                   uint32_t dst_size)
{
    if (!device_ok(c, handle, device_id)) return GT6_LV2_INVALID;
    if (!dst_size || !guest_range(c, dst_ea, dst_size))
        return GT6_LV2_BAD_MEMORY;
    uint8_t data[64];
    const int32_t full = descriptors(data, sizeof data);
    if (full < 0) return GT6_LV2_UNSUPPORTED;
    const size_t to_copy = dst_size < (size_t)full ? dst_size : (size_t)full;
    return guest_write(c, dst_ea, data, to_copy) ? GT6_LV2_OK : GT6_LV2_BAD_MEMORY;
}

int32_t gt6_lv2_usb_open_pipe(Gt6Lv2Usb *c, uint32_t handle,
                              uint32_t device_id, uint8_t endpoint)
{
    if (!device_ok(c, handle, device_id)) return GT6_LV2_INVALID;
    uint32_t token = 0;
    return gt6_wheel_bus_open(&c->bus, device_id, endpoint, &token) ==
           GT6_USB_OK ? (int32_t)token : GT6_LV2_UNSUPPORTED;
}

int32_t gt6_lv2_usb_close_pipe(Gt6Lv2Usb *c, uint32_t handle,
                               uint32_t pipe_id)
{
    if (!handle_ok(c, handle)) return GT6_LV2_INVALID;
    return gt6_wheel_bus_close(&c->bus, pipe_id) == GT6_USB_OK ?
           GT6_LV2_OK : GT6_LV2_INVALID;
}

int32_t gt6_lv2_usb_transfer_data(Gt6Lv2Usb *c, uint32_t handle,
                                  uint32_t pipe_id, uint32_t data_ea,
                                  uint32_t data_length, uint32_t request_ea,
                                  uint64_t now_ms)
{
    if (!handle_ok(c, handle) || !c->attached) return GT6_LV2_INVALID;
    if (data_length > GT6_LV2_USB_MAX_DATA ||
        !guest_range(c, data_ea, data_length)) return GT6_LV2_BAD_MEMORY;
    uint8_t endpoint = 0;
    if (gt6_wheel_bus_pipe_endpoint(&c->bus, pipe_id, &endpoint) != GT6_USB_OK)
        return GT6_LV2_INVALID;
    uint8_t buffer[GT6_LV2_USB_MAX_DATA] = {0};
    uint8_t *data = data_length ? buffer : NULL;
    size_t transferred = 0;
    Gt6UsbStatus status;
    int guest_in = 0;
    if (request_ea) {
        uint8_t request[8];
        if (!guest_read(c, request_ea, request, sizeof request))
            return GT6_LV2_BAD_MEMORY;
        const uint8_t *req = request;
        guest_in = !!(req[0] & 0x80);
        if (!guest_in && data && !guest_read(c, data_ea, data, data_length))
            return GT6_LV2_BAD_MEMORY;
        const size_t n = read_be16(req + 6) < data_length ?
                         read_be16(req + 6) : data_length;
        status = gt6_wheel_bus_control(&c->bus, pipe_id, req[0], req[1],
                                       read_be16(req + 2), read_be16(req + 4),
                                       data, n, &transferred, now_ms);
    } else {
        guest_in = endpoint == GT6_G27_EP_IN;
        if (!guest_in && data && !guest_read(c, data_ea, data, data_length))
            return GT6_LV2_BAD_MEMORY;
        status = gt6_wheel_bus_interrupt_in(&c->bus, pipe_id,
                                             data, data_length, &transferred);
        if (status == GT6_USB_UNSUPPORTED) {
            status = gt6_wheel_bus_interrupt_out(&c->bus, pipe_id,
                                                  data, data_length, now_ms);
            if (status == GT6_USB_OK) transferred = data_length;
        }
    }
    if (guest_in && status == GT6_USB_OK && transferred &&
        !guest_write(c, data_ea, data, transferred))
        return GT6_LV2_BAD_MEMORY;
    /* A valid USB pipe may legitimately STALL an unsupported HID request.
     * The guest must still receive a completion event and be able to retry
     * on the same attached device. GT6's G27 probe issues a 0xA1/0x01
     * GET_REPORT(Feature, report 0), which real-wheel adapters can STALL.
     * Returning a synchronous LV2 error here can abort the LDD handshake. */
    /* Return a unique (positive) guest transfer token rather than the ring
     * slot index. Reusing 0..63 exposed a stale completion as a newer
     * transfer after only 64 IN polls, which is very short for a racing sim. */
    if (!c->next_transfer || c->next_transfer > INT32_MAX)
        c->next_transfer = 1;
    const uint32_t id = c->next_transfer++;
    Gt6Lv2UsbTransfer *t = &c->transfers[id % GT6_LV2_USB_TRANSFERS];
    t->id = id;
    t->valid = 1;
    t->result = status == GT6_USB_OK ? 0u : 0x50u; /* HC_CC_HALTED */
    t->count = status == GT6_USB_OK ? (uint32_t)transferred : 0;
    queue_event(c, GT6_LV2_USB_TRANSFER_COMPLETE, id, 0);
    return (int32_t)id;
}

int32_t gt6_lv2_usb_get_transfer_status(Gt6Lv2Usb *c, uint32_t handle,
                                        uint32_t id, uint32_t result_ea,
                                        uint32_t count_ea)
{
    if (!handle_ok(c, handle) || !id ||
        !c->transfers[id % GT6_LV2_USB_TRANSFERS].valid ||
        c->transfers[id % GT6_LV2_USB_TRANSFERS].id != id)
        return GT6_LV2_INVALID;
    if (!guest_range(c, result_ea, 4) || !guest_range(c, count_ea, 4))
        return GT6_LV2_BAD_MEMORY;
    uint8_t result[4], count[4];
    const Gt6Lv2UsbTransfer *t = &c->transfers[id % GT6_LV2_USB_TRANSFERS];
    write_be32(result, t->result);
    write_be32(count, t->count);
    if (!guest_write(c, result_ea, result, sizeof result) ||
        !guest_write(c, count_ea, count, sizeof count))
        return GT6_LV2_BAD_MEMORY;
    return GT6_LV2_OK;
}

int32_t gt6_lv2_usb_receive_event(Gt6Lv2Usb *c, uint32_t handle,
                                  uint32_t a_ea, uint32_t b_ea,
                                  uint32_t d_ea)
{
    if (!handle_ok(c, handle)) return GT6_LV2_INVALID;
    if (!guest_range(c, a_ea, 8) || !guest_range(c, b_ea, 8) ||
        !guest_range(c, d_ea, 8)) return GT6_LV2_BAD_MEMORY;
    if (!c->event_count) return GT6_LV2_NO_EVENT;
    const Gt6Lv2UsbEvent event = c->events[c->event_start];
    uint8_t a[8], b[8], d[8];
    write_be64(a, event.a);
    write_be64(b, event.b);
    write_be64(d, event.c);
    if (!guest_write(c, a_ea, a, sizeof a) ||
        !guest_write(c, b_ea, b, sizeof b) ||
        !guest_write(c, d_ea, d, sizeof d))
        return GT6_LV2_BAD_MEMORY;
    c->event_start = (c->event_start + 1) % GT6_LV2_USB_EVENTS;
    --c->event_count;
    return GT6_LV2_OK;
}
