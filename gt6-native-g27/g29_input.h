/* SPDX-License-Identifier: MIT
 * SDL2 raw axes/buttons -> the virtual G27 native report and FFB motion.
 * No SDL dependency: adapt the real wheel's axis numbers in the host layer.
 */
#ifndef GT6_G29_INPUT_H
#define GT6_G29_INPUT_H

#include "vusb_g27.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int16_t steer, throttle, brake, clutch;
    uint8_t throttle_rests_high, brake_rests_high, clutch_rests_high;
    uint8_t clutch_present; /* 0 if the axis has not been detected/mapped */
    uint8_t hat_bits; /* SDL hat: up=1, right=2, down=4, left=8 */
    uint8_t gear, reverse; /* H-shifter buttons, if present */
    uint32_t g27_buttons; /* logical buttons already mapped by host config */
} Gt6G29RawInput;

typedef struct {
    float position;      /* -1..1; for spring force */
    float velocity;      /* -1..1; for damping force */
    uint64_t last_time_ms;
    float last_position;
    uint8_t seen;
} Gt6G29Motion;

/* DirectInput G29/G923 joystick button ordering from the native GT5
 * implementation. ORs buttons into raw and sets the shifter state. */
#define GT6_LOGITECH_VID   0x046du
#define GT6_G29_PID        0xc24fu
#define GT6_G923_PS_PID    0xc266u
#define GT6_G923_XBOX_PID  0xc26eu

/* Logitech wheels compatible with the native G27 USB/FFB bridge:
 * G29 (046d:c24f) and G923 PlayStation/PC (046d:c266) or Xbox/PC (046d:c26e).
 * Excludes G29 PS4 mode (046d:c260) and non-Logitech devices. */
static inline int gt6_g29_is_supported_wheel(uint16_t vendor, uint16_t product)
{
    return vendor == GT6_LOGITECH_VID &&
           (product == GT6_G29_PID ||
            product == GT6_G923_PS_PID ||
            product == GT6_G923_XBOX_PID);
}

void gt6_g29_decode_buttons(Gt6G29RawInput *raw, uint32_t pressed);
void gt6_g29_to_g27(const Gt6G29RawInput *raw, Gt6G27Input *out);
void gt6_g29_motion_init(Gt6G29Motion *motion);
void gt6_g29_motion_update(Gt6G29Motion *motion, int16_t steering,
                            uint64_t now_ms);

#ifdef __cplusplus
}
#endif
#endif
