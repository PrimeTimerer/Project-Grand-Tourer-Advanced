/* SPDX-License-Identifier: MIT */
#include "wheel_bus.h"
#include <string.h>

void gt6_wheel_bus_init(Gt6WheelBus *bus)
{
    if (!bus) return;
    memset(bus, 0, sizeof *bus);
    gt6_vusb_g27_init(&bus->wheel);
}

void gt6_wheel_bus_connect(Gt6WheelBus *bus, int connected)
{
    if (!bus) return;
    const int was = bus->connected;
    bus->connected = connected != 0;
    if (was && !connected) {
        gt6_ffb_reset_effects(&bus->wheel.ffb);
        gt6_ffb_enable(&bus->wheel.ffb, 0); /* emergency motor stop */
        bus->wheel.wheel_range_deg=GT6_G29_PHYSICAL_RANGE;
        bus->wheel.configuration=0;
        bus->wheel.idle=0;
        bus->wheel.protocol=1;
        /* A new attachment must not inherit throttle/steering held before
         * unplug. Only clear HID input: retain diagnostic FFB counters and
         * do not reset the real motor backend from this USB model. */
        Gt6VirtualG27 neutral;
        gt6_vusb_g27_init(&neutral);
        gt6_vusb_g27_set_input(&bus->wheel, &neutral.input);
        for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i) {
            bus->endpoints[i] = 0;
            if (++bus->generations[i] == 0) bus->generations[i] = 1;
        }
    }
}

size_t gt6_wheel_bus_devices(const Gt6WheelBus *bus,
                             Gt6WheelBusDevice *dst, size_t capacity)
{
    if (!bus || !bus->connected) return 0;
    if (dst && capacity) {
        dst[0].id = GT6_WHEEL_BUS_DEVICE_ID;
        dst[0].vid = GT6_G27_VID;
        dst[0].pid = GT6_G27_PID;
    }
    return 1; /* total number present; may exceed 'capacity' */
}

Gt6UsbStatus gt6_wheel_bus_open(Gt6WheelBus *bus, uint32_t device_id,
                                 uint8_t endpoint, uint32_t *pipe_id)
{
    if (!bus || !pipe_id) return GT6_USB_BAD_ARGUMENT;
    if (!bus->connected || device_id != GT6_WHEEL_BUS_DEVICE_ID)
        return GT6_USB_UNSUPPORTED;
    if (endpoint != 0 && endpoint != GT6_G27_EP_IN && endpoint != GT6_G27_EP_OUT)
        return GT6_USB_UNSUPPORTED;
    for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i) {
        if (bus->endpoints[i]) continue;
        if (!bus->generations[i]) bus->generations[i] = 1;
        /* Encode control EP0 as 0xff so zero is always "free". */
        bus->endpoints[i] = endpoint == 0 ? 0xff : endpoint;
        *pipe_id = ((uint32_t)bus->generations[i] << 8) | (i + 1);
        return GT6_USB_OK;
    }
    return GT6_USB_BAD_LENGTH; /* pipe table full */
}

static int pipe_index(const Gt6WheelBus *bus, uint32_t pipe_id)
{
    if (!bus || !bus->connected || pipe_id >> 24) return -1;
    const unsigned n = (pipe_id & 255u);
    const unsigned generation = (pipe_id >> 8) & 0xffffu;
    if (!n || n > GT6_WHEEL_BUS_PIPES || !bus->endpoints[n - 1] ||
        bus->generations[n - 1] != generation) return -1;
    return (int)n - 1;
}

Gt6UsbStatus gt6_wheel_bus_pipe_endpoint(const Gt6WheelBus *bus,
                                         uint32_t pipe_id, uint8_t *endpoint)
{
    const int idx = pipe_index(bus, pipe_id);
    if (!endpoint || idx < 0) return GT6_USB_UNSUPPORTED;
    *endpoint = bus->endpoints[idx] == 0xff ? 0 : bus->endpoints[idx];
    return GT6_USB_OK;
}

Gt6UsbStatus gt6_wheel_bus_close(Gt6WheelBus *bus, uint32_t pipe_id)
{
    const int idx = pipe_index(bus, pipe_id);
    if (idx < 0) return GT6_USB_UNSUPPORTED;
    const uint8_t endpoint=bus->endpoints[idx];
    bus->endpoints[idx] = 0;
    if (endpoint==0xff || endpoint==GT6_G27_EP_OUT) {
        int output_open=0;
        for (unsigned i=0;i<GT6_WHEEL_BUS_PIPES;i++)
            output_open |= bus->endpoints[i]==0xff || bus->endpoints[i]==GT6_G27_EP_OUT;
        if (!output_open) gt6_ffb_reset_effects(&bus->wheel.ffb);
    }
    if (++bus->generations[idx] == 0) bus->generations[idx] = 1;
    return GT6_USB_OK;
}

Gt6UsbStatus gt6_wheel_bus_interrupt_in(Gt6WheelBus *bus, uint32_t pipe_id,
                                        uint8_t *data, size_t capacity,
                                        size_t *transferred)
{
    const int idx = pipe_index(bus, pipe_id);
    if (transferred) *transferred = 0;
    if (idx < 0 || bus->endpoints[idx] != GT6_G27_EP_IN) return GT6_USB_UNSUPPORTED;
    return gt6_vusb_g27_interrupt_in(&bus->wheel, GT6_G27_EP_IN, data, capacity, transferred);
}

Gt6UsbStatus gt6_wheel_bus_interrupt_out(Gt6WheelBus *bus, uint32_t pipe_id,
                                         const uint8_t *data, size_t length,
                                         uint64_t now_ms)
{
    const int idx = pipe_index(bus, pipe_id);
    if (idx < 0 || bus->endpoints[idx] != GT6_G27_EP_OUT) return GT6_USB_UNSUPPORTED;
    return gt6_vusb_g27_interrupt_out(&bus->wheel, GT6_G27_EP_OUT, data, length, now_ms);
}

Gt6UsbStatus gt6_wheel_bus_control(Gt6WheelBus *bus, uint32_t pipe_id,
                                   uint8_t bmRequestType, uint8_t bRequest,
                                   uint16_t wValue, uint16_t wIndex,
                                   uint8_t *data, size_t length,
                                   size_t *transferred, uint64_t now_ms)
{
    const int idx = pipe_index(bus, pipe_id);
    if (transferred) *transferred = 0;
    if (idx < 0 || bus->endpoints[idx] != 0xff) return GT6_USB_UNSUPPORTED;
    return gt6_vusb_g27_control(&bus->wheel, bmRequestType, bRequest,
                                wValue, wIndex, data, length, transferred, now_ms);
}
