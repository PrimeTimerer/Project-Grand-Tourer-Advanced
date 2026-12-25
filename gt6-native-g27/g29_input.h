/* SPDX-License-Identifier: MIT
 * SDL2 raw axes/buttons -> the virtual G27 native report and FFB motion.
 * No SDL dependency: adapt the real wheel's axis numbers in the host layer.
 */
#ifndef GT6_G29_INPUT_H
#define GT6_G29_INPUT_H

#include "vusb_g27.h"
#include <stddef.h>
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
    float velocity;      /* -1..1; legacy 16ms-normalized wheel motion */
    float vel_smooth;    /* norm/sec; EMA-filtered (tau=20ms), clamped [-10, 10] */
    uint64_t last_time_ms;
    float last_position;
    uint8_t seen;
} Gt6G29Motion;

typedef struct {
    float steer;      /* [-1.0 .. +1.0], 0.0 = center */
    float throttle;   /* [ 0.0 .. +1.0], 0.0 = released */
    float brake;      /* [ 0.0 .. +1.0], 0.0 = released */
    float clutch;     /* [ 0.0 .. +1.0], 0.0 = released */
    uint32_t buttons; /* GT6_G27_* bitmask */
    uint8_t hat;      /* 0..7 = N..NW, 8 = centered */
    uint8_t gear;     /* 0 = neutral, 1..6 */
    uint8_t reverse;  /* 0/1 */
} Gt6GenericWheelInput;

/* DirectInput G29/G923 joystick button ordering from the native GT5
 * implementation. ORs buttons into raw and sets the shifter state. */
#define GT6_LOGITECH_VID   0x046du
#define GT6_G29_PID        0xc24fu
#define GT6_G923_PS_PID    0xc266u
#define GT6_G923_XBOX_PID  0xc26eu

/* Legacy raw-axis Logitech wheels (G29, G923 PS/PC, G923 Xbox/PC) that retain
 * the original direct Gt6G29RawInput fast path when not overridden. */
static inline int gt6_g29_is_legacy_raw_wheel(uint16_t vendor, uint16_t product)
{
    return vendor == GT6_LOGITECH_VID &&
           (product == GT6_G29_PID ||
            product == GT6_G923_PS_PID ||
            product == GT6_G923_XBOX_PID);
}

/* All Logitech FFB steering wheels compatible with the native G27 USB/FFB bridge.
 * Strictly excludes G29 PS3/PS4 pad mode (046d:c260) and non-Logitech VIDs. */
static inline int gt6_g29_is_supported_wheel(uint16_t vendor, uint16_t product)
{
    if (vendor != GT6_LOGITECH_VID) return 0;
    switch (product) {
    case 0xc24fu: /* G29 */
    case 0xc266u: /* G923 PS/PC */
    case 0xc26eu: /* G923 Xbox/PC */
    case 0xc267u: /* G923 PS variant */
    case 0xc26du: /* G923 Xbox variant */
    case 0xc272u: /* G PRO / RS50 Xbox & PC */
    case 0xc268u: /* G PRO PS/PC */
    case 0xc269u: /* G PRO PS variant */
    case 0xc276u: /* RS50 */
    case 0xc261u: /* G920 Xbox */
    case 0xc262u: /* G920 */
    case 0xc29bu: /* G27 */
    case 0xc29au: /* Driving Force GT */
    case 0xc299u: /* G25 */
    case 0xc298u: /* Driving Force Pro */
    case 0xc294u: /* Driving Force */
    case 0xc295u: /* MOMO Force */
    case 0xca03u: /* MOMO Racing */
        return 1;
    default:
        return 0;
    }
}

/* Ordinary gamepads and non-wheel pad modes that must never be claimed as
 * native steering wheels. */
static inline int gt6_is_excluded_gamepad(uint16_t vendor, uint16_t product)
{
    if (vendor == 0x054cu || /* Sony */
        vendor == 0x045eu || /* Microsoft */
        vendor == 0x057eu || /* Nintendo */
        vendor == 0x28deu || /* Valve */
        vendor == 0x2dc8u)   /* 8BitDo */
        return 1;
    if (vendor == GT6_LOGITECH_VID) {
        switch (product) {
        case 0xc260u: /* G29 PS3/PS4 pad mode */
        case 0xc216u: /* Dual Action */
        case 0xc218u: /* RumblePad 2 */
        case 0xc219u: /* Cordless RumblePad 2 */
        case 0xc21du: /* F310 */
        case 0xc21eu: /* F510 */
        case 0xc21fu: /* F710 */
            return 1;
        default:
            return 0;
        }
    }
    return 0;
}

/* Known non-Logitech FFB steering wheel bases (exact VID:PID pairs only;
 * multi-product vendor IDs are never wildcarded). */
static inline int gt6_is_known_universal_wheel(uint16_t vendor, uint16_t product)
{
    switch (vendor) {
    case 0x044fu: /* Thrustmaster */
        switch (product) {
        case 0xb653u: case 0xb654u: case 0xb65au: case 0xb65du:
        case 0xb65eu: case 0xb669u: case 0xb66du: case 0xb66eu:
        case 0xb677u: case 0xb67fu: case 0xb689u: case 0xb68du:
        case 0xb696u: case 0xb69bu:
            return 1;
        default:
            return 0;
        }
    case 0x0eb7u: /* Fanatec wheelbases (standalone pedals use gt6_is_known_aux_device) */
        if (product >= 0x0001u && product <= 0x0024u) return 1;
        switch (product) {
        case 0x0197u: case 0x01e9u: case 0x038eu: case 0x0e03u:
            return 1;
        default:
            return 0;
        }
    case 0x346eu: /* Moza */
        switch (product) {
        case 0x0000u: case 0x0002u: case 0x0004u: case 0x0005u:
        case 0x0006u: case 0x0010u: case 0x0012u: case 0x0016u:
            return 1;
        default:
            return 0;
        }
    case 0x0483u: /* Simagic / VRS */
        return product == 0x0522u || product == 0xa355u;
    case 0x3670u: /* Simagic */
        return product == 0x0500u || product == 0x0501u || product == 0x0502u;
    case 0x11ffu: /* PXN */
        switch (product) {
        case 0x0511u: case 0x2141u: case 0x3245u: case 0x3331u:
        case 0x3332u: case 0x3333u: case 0x3334u: case 0x3335u:
        case 0x3336u:
            return 1;
        default:
            return 0;
        }
    case 0x36e6u: /* PXN Direct Drive (VD4 and PXN DD wheelbases) */
        return product == 0x400du;
    case 0x3416u: /* Cammus */
        return product == 0x0301u || product == 0x0302u || product == 0x1018u;
    case 0x16d0u: /* Simucube / OpenFFBoard */
        switch (product) {
        case 0x0d5au: case 0x0d5fu: case 0x0d60u: case 0x0d61u:
        case 0x0ffbu:
            return 1;
        default:
            return 0;
        }
    case 0x2433u: /* Asetek */
        return product == 0xf300u || product == 0xf301u ||
               product == 0xf303u || product == 0xf306u;
    default:
        return 0;
    }
}

/* Known standalone USB racing auxiliaries (pedals, H-shifters, handbrakes)
 * that merge into the primary wheelbase (steer = none) and must never hijack
 * FFB ownership. */
static inline int gt6_is_known_aux_device(uint16_t vendor, uint16_t product)
{
    switch (vendor) {
    case 0x0eb7u: /* Fanatec standalone USB pedals */
        switch (product) {
        case 0x1839u: /* ClubSport Pedals V1/V2 */
        case 0x183bu: /* ClubSport Pedals V3 */
        case 0x6204u: /* CSL Elite Pedals */
        case 0x6205u: /* CSL Pedals LC */
        case 0x6206u: /* CSL Pedals */
            return 1;
        default:
            return 0;
        }
    case 0x3670u: /* Simagic standalone pedals (never match wheelbases 0x0500..0x0502) */
        switch (product) {
        case 0x0a03u: /* P1000 / P-HPR pedals */
        case 0x0a04u:
        case 0x1001u: /* P2000 pedals */
        case 0x1002u:
            return 1;
        default:
            return 0;
        }
    case 0x4785u: /* ODDOR-GEAR USB H-Shifter */
        return product == 0x7353u;
    case 0x1a86u: /* Velbootix standalone USB handbrake */
        return product == 0xb2e5u;
    default:
        return 0;
    }
}

static inline int gt6_ascii_icontains(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle) return 0;
    for (const char *h = hay; *h; ++h) {
        const char *a = h;
        const char *b = needle;
        while (*a && *b) {
            char ca = *a;
            char cb = *b;
            if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
            if (ca != cb) break;
            ++a;
            ++b;
        }
        if (*b == '\0') return 1;
    }
    return 0;
}

/* Extended aux check that also matches Simagic standalone pedals by USB product
 * name ("P1000", "P2000", "Pedal") on VID 0x3670 / 0x0483 while strictly
 * excluding known wheelbases and gamepads. */
static inline int gt6_is_known_aux_name(uint16_t vendor, uint16_t product,
                                        const char *name)
{
    if (gt6_is_known_aux_device(vendor, product)) return 1;
    if (gt6_is_known_universal_wheel(vendor, product) ||
        gt6_g29_is_supported_wheel(vendor, product) ||
        gt6_is_excluded_gamepad(vendor, product))
        return 0;
    if ((vendor == 0x3670u || vendor == 0x0483u) && name != NULL) {
        if (gt6_ascii_icontains(name, "P1000") ||
            gt6_ascii_icontains(name, "P2000") ||
            gt6_ascii_icontains(name, "Pedal"))
            return 1;
    }
    return 0;
}

void gt6_g29_decode_buttons(Gt6G29RawInput *raw, uint32_t pressed);
void gt6_g29_to_g27(const Gt6G29RawInput *raw, Gt6G27Input *out);
void gt6_generic_wheel_to_g27(const Gt6GenericWheelInput *in, Gt6G27Input *out);
void gt6_g29_motion_init(Gt6G29Motion *motion);
void gt6_g29_motion_update(Gt6G29Motion *motion, int16_t steering,
                            uint64_t now_ms);
void gt6_g29_motion_update_norm(Gt6G29Motion *m, float steer_norm,
                                uint64_t now_ms);

#ifdef __cplusplus
}
#endif
#endif
