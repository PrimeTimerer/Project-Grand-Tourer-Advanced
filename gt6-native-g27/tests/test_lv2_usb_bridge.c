/* SPDX-License-Identifier: MIT */
#include "../lv2_usb_bridge.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define HANDLE GT6_LV2_USB_HANDLE
#define DEV GT6_WHEEL_BUS_DEVICE_ID

static uint8_t memory[1024];
static Gt6Lv2Usb bridge;

static uint32_t be32(uint32_t at)
{
    return ((uint32_t)memory[at] << 24) | ((uint32_t)memory[at + 1] << 16) |
           ((uint32_t)memory[at + 2] << 8) | memory[at + 3];
}

static uint64_t be64(uint32_t at)
{
    uint64_t r = 0;
    for (int i = 0; i < 8; i++) r = r << 8 | memory[at + i];
    return r;
}

static void usb_request(uint32_t at, uint8_t type, uint8_t cmd,
                        uint16_t value, uint16_t index, uint16_t len)
{
    memory[at] = type; memory[at + 1] = cmd;
    memory[at + 2] = (uint8_t)(value >> 8);
    memory[at + 3] = (uint8_t)value;
    memory[at + 4] = (uint8_t)(index >> 8);
    memory[at + 5] = (uint8_t)index;
    memory[at + 6] = (uint8_t)(len >> 8);
    memory[at + 7] = (uint8_t)len;
}

static void event(uint64_t a, uint64_t b)
{
    assert(gt6_lv2_usb_receive_event(&bridge, HANDLE, 40, 48, 56) == GT6_LV2_OK);
    assert(be64(40) == a);
    assert(be64(48) == b);
    assert(be64(56) == 0);
}

static void setup(void)
{
    memset(memory, 0xcd, sizeof memory);
    gt6_lv2_usb_init(&bridge, memory, sizeof memory);
    assert(gt6_lv2_usb_initialize(&bridge, 20) == GT6_LV2_OK);
    assert(be32(20) == HANDLE);
    gt6_lv2_usb_set_connected(&bridge, 1);
    memcpy(memory + 80, "lgFF_c283_c29b", 14);
}

static void matching_driver(void)
{
    /* LDDs with unrelated USB IDs do not get access to the wheel. */
    assert(gt6_lv2_usb_register_extra_ldd(&bridge, HANDLE, 80, 14,
                                          0x1234, 0, 0xffff) == GT6_LV2_OK);
    assert(gt6_lv2_usb_get_device_list(&bridge, HANDLE, 100, 1) == 0);
    assert(gt6_lv2_usb_receive_event(&bridge, HANDLE, 40, 48, 56) == GT6_LV2_NO_EVENT);
    assert(gt6_lv2_usb_register_extra_ldd(&bridge, HANDLE, 80, 14,
                                          0x046d, 0xc283, 0xc29b) == GT6_LV2_OK);
    event(GT6_LV2_USB_ATTACH, DEV);
    assert(gt6_lv2_usb_get_device_list(&bridge, HANDLE, 100, 0) == 0);
    assert(gt6_lv2_usb_get_device_list(&bridge, HANDLE, 100, 1) == 1);
    assert(memory[100] == 0 && memory[101] == DEV);
    assert(memory[102] == 2 && memory[103] == 0x40);
}

static void test_device_descriptors(void)
{
    assert(gt6_lv2_usb_get_descriptor_size(&bridge, HANDLE, DEV) == 59);
    memset(memory + 128, 0xec, 60);
    assert(gt6_lv2_usb_get_descriptor(&bridge, HANDLE, DEV, 128, 1) == GT6_LV2_OK);
    assert(memory[128] == 18 && memory[129] == 0xec); /* truncated */
    assert(gt6_lv2_usb_get_descriptor(&bridge, HANDLE, DEV, 128, 59) == GT6_LV2_OK);
    assert(memory[128] == 18 && memory[129] == 1);   /* device descriptor */
    assert(memory[128 + 8] == 0x6d && memory[128 + 9] == 0x04); /* Logitech */
    assert(memory[128 + 10] == 0x9b && memory[128 + 11] == 0xc2); /* G27 */
    assert(memory[128 + 18] == 9 && memory[128 + 19] == 2); /* configuration */
    assert(memory[128 + 18 + 9 + 9 + 9 + 2] == 0x81); /* interrupt IN EP */
    assert(gt6_lv2_usb_get_descriptor(&bridge, HANDLE, DEV, 1020, 59) == GT6_LV2_BAD_MEMORY);
}

static void test_transfers(void)
{
    const int32_t control = gt6_lv2_usb_open_pipe(&bridge, HANDLE, DEV, 0);
    const int32_t in = gt6_lv2_usb_open_pipe(&bridge, HANDLE, DEV, GT6_G27_EP_IN);
    const int32_t out = gt6_lv2_usb_open_pipe(&bridge, HANDLE, DEV, GT6_G27_EP_OUT);
    assert(control > 0 && in > 0 && out > 0);

    usb_request(200, 0x80, 6, 0x0100, 0, 18); /* GET_DESCRIPTOR(device) */
    const int32_t desc = gt6_lv2_usb_transfer_data(&bridge, HANDLE, control,
                                                    300, 18, 200, 100);
    assert(desc > 0);
    event(GT6_LV2_USB_TRANSFER_COMPLETE, (uint32_t)desc);
    assert(gt6_lv2_usb_get_transfer_status(&bridge, HANDLE, desc, 400, 404) == GT6_LV2_OK);
    assert(be32(400) == 0 && be32(404) == 18);
    assert(memory[300] == 18 && memory[301] == 1);

    usb_request(200, 0, 9, 1, 0, 0); /* SET_CONFIGURATION(1) */
    const int32_t cfg = gt6_lv2_usb_transfer_data(&bridge, HANDLE, control,
                                                   0, 0, 200, 110);
    assert(cfg >= 0);
    event(GT6_LV2_USB_TRANSFER_COMPLETE, (uint32_t)cfg);
    assert(bridge.bus.wheel.configuration == 1);

    Gt6G27Input input = {0};
    input.steering = 0x2345;
    input.throttle = 255;
    input.hat = 8;
    gt6_lv2_usb_set_input(&bridge, &input);
    const int32_t read = gt6_lv2_usb_transfer_data(&bridge, HANDLE, in,
                                                    300, 11, 0, 120);
    assert(read >= 0);
    event(GT6_LV2_USB_TRANSFER_COMPLETE, (uint32_t)read);
    assert(gt6_lv2_usb_get_transfer_status(&bridge, HANDLE, read, 400, 404) == GT6_LV2_OK);
    assert(be32(404) == 11);
    assert(memory[303] == ((0x2345 & 63)<<2) && memory[304] == (0x2345 >> 6));
    assert(memory[305] == 0); /* fully pressed accelerator on wire */

    memory[300] = 0x11; /* download+play slot 1, force type 0 */
    memory[301] = 0;
    for (int j = 302; j < 307; ++j) memory[j] = 0x7f;
    const int32_t write = gt6_lv2_usb_transfer_data(&bridge, HANDLE, out,
                                                     300, 7, 0, 130);
    assert(write >= 0);
    event(GT6_LV2_USB_TRANSFER_COMPLETE, (uint32_t)write);
    assert(gt6_lv2_usb_get_transfer_status(&bridge, HANDLE, write, 400, 404) == GT6_LV2_OK);
    assert(be32(404) == 7);
    assert(bridge.bus.wheel.ffb.enabled == 0); /* no motor output by default */

    assert(gt6_lv2_usb_close_pipe(&bridge, HANDLE, control) == GT6_LV2_OK);
    assert(gt6_lv2_usb_transfer_data(&bridge, HANDLE, control, 300, 18, 200, 135) < 0);
    assert(gt6_lv2_usb_close_pipe(&bridge, HANDLE, in) == GT6_LV2_OK);
    assert(gt6_lv2_usb_close_pipe(&bridge, HANDLE, out) == GT6_LV2_OK);
}

static void test_gt6_feature_report_stall(void)
{
    setup(); matching_driver();
    const int32_t control = gt6_lv2_usb_open_pipe(&bridge, HANDLE, DEV, 0);
    assert(control > 0);

    /* The full shifter calibration is supported. Keep status words
     * outside the 145-byte payload. Invalid report IDs must still stall. */
    usb_request(200, 0xa1, 0x01, 0x0300, 0, 0x0091);
    memset(memory + 512, 0xcd, 146);
    const int32_t calibration = gt6_lv2_usb_transfer_data(&bridge, HANDLE,
                                      control, 512, 145, 200, 149);
    assert(calibration > 0);
    event(GT6_LV2_USB_TRANSFER_COMPLETE, (uint32_t)calibration);
    assert(gt6_lv2_usb_get_transfer_status(&bridge, HANDLE, calibration,
                                           400, 404) == GT6_LV2_OK);
    assert(be32(400) == 0 && be32(404) == 145);
    for (unsigned i = 0; i < 145; ++i)
        assert(memory[512 + i] == (i == 0x11 || i == 0x1a ? 0xff : 0));
    assert(memory[657] == 0xcd && bridge.attached);

    usb_request(200, 0xa1, 0x01, 0x0301, 0, 0x0091);
    const int32_t rejected = gt6_lv2_usb_transfer_data(&bridge, HANDLE,
                                                        control, 300, 145,
                                                        200, 150);
    assert(rejected > 0);
    event(GT6_LV2_USB_TRANSFER_COMPLETE, (uint32_t)rejected);
    assert(gt6_lv2_usb_get_transfer_status(&bridge, HANDLE, rejected,
                                           400, 404) == GT6_LV2_OK);
    assert(be32(400) == 0x50); /* HC_CC_HALTED / endpoint STALL */
    assert(be32(404) == 0);
    assert(bridge.attached);
    assert(gt6_lv2_usb_get_device_list(&bridge, HANDLE, 100, 1) == 1);

    /* The G27 can still answer a subsequent standard request. */
    usb_request(200, 0x80, 0x06, 0x0100, 0, 18);
    const int32_t retry = gt6_lv2_usb_transfer_data(&bridge, HANDLE,
                                                     control, 300, 18,
                                                     200, 151);
    assert(retry > rejected);
    event(GT6_LV2_USB_TRANSFER_COMPLETE, (uint32_t)retry);
    assert(gt6_lv2_usb_get_transfer_status(&bridge, HANDLE, retry,
                                           400, 404) == GT6_LV2_OK);
    assert(be32(400) == 0 && be32(404) == 18);
    assert(memory[300] == 18 && memory[301] == 1);
}

static void test_safety(void)
{
    assert(gt6_lv2_usb_initialize(&bridge, 20) == GT6_LV2_BUSY);
    assert(gt6_lv2_usb_get_device_list(&bridge, HANDLE + 1, 100, 1) == GT6_LV2_INVALID);
    assert(gt6_lv2_usb_get_device_list(&bridge, HANDLE, 1022, 1) == GT6_LV2_BAD_MEMORY);
    assert(gt6_lv2_usb_get_descriptor_size(&bridge, HANDLE, DEV + 1) == GT6_LV2_INVALID);
    assert(gt6_lv2_usb_register_extra_ldd(&bridge, HANDLE, 1010, 64, 0x046d,
                                          0xc29b, 0xc29b) == GT6_LV2_BAD_MEMORY);
    assert(gt6_lv2_usb_receive_event(&bridge, HANDLE, 0, 48, 56) == GT6_LV2_BAD_MEMORY);

    const int32_t in = gt6_lv2_usb_open_pipe(&bridge, HANDLE, DEV, GT6_G27_EP_IN);
    assert(in > 0);
    assert(gt6_lv2_usb_transfer_data(&bridge, HANDLE, in, 300, 4097, 0, 99) == GT6_LV2_BAD_MEMORY);
    assert(gt6_lv2_usb_get_transfer_status(&bridge, HANDLE, 63, 400, 404) == GT6_LV2_INVALID);
    gt6_lv2_usb_set_connected(&bridge, 0);
    event(GT6_LV2_USB_DETACH, DEV);
    assert(gt6_lv2_usb_get_device_list(&bridge, HANDLE, 100, 1) == 0);
    assert(gt6_lv2_usb_transfer_data(&bridge, HANDLE, in, 300, 11, 0, 140) == GT6_LV2_INVALID);
    assert(bridge.bus.wheel.ffb.enabled == 0);
    gt6_lv2_usb_set_connected(&bridge, 1);
    event(GT6_LV2_USB_ATTACH, DEV);
    assert(gt6_lv2_usb_close_pipe(&bridge, HANDLE, in) == GT6_LV2_INVALID);
    assert(gt6_lv2_usb_finalize(&bridge, HANDLE) == GT6_LV2_OK);
    assert(gt6_lv2_usb_get_device_list(&bridge, HANDLE, 100, 1) == GT6_LV2_INVALID);
}

static void test_unregister_reconnect(void)
{
    setup(); matching_driver();
    const int32_t old_pipe = gt6_lv2_usb_open_pipe(&bridge, HANDLE, DEV, GT6_G27_EP_IN);
    assert(old_pipe > 0);
    assert(gt6_lv2_usb_unregister_ldd(&bridge, HANDLE) == GT6_LV2_OK);
    event(GT6_LV2_USB_DETACH, DEV);
    assert(gt6_lv2_usb_get_device_list(&bridge, HANDLE, 100, 1) == 0);
    assert(gt6_lv2_usb_register_extra_ldd(&bridge, HANDLE, 80, 14,
                                          0x046d, 0xc283, 0xc29b) == GT6_LV2_OK);
    event(GT6_LV2_USB_ATTACH, DEV);
    const int32_t new_pipe = gt6_lv2_usb_open_pipe(&bridge, HANDLE, DEV, GT6_G27_EP_IN);
    assert(new_pipe > 0 && new_pipe != old_pipe);
    assert(gt6_lv2_usb_transfer_data(&bridge, HANDLE, old_pipe, 300, 11, 0, 111) < 0);
    assert(gt6_lv2_usb_transfer_data(&bridge, HANDLE, new_pipe, 300, 11, 0, 112) >= 0);
}

static void test_saturated_events(void)
{
    setup(); matching_driver();
    const int32_t in = gt6_lv2_usb_open_pipe(&bridge, HANDLE, DEV, GT6_G27_EP_IN);
    assert(in > 0);
    int32_t first = -1, last = -1;
    for (int i = 0; i < GT6_LV2_USB_EVENTS + 6; ++i) {
        const int32_t id = gt6_lv2_usb_transfer_data(&bridge, HANDLE, in, 300, 11, 0, i);
        assert(id > 0);
        if (!i) first = id;
        last = id;
    }
    assert(last > GT6_LV2_USB_TRANSFERS);
    assert(gt6_lv2_usb_get_transfer_status(&bridge, HANDLE, (uint32_t)first,
                                           400, 404) == GT6_LV2_INVALID);
    assert(gt6_lv2_usb_get_transfer_status(&bridge, HANDLE, (uint32_t)last,
                                           400, 404) == GT6_LV2_OK);
    assert(bridge.event_count == GT6_LV2_USB_EVENTS);
    assert(bridge.dropped_events == 6);
    gt6_lv2_usb_set_connected(&bridge, 0);
    assert(bridge.event_count == 1); /* stale completion events dropped */
    event(GT6_LV2_USB_DETACH, DEV);
    assert(gt6_lv2_usb_receive_event(&bridge, HANDLE, 40, 48, 56) == GT6_LV2_NO_EVENT);
}

static void test_guest_memory_boundaries(void)
{
    setup(); matching_driver();
    const int32_t in = gt6_lv2_usb_open_pipe(&bridge, HANDLE, DEV, GT6_G27_EP_IN);
    assert(in > 0);
    const uint32_t addresses[] = { 0u, 1u, 1000u, 1016u, 1023u, 1024u,
                                   0xfffffffdu, 0xffffffffu };
    const uint32_t lengths[] = { 0u, 1u, 7u, 11u, 4096u, 0xffffffffu };
    for (size_t i = 0; i < sizeof addresses / sizeof addresses[0]; ++i) {
        for (size_t j = 0; j < sizeof lengths / sizeof lengths[0]; ++j) {
            const uint32_t ea = addresses[i], n = lengths[j];
            const int32_t result = gt6_lv2_usb_transfer_data(&bridge, HANDLE,
                                                               in, ea, n, 0, 150);
            if (n > 4096 || (n && (!ea || (uint64_t)ea + n > sizeof memory))) {
                assert(result == GT6_LV2_BAD_MEMORY);
            }
        }
        /* Guest setup packet must be fully in bounds, regardless of data. */
        if (addresses[i] && (uint64_t)addresses[i] + 8 > sizeof memory) {
            assert(gt6_lv2_usb_transfer_data(&bridge, HANDLE, in,
                                              300, 11, addresses[i], 160) == GT6_LV2_BAD_MEMORY);
        }
    }
    /* Out-of-range event pointers must not consume a pending event. */
    const size_t before = bridge.event_count;
    assert(gt6_lv2_usb_receive_event(&bridge, HANDLE, 1023, 48, 56) == GT6_LV2_BAD_MEMORY);
    assert(bridge.event_count == before);
}

int main(void)
{
    setup();
    matching_driver();
    test_device_descriptors();
    test_transfers();
    test_safety();
    test_gt6_feature_report_stall();
    test_unregister_reconnect();
    test_saturated_events();
    test_guest_memory_boundaries();
    puts("LV2 USB bridge: all tests passed");
    return 0;
}
