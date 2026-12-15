/* SPDX-License-Identifier: MIT
 * Functional USB descriptor values and native input layout documented by
 * GIMX's G27 PS3 USB reverse engineering: https://gimx.fr/wiki/index.php?title=G27_PS3
 * This is independent emulator code, without RPCS3 implementation material.
 */
#include "vusb_g27.h"
#include <string.h>

/* Native G27: USB 2.0, single HID interface, two interrupt endpoints. */
static const uint8_t device_descriptor[18] = {
    18, 1, 0x00, 0x02, 0, 0, 0, 16,
    0x6d, 0x04, 0x9b, 0xc2, 0x38, 0x12, 0, 2, 0, 1
};

static const uint8_t configuration_descriptor[41] = {
    9, 2, 41, 0, 1, 1, 0, 0x80, 0x31,
    9, 4, 0, 0, 2, 3, 0, 0, 0xfe,
    9, 0x21, 0x11, 0x01, 0x21, 1, 0x22, GT6_G27_REPORT_DESCRIPTOR_LEN, 0,
    7, 5, 0x81, 3, 16, 0, 2,
    7, 5, 0x01, 3, 16, 0, 2
};

/* G27's native-mode HID report descriptor retains the compatibility-mode HID
 * item definitions, with three extra zero bytes before End Collection; the
 * actual native interrupt input is nevertheless 11 bytes. The documented PS3
 * session does not fetch this report descriptor. Keep descriptor and native
 * input handling independent until a hardware trace can verify the quirk. */
static const uint8_t report_descriptor[] = {
    0x05,0x01, 0x09,0x04, 0xa1,0x01, 0xa1,0x02,
    0x95,0x01, 0x75,0x0a, 0x15,0x00, 0x26,0xff,0x03,
    0x35,0x00, 0x46,0xff,0x03, 0x09,0x30, 0x81,0x02,
    0x95,0x0c, 0x75,0x01, 0x25,0x01, 0x45,0x01,
    0x05,0x09, 0x19,0x01, 0x29,0x0c, 0x81,0x02,
    0x95,0x02, 0x06,0x00,0xff, 0x09,0x01, 0x81,0x02,
    0x05,0x01, 0x09,0x31, 0x26,0xff,0x00, 0x46,0xff,0x00,
    0x95,0x01, 0x75,0x08, 0x81,0x02,
    0x25,0x07, 0x46,0x3b,0x01, 0x75,0x04, 0x65,0x14,
    0x09,0x39, 0x81,0x42, 0x75,0x01, 0x95,0x04,
    0x65,0x00, 0x06,0x00,0xff, 0x09,0x01,
    0x25,0x01, 0x45,0x01, 0x81,0x02,
    0x95,0x02, 0x75,0x08, 0x26,0xff,0x00, 0x46,0xff,0x00,
    0x09,0x02, 0x81,0x02, 0xc0,
    0xa1,0x02, 0x26,0xff,0x00, 0x46,0xff,0x00,
    0x95,0x07, 0x75,0x08, 0x09,0x03, 0x91,0x02,
    0x00,0x00,0x00, 0xc0,0xc0
};

_Static_assert(sizeof report_descriptor==GT6_G27_REPORT_DESCRIPTOR_LEN, "G27 HID length");

static const uint8_t lang_descriptor[] = { 4, 3, 0x09, 0x04 };
static const uint8_t product_descriptor[] = {
    34, 3, 'G',0, '2',0, '7',0, ' ',0, 'R',0, 'a',0, 'c',0, 'i',0,
    'n',0, 'g',0, ' ',0, 'W',0, 'h',0, 'e',0, 'e',0, 'l',0
};

void gt6_vusb_g27_init(Gt6VirtualG27 *device)
{
    if (!device) return;
    memset(device, 0, sizeof *device);
    device->input.steering = 0x2000;
    device->input.hat = 8;
    device->input.shifter_x = 128;
    device->input.shifter_y = 128;
    device->protocol = 1;
    device->wheel_range_deg = GT6_G29_PHYSICAL_RANGE;
    gt6_ffb_init(&device->ffb);
}

void gt6_vusb_g27_set_input(Gt6VirtualG27 *device, const Gt6G27Input *input)
{
    if (!device || !input) return;
    device->input = *input;
    if (device->input.steering > 0x3fff) device->input.steering = 0x3fff;
    if (device->input.hat > 8) device->input.hat = 8;
    if (device->input.gear > 6) device->input.gear = 0;
}

static Gt6UsbStatus copy_response(const uint8_t *src, size_t size,
                                   uint8_t *dst, size_t capacity,
                                   size_t *transferred)
{
    if (!transferred || (capacity && !dst)) return GT6_USB_BAD_ARGUMENT;
    const size_t n = size < capacity ? size : capacity;
    if (n) memcpy(dst, src, n);
    *transferred = n;
    return GT6_USB_OK;
}

Gt6UsbStatus gt6_vusb_g27_descriptor(uint8_t type, uint8_t index,
                                      uint8_t *dst, size_t capacity,
                                      size_t *transferred)
{
    if (!transferred) return GT6_USB_BAD_ARGUMENT;
    *transferred = 0;
    switch (type) {
    case 1: if (index == 0) return copy_response(device_descriptor, sizeof device_descriptor, dst, capacity, transferred); break;
    case 2: if (index == 0) return copy_response(configuration_descriptor, sizeof configuration_descriptor, dst, capacity, transferred); break;
    case 3:
        if (index == 0) return copy_response(lang_descriptor, sizeof lang_descriptor, dst, capacity, transferred);
        if (index == 2) return copy_response(product_descriptor, sizeof product_descriptor, dst, capacity, transferred);
        break;
    case 0x21: if (index == 0) return copy_response(configuration_descriptor + 18, 9, dst, capacity, transferred); break;
    case 0x22: if (index == 0) return copy_response(report_descriptor, sizeof report_descriptor, dst, capacity, transferred); break;
    }
    return GT6_USB_UNSUPPORTED;
}

float gt6_vusb_g27_range_scale(const Gt6VirtualG27 *device)
{
    if (!device || !device->wheel_range_deg) return 1.f;
    return (float)GT6_G29_PHYSICAL_RANGE / device->wheel_range_deg;
}

static void make_input(const Gt6VirtualG27 *device, uint8_t dst[GT6_G27_INPUT_LEN])
{
    const Gt6G27Input *in=&device->input;
    const uint32_t b = in->buttons;
    /* G27 reports full lock at the ends of its guest-selected range. */
    int32_t centered=(int32_t)(in->steering & 0x3fff)-8192;
    const unsigned range=device->wheel_range_deg ? device->wheel_range_deg :
                                                GT6_G29_PHYSICAL_RANGE;
    centered=centered*GT6_G29_PHYSICAL_RANGE/(int32_t)range;
    if (centered < -8192) centered=-8192;
    if (centered > 8191) centered=8191;
    const uint16_t x=(uint16_t)(centered+8192);
    dst[0] = (uint8_t)((in->hat & 15) |
        ((b & GT6_G27_CROSS)   ? 0x10 : 0) | ((b & GT6_G27_SQUARE)   ? 0x20 : 0) |
        ((b & GT6_G27_CIRCLE)  ? 0x40 : 0) | ((b & GT6_G27_TRIANGLE) ? 0x80 : 0));
    dst[1] = (uint8_t)(
        ((b & GT6_G27_R1) ? 1 : 0)    | ((b & GT6_G27_L1) ? 2 : 0) |
        ((b & GT6_G27_R2) ? 4 : 0)    | ((b & GT6_G27_L2) ? 8 : 0) |
        ((b & GT6_G27_SELECT) ? 16 : 0) | ((b & GT6_G27_START) ? 32 : 0) |
        ((b & GT6_G27_R3) ? 64 : 0)   | ((b & GT6_G27_L3) ? 128 : 0));
    dst[2] = (uint8_t)((in->gear ? (1u << (in->gear - 1)) : 0) |
        ((b & GT6_G27_R4) ? 0x40 : 0) | ((b & GT6_G27_R5) ? 0x80 : 0));
    /* Bits 0/1 are buttons, bits 2..7 are the six low steering bits.
     * Independently confirmed by the GIMX native USB table and GT5/RPCS3. */
    dst[3] = (uint8_t)(((x & 63) << 2) | ((b & GT6_G27_L4) ? 1 : 0) |
                       ((b & GT6_G27_L5) ? 2 : 0));
    dst[4] = (uint8_t)(x >> 6);
    dst[5] = (uint8_t)(255 - in->throttle);
    dst[6] = (uint8_t)(255 - in->brake);
    dst[7] = (uint8_t)(255 - in->clutch);
    dst[8] = in->shifter_x;
    dst[9] = in->shifter_y;
    dst[10] = (uint8_t)(0x1e | (range > 360 ? 0x80 : 0) |
                         (in->reverse ? 0x41 : 0) |
                         ((b & GT6_G27_STICK_DOWN) ? 0x40 : 0));
}

Gt6UsbStatus gt6_vusb_g27_interrupt_in(const Gt6VirtualG27 *device,
                                       uint8_t endpoint, uint8_t *dst,
                                       size_t capacity, size_t *transferred)
{
    if (!device || !transferred) return GT6_USB_BAD_ARGUMENT;
    *transferred = 0;
    if (endpoint != GT6_G27_EP_IN) return GT6_USB_UNSUPPORTED;
    uint8_t report[GT6_G27_INPUT_LEN];
    make_input(device, report);
    return copy_response(report, sizeof report, dst, capacity, transferred);
}

Gt6UsbStatus gt6_vusb_g27_interrupt_out(Gt6VirtualG27 *device,
                                        uint8_t endpoint, const uint8_t *src,
                                        size_t length, uint64_t now_ms)
{
    if (!device || !src) return GT6_USB_BAD_ARGUMENT;
    if (endpoint != GT6_G27_EP_OUT) return GT6_USB_UNSUPPORTED;
    /* The native report contains one seven-byte Classic command. GT5
     * and RPCS3 both decode the first seven bytes of larger USB transfers.
     * The G27 USB descriptor has no Report ID. A leading zero is part of
     * the raw packet, not an envelope. Ignore padding after the command. */
    if (length < GT6_FFB_REPORT_SIZE || length > 16)
        return GT6_USB_BAD_LENGTH;
    /* Native G27 extended commands are device configuration, not force
     * slots. Maintain virtual range as in GT5/RPCS3. No host driver/LED I/O. */
    if (src[0]==0xf8) {
        unsigned range=0;
        switch (src[1]) {
        case 0x02: range=200; break;
        case 0x03: range=900; break;
        case 0x81: range=(unsigned)src[2] | ((unsigned)src[3]<<8); break;
        case 0x09: case 0x0a: case 0x12:
            return GT6_USB_OK; /* fixed native G27 identity; optional LEDs */
        default:
            ++device->ffb.unsupported_reports;
            return GT6_USB_OK;
        }
        if (range>=40 && range<=900) device->wheel_range_deg=(uint16_t)range;
        else ++device->ffb.unsupported_reports;
        return GT6_USB_OK;
    }
    const Gt6FfbResult result = gt6_ffb_report(&device->ffb,src,
                                         GT6_FFB_REPORT_SIZE,now_ms);
    /* USB ACK is independent of whether an effect is recognized. A
     * syntactically valid USB packet with an empty slot mask is harmless. */
    if (result==GT6_FFB_INVALID) ++device->ffb.unsupported_reports;
    return GT6_USB_OK;
}

Gt6UsbStatus gt6_vusb_g27_control(Gt6VirtualG27 *device,
                                  uint8_t bmRequestType, uint8_t bRequest,
                                  uint16_t wValue, uint16_t wIndex,
                                  uint8_t *data, size_t length,
                                  size_t *transferred, uint64_t now_ms)
{
    if (!device || !transferred) return GT6_USB_BAD_ARGUMENT;
    *transferred = 0;

    if (bmRequestType == 0x80 && bRequest == 6)
        return gt6_vusb_g27_descriptor((uint8_t)(wValue >> 8),
                                       (uint8_t)wValue, data, length, transferred);
    if (bmRequestType == 0x81 && bRequest == 6 && wIndex == 0)
        return gt6_vusb_g27_descriptor((uint8_t)(wValue >> 8),
                                       (uint8_t)wValue, data, length, transferred);
    if (bmRequestType == 0x80 && bRequest == 8) /* GET_CONFIGURATION */
        return copy_response(&device->configuration, 1, data, length, transferred);
    if (bmRequestType == 0 && bRequest == 9) { /* SET_CONFIGURATION */
        if (wValue != 0 && wValue != 1) return GT6_USB_UNSUPPORTED;
        device->configuration = (uint8_t)wValue;
        if (!wValue) gt6_ffb_reset_effects(&device->ffb);
        return GT6_USB_OK;
    }
    if (bmRequestType == 0x01 && bRequest == 11 &&
        wIndex == 0 && wValue == 0 && length == 0) /* SET_INTERFACE alt 0 */
        return GT6_USB_OK;
    if (bmRequestType == 0x81 && bRequest == 10 && wIndex == 0 && wValue == 0) {
        static const uint8_t alternate=0;
        return copy_response(&alternate,1,data,length,transferred);
    }
    if (bmRequestType == 0x80 && bRequest == 0) { /* GET_STATUS */
        static const uint8_t status[] = { 0, 0 };
        return copy_response(status, 2, data, length, transferred);
    }
    if (bmRequestType == 0x21 && wIndex == 0) { /* HID class / OUT */
        if (bRequest == 9 && (wValue >> 8) == 2) { /* SET_REPORT(output) */
            const Gt6UsbStatus result = gt6_vusb_g27_interrupt_out(
                device, GT6_G27_EP_OUT, data, length, now_ms);
            if (result == GT6_USB_OK) *transferred = length;
            return result;
        }
        if (bRequest == 10) { device->idle = (uint8_t)(wValue >> 8); return GT6_USB_OK; }
        if (bRequest == 11) { device->protocol = (uint8_t)wValue; return GT6_USB_OK; }
    }
    if (bmRequestType == 0xa1 && wIndex == 0) { /* HID class / IN */
        if (bRequest == 1 && (wValue >> 8) == 1)
            return gt6_vusb_g27_interrupt_in(device, GT6_G27_EP_IN,
                                              data, length, transferred);
        /* GT6 liblgff (func_00B22CD0 / func_00B24E9C) issues GET_REPORT(FEATURE, id=0,
         * wLength=0x91 = 145 bytes) when dst[10]&0x08 announces an H-shifter, reading
         * shifter X/Y calibration min/max from [0x10]=Xmin, [0x1A]=Xmax, [0x1B]=Ymin,
         * [0x11]=Ymax. Returning full 0..255 bounds passes dst[8..9] through 1:1 instead
         * of stalling and clamping shifter_x/y to [0, 0] (issue #89). Short probes stay STALL. */
        if (bRequest == 1 && wValue == 0x0300u && length >= GT6_G27_FEATURE_CALIB_LEN) {
            uint8_t calib[GT6_G27_FEATURE_CALIB_LEN];
            memset(calib, 0, sizeof calib);
            calib[0x10] = 0x00u; /* shifter X min */
            calib[0x1A] = 0xFFu; /* shifter X max */
            calib[0x1B] = 0x00u; /* shifter Y min */
            calib[0x11] = 0xFFu; /* shifter Y max */
            return copy_response(calib, sizeof calib, data, length, transferred);
        }
        if (bRequest == 2) return copy_response(&device->idle, 1, data, length, transferred);
        if (bRequest == 3) return copy_response(&device->protocol, 1, data, length, transferred);
    }
    return GT6_USB_UNSUPPORTED;
}
