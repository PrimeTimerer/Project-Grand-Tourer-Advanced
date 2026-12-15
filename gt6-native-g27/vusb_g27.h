/* SPDX-License-Identifier: MIT
 * Standalone PS3-side Logitech G27 native-mode USB device model.
 * Does NOT implement ps3recomp's LV2 sys_usbd_* syscall dispatch.
 */
#ifndef GT6_VUSB_G27_H
#define GT6_VUSB_G27_H

#include "ffb_core.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    GT6_G27_VID = 0x046d,
    GT6_G27_PID = 0xc29b,
    GT6_G27_INPUT_LEN = 11,
    GT6_G27_REPORT_DESCRIPTOR_LEN = 133,
    GT6_G27_FEATURE_CALIB_LEN = 145,
    GT6_G27_EP_IN = 0x81,
    GT6_G27_EP_OUT = 0x01,
    GT6_G29_PHYSICAL_RANGE = 900
};

/* Logical G27 native input buttons; combine as a 32-bit bitfield. */
typedef enum {
    GT6_G27_CROSS   = 1u << 0, GT6_G27_SQUARE   = 1u << 1,
    GT6_G27_CIRCLE  = 1u << 2, GT6_G27_TRIANGLE = 1u << 3,
    GT6_G27_R1      = 1u << 4, GT6_G27_L1       = 1u << 5,
    GT6_G27_R2      = 1u << 6, GT6_G27_L2       = 1u << 7,
    GT6_G27_SELECT  = 1u << 8, GT6_G27_START    = 1u << 9,
    GT6_G27_R3      = 1u << 10, GT6_G27_L3      = 1u << 11,
    GT6_G27_R4      = 1u << 12, GT6_G27_R5      = 1u << 13,
    GT6_G27_L4      = 1u << 14, GT6_G27_L5      = 1u << 15,
    GT6_G27_STICK_DOWN = 1u << 16
} Gt6G27Button;

typedef struct {
    uint16_t steering;       /* 0..16383, center 8192 */
    uint8_t throttle;        /* 0 released .. 255 pressed */
    uint8_t brake;
    uint8_t clutch;
    uint8_t hat;             /* N=0, NE=1, ..., NW=7, released=8 */
    uint8_t gear;            /* 0 neutral, 1..6 engaged */
    uint8_t reverse;         /* 0 or 1 */
    uint8_t shifter_x;       /* center 128 */
    uint8_t shifter_y;       /* center 128 */
    uint32_t buttons;
} Gt6G27Input;

typedef struct {
    Gt6G27Input input;
    Gt6Ffb ffb;
    uint16_t wheel_range_deg; /* guest-selected rotation, physical G29 900 degrees */
    uint8_t configuration;
    uint8_t idle;
    uint8_t protocol;
} Gt6VirtualG27;

typedef enum {
    GT6_USB_OK = 0,
    GT6_USB_BAD_ARGUMENT = -1,
    GT6_USB_UNSUPPORTED = -2,
    GT6_USB_BAD_LENGTH = -3
} Gt6UsbStatus;

void gt6_vusb_g27_init(Gt6VirtualG27 *device);
void gt6_vusb_g27_set_input(Gt6VirtualG27 *device, const Gt6G27Input *input);
/* Ratio of physical G29 rotation to the currently requested virtual range. */
float gt6_vusb_g27_range_scale(const Gt6VirtualG27 *device);

/* Descriptor contents use USB wire byte order (little-endian). Descriptor
 * requests may legally return fewer bytes than the full descriptor length. */
Gt6UsbStatus gt6_vusb_g27_descriptor(uint8_t type, uint8_t index,
                                      uint8_t *dst, size_t capacity,
                                      size_t *transferred);

/* Implements standard USB requests plus HID Get/Set_Report, Idle, Protocol.
 * bmRequestType, bRequest, wValue and wIndex are USB SETUP fields.
 * 'data' is the control stage: write for OUT, read for IN.
 */
Gt6UsbStatus gt6_vusb_g27_control(Gt6VirtualG27 *device,
                                  uint8_t bmRequestType, uint8_t bRequest,
                                  uint16_t wValue, uint16_t wIndex,
                                  uint8_t *data, size_t length,
                                  size_t *transferred, uint64_t now_ms);

/* Interrupt endpoint data stage; use the documented endpoint addresses. */
Gt6UsbStatus gt6_vusb_g27_interrupt_in(const Gt6VirtualG27 *device,
                                       uint8_t endpoint, uint8_t *dst,
                                       size_t capacity, size_t *transferred);
Gt6UsbStatus gt6_vusb_g27_interrupt_out(Gt6VirtualG27 *device,
                                        uint8_t endpoint, const uint8_t *src,
                                        size_t length, uint64_t now_ms);

#ifdef __cplusplus
}
#endif
#endif
