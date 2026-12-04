/* SPDX-License-Identifier: MIT */
#include "../wheel_bus.h"
#include <assert.h>
#include <stdio.h>

static void lifecycle(void)
{
    Gt6WheelBus bus;
    gt6_wheel_bus_init(&bus);
    Gt6WheelBusDevice dev = { 0 };
    assert(gt6_wheel_bus_devices(&bus, &dev, 1) == 0);
    uint32_t pipe = 0;
    assert(gt6_wheel_bus_open(&bus, 0x27, 0x81, &pipe) == GT6_USB_UNSUPPORTED);

    gt6_wheel_bus_connect(&bus, 1);
    assert(gt6_wheel_bus_devices(&bus, &dev, 0) == 1);
    assert(gt6_wheel_bus_devices(&bus, &dev, 1) == 1);
    assert(dev.id == 0x27 && dev.vid == 0x046d && dev.pid == 0xc29b);

    uint32_t control = 0, input = 0, output = 0;
    assert(gt6_wheel_bus_open(&bus, 0x99, 0x81, &input) == GT6_USB_UNSUPPORTED);
    assert(gt6_wheel_bus_open(&bus, dev.id, 0x82, &input) == GT6_USB_UNSUPPORTED);
    assert(gt6_wheel_bus_open(&bus, dev.id, 0, &control) == GT6_USB_OK);
    assert(gt6_wheel_bus_open(&bus, dev.id, 0x81, &input) == GT6_USB_OK);
    assert(gt6_wheel_bus_open(&bus, dev.id, 0x01, &output) == GT6_USB_OK);
    assert(control && input && output && control != input && input != output);

    uint8_t data[32] = { 0 };
    size_t got = 0;
    assert(gt6_wheel_bus_control(&bus, control, 0x80, 6, 0x0100, 0,
                                 data, sizeof data, &got, 100) == GT6_USB_OK);
    assert(got == 18 && data[10] == 0x9b);
    assert(gt6_wheel_bus_interrupt_in(&bus, input, data, sizeof data, &got) == GT6_USB_OK);
    assert(got == 11 && data[0] == 8 && data[4] == 0x80);
    assert(gt6_wheel_bus_interrupt_in(&bus, control, data, sizeof data, &got) == GT6_USB_UNSUPPORTED);

    gt6_ffb_enable(&bus.wheel.ffb, 1);
    const uint8_t constant[] = { 0x11, 0, 0, 0, 0, 0, 0 };
    assert(gt6_wheel_bus_interrupt_out(&bus, output, constant, 7, 110) == GT6_USB_OK);
    assert(gt6_ffb_force(&bus.wheel.ffb, 0, 0, 111) < -.19f);
    assert(gt6_wheel_bus_interrupt_out(&bus, input, constant, 7, 112) == GT6_USB_UNSUPPORTED);

    assert(gt6_wheel_bus_close(&bus, input) == GT6_USB_OK);
    assert(gt6_wheel_bus_interrupt_in(&bus, input, data, sizeof data, &got) == GT6_USB_UNSUPPORTED);
    uint32_t new_input = 0;
    assert(gt6_wheel_bus_open(&bus, dev.id, 0x81, &new_input) == GT6_USB_OK);
    assert(new_input != input); /* old generation no longer matches */
    assert(gt6_wheel_bus_interrupt_in(&bus, input, data, sizeof data, &got) == GT6_USB_UNSUPPORTED);

    assert(gt6_wheel_bus_close(&bus, control)==GT6_USB_OK);
    assert(gt6_ffb_force(&bus.wheel.ffb,0,0,113)<-.19f); /* OUT still open */
    assert(gt6_wheel_bus_close(&bus, output)==GT6_USB_OK);
    assert(gt6_ffb_force(&bus.wheel.ffb,0,0,113)==0);
    assert(bus.wheel.ffb.enabled && !bus.wheel.ffb.received);
    assert(gt6_wheel_bus_open(&bus, dev.id,0x01,&output)==GT6_USB_OK);
    assert(gt6_wheel_bus_interrupt_out(&bus,output,constant,7,113)==GT6_USB_OK);
    assert(gt6_ffb_force(&bus.wheel.ffb,0,0,113)<-.19f);

    bus.wheel.input.throttle = 255; /* do not resurrect after a hot-unplug */
    gt6_wheel_bus_connect(&bus, 0);
    assert(gt6_wheel_bus_devices(&bus, &dev, 1) == 0);
    assert(gt6_ffb_force(&bus.wheel.ffb, 0, 0, 113) == 0);
    assert(gt6_wheel_bus_interrupt_out(&bus, output, constant, 7, 114) == GT6_USB_UNSUPPORTED);
    gt6_wheel_bus_connect(&bus, 1);
    assert(gt6_wheel_bus_interrupt_in(&bus, new_input, data, sizeof data, &got) == GT6_USB_UNSUPPORTED);
    assert(gt6_wheel_bus_open(&bus, dev.id, 0x81, &new_input) == GT6_USB_OK);
    assert(gt6_wheel_bus_interrupt_in(&bus, new_input, data, sizeof data, &got) == GT6_USB_OK);
    assert(data[5] == 255 && data[4] == 0x80); /* neutral, released */
}

static void pipe_capacity(void)
{
    Gt6WheelBus bus;
    gt6_wheel_bus_init(&bus);
    gt6_wheel_bus_connect(&bus, 1);
    uint32_t ids[GT6_WHEEL_BUS_PIPES];
    for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i)
        assert(gt6_wheel_bus_open(&bus, GT6_WHEEL_BUS_DEVICE_ID, 0x81, &ids[i]) == GT6_USB_OK);
    uint32_t extra = 0;
    assert(gt6_wheel_bus_open(&bus, GT6_WHEEL_BUS_DEVICE_ID, 0x81, &extra) == GT6_USB_BAD_LENGTH);
    for (unsigned i = 0; i < GT6_WHEEL_BUS_PIPES; ++i)
        assert(gt6_wheel_bus_close(&bus, ids[i]) == GT6_USB_OK);
}

int main(void)
{
    lifecycle();
    pipe_capacity();
    puts("Virtual G27 USB bus: all tests passed");
    return 0;
}
