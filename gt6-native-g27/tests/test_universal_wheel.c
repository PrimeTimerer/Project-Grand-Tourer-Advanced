/* SPDX-License-Identifier: MIT
 * Unit tests for universal steering wheel identification, normalized
 * Gt6GenericWheelInput conversion, motion velocity clamping, and end-to-end
 * virtual G27 11-byte HID IN report generation.
 */
#include "../g29_input.h"
#include "../vusb_g27.h"
#include "../ffb_pump.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int g_passed = 0;
static int g_failed = 0;

static void check_cond(int cond, const char *expr, int line)
{
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        fprintf(stderr, "FAIL [line %d]: %s\n", line, expr);
    }
}

#define CHECK(expr) check_cond(!!(expr), #expr, __LINE__)

typedef struct {
    uint16_t vid;
    uint16_t pid;
} VidPid;

static void test_logitech_supported_allowlist(void)
{
    static const VidPid accepted[] = {
        { 0x046du, 0xc24fu }, /* G29 */
        { 0x046du, 0xc266u }, /* G923 PS/PC */
        { 0x046du, 0xc26eu }, /* G923 Xbox/PC */
        { 0x046du, 0xc272u }, /* RS50 / G PRO Xbox & PC */
        { 0x046du, 0xc268u }, /* G PRO PS */
        { 0x046du, 0xc269u }, /* G PRO PS variant */
        { 0x046du, 0xc276u }, /* RS50 */
        { 0x046du, 0xc261u }, /* G920 Xbox */
        { 0x046du, 0xc262u }, /* G920 */
        { 0x046du, 0xc29bu }, /* G27 */
        { 0x046du, 0xc29au }, /* DFGT */
        { 0x046du, 0xc299u }, /* G25 */
        { 0x046du, 0xc298u }, /* DFP */
        { 0x046du, 0xc294u }, /* Driving Force */
        { 0x046du, 0xc295u }, /* MOMO Force */
        { 0x046du, 0xca03u }, /* MOMO Racing */
    };
    static const VidPid rejected[] = {
        { 0x046du, 0xc260u }, /* G29 PS3-pad mode */
        { 0x046du, 0xc21du }, /* F310 */
        { 0x046du, 0xc21fu }, /* F710 */
        { 0x054cu, 0x0ce6u }, /* DualSense */
        { 0x045eu, 0x02eau }, /* Xbox One */
        { 0x054cu, 0xc24fu }, /* Wrong vendor with G29 PID */
        { 0x0000u, 0x0000u }, /* Null VID:PID */
    };

    for (size_t i = 0; i < sizeof(accepted) / sizeof(accepted[0]); ++i) {
        CHECK(gt6_g29_is_supported_wheel(accepted[i].vid, accepted[i].pid) == 1);
        CHECK(gt6_is_excluded_gamepad(accepted[i].vid, accepted[i].pid) == 0);
    }
    for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); ++i) {
        CHECK(gt6_g29_is_supported_wheel(rejected[i].vid, rejected[i].pid) == 0);
    }
}

static void test_legacy_raw_wheel_predicate(void)
{
    static const VidPid legacy[] = {
        { 0x046du, 0xc24fu }, /* G29 */
        { 0x046du, 0xc266u }, /* G923 PS */
        { 0x046du, 0xc26eu }, /* G923 Xbox */
    };
    static const VidPid non_legacy[] = {
        { 0x046du, 0xc272u }, /* RS50 / G PRO Xbox & PC */
        { 0x046du, 0xc268u }, /* G PRO PS */
        { 0x046du, 0xc269u }, /* G PRO PS variant */
        { 0x046du, 0xc276u }, /* RS50 */
        { 0x046du, 0xc261u }, /* G920 */
        { 0x046du, 0xc262u }, /* G920 */
        { 0x046du, 0xc29bu }, /* G27 */
        { 0x046du, 0xc260u }, /* G29 PS3-pad mode */
        { 0x11ffu, 0x0511u }, /* PXN VD4 */
        { 0x0eb7u, 0x0020u }, /* Fanatec CSL DD */
        { 0x054cu, 0xc24fu }, /* Wrong vendor */
    };

    for (size_t i = 0; i < sizeof(legacy) / sizeof(legacy[0]); ++i) {
        CHECK(gt6_g29_is_legacy_raw_wheel(legacy[i].vid, legacy[i].pid) == 1);
    }
    for (size_t i = 0; i < sizeof(non_legacy) / sizeof(non_legacy[0]); ++i) {
        CHECK(gt6_g29_is_legacy_raw_wheel(non_legacy[i].vid, non_legacy[i].pid) == 0);
    }
}

static void test_universal_wheels_and_excluded_gamepads(void)
{
    static const VidPid universal_wheels[] = {
        { 0x044fu, 0xb66eu }, /* Thrustmaster T300RS */
        { 0x044fu, 0xb65du }, /* Thrustmaster T500RS */
        { 0x044fu, 0xb696u }, /* Thrustmaster T248 */
        { 0x044fu, 0xb669u }, /* Thrustmaster TX */
        { 0x0eb7u, 0x0020u }, /* Fanatec CSL DD */
        { 0x346eu, 0x0004u }, /* Moza R9 */
        { 0x346eu, 0x0005u }, /* Moza R5 */
        { 0x0483u, 0x0522u }, /* Simagic Alpha */
        { 0x3670u, 0x0500u }, /* Simagic Alpha (new VID) */
        { 0x11ffu, 0x0511u }, /* PXN legacy */
        { 0x11ffu, 0x3245u }, /* PXN V10 */
        { 0x36e6u, 0x400du }, /* PXN VD4 Direct Drive */
        { 0x3416u, 0x0301u }, /* Cammus C5 */
        { 0x16d0u, 0x0d5au }, /* Simucube */
        { 0x2433u, 0xf300u }, /* Asetek */
    };
    static const VidPid excluded_pads[] = {
        { 0x046du, 0xc260u }, /* G29 PS3-pad mode */
        { 0x046du, 0xc21du }, /* Logitech F310 */
        { 0x054cu, 0x05c4u }, /* Sony DS4 v1 */
        { 0x054cu, 0x09ccu }, /* Sony DS4 v2 */
        { 0x054cu, 0x0ce6u }, /* Sony DualSense */
        { 0x045eu, 0x028eu }, /* Microsoft Xbox 360 */
        { 0x045eu, 0x02eau }, /* Microsoft Xbox One */
        { 0x045eu, 0x0b12u }, /* Microsoft Xbox Series */
        { 0x057eu, 0x2009u }, /* Nintendo Switch Pro */
        { 0x28deu, 0x1142u }, /* Valve Steam Controller */
        { 0x2dc8u, 0x3106u }, /* 8BitDo */
    };

    for (size_t i = 0; i < sizeof(universal_wheels) / sizeof(universal_wheels[0]); ++i) {
        CHECK(gt6_is_known_universal_wheel(universal_wheels[i].vid, universal_wheels[i].pid) == 1);
        CHECK(gt6_is_excluded_gamepad(universal_wheels[i].vid, universal_wheels[i].pid) == 0);
        CHECK(gt6_g29_is_supported_wheel(universal_wheels[i].vid, universal_wheels[i].pid) == 0);
    }

    for (size_t i = 0; i < sizeof(excluded_pads) / sizeof(excluded_pads[0]); ++i) {
        CHECK(gt6_is_excluded_gamepad(excluded_pads[i].vid, excluded_pads[i].pid) == 1);
        CHECK(gt6_is_known_universal_wheel(excluded_pads[i].vid, excluded_pads[i].pid) == 0);
        CHECK(gt6_g29_is_supported_wheel(excluded_pads[i].vid, excluded_pads[i].pid) == 0);
    }

    /* Multi-product vendors must not match unknown/arbitrary PIDs. */
    CHECK(gt6_is_known_universal_wheel(0x044fu, 0xffffu) == 0);
    CHECK(gt6_is_known_universal_wheel(0x0483u, 0x1234u) == 0);
    CHECK(gt6_is_known_universal_wheel(0x11ffu, 0xffffu) == 0);
    CHECK(gt6_is_known_universal_wheel(0x36e6u, 0xffffu) == 0);

    /* Standalone Fanatec pedals and ODDOR-GEAR Shifter must be classified as
     * aux devices ONLY, never as primary universal wheels (Issue #58 & #32). */
    static const VidPid aux_devices[] = {
        { 0x0eb7u, 0x1839u }, /* Fanatec CSP V1/V2 */
        { 0x0eb7u, 0x183bu }, /* Fanatec CSP V3 */
        { 0x0eb7u, 0x6204u }, /* Fanatec CSL Elite Pedals */
        { 0x0eb7u, 0x6205u }, /* Fanatec CSL Pedals LC */
        { 0x0eb7u, 0x6206u }, /* Fanatec CSL Pedals */
        { 0x4785u, 0x7353u }, /* ODDOR-GEAR USB H-Shifter */
        { 0x1a86u, 0xb2e5u }, /* Velbootix standalone USB handbrake */
    };
    for (size_t i = 0; i < sizeof(aux_devices) / sizeof(aux_devices[0]); ++i) {
        CHECK(gt6_is_known_aux_device(aux_devices[i].vid, aux_devices[i].pid) == 1);
        CHECK(gt6_is_known_universal_wheel(aux_devices[i].vid, aux_devices[i].pid) == 0);
        CHECK(gt6_g29_is_supported_wheel(aux_devices[i].vid, aux_devices[i].pid) == 0);
        CHECK(gt6_is_excluded_gamepad(aux_devices[i].vid, aux_devices[i].pid) == 0);
    }
    /* Wheelbases and gamepads must never match gt6_is_known_aux_device. */
    CHECK(gt6_is_known_aux_device(0x0eb7u, 0x0020u) == 0);
    CHECK(gt6_is_known_aux_device(0x36e6u, 0x400du) == 0);
    CHECK(gt6_is_known_aux_device(0x046du, 0xc272u) == 0);
    CHECK(gt6_is_known_aux_device(0x054cu, 0x0ce6u) == 0);
}

static void test_generic_wheel_to_g27(void)
{
    Gt6G27Input out;
    Gt6GenericWheelInput in;

    /* NULL input produces safe neutral output. */
    gt6_generic_wheel_to_g27(NULL, &out);
    CHECK(out.steering == 8192u);
    CHECK(out.throttle == 0u && out.brake == 0u && out.clutch == 0u);
    CHECK(out.hat == 8u && out.gear == 0u && out.reverse == 0u);
    CHECK(out.shifter_x == 128u && out.shifter_y == 128u);
    CHECK(out.buttons == 0u);

    /* Steering center, extrema, out-of-range clamping, and NaN safety. */
    memset(&in, 0, sizeof(in));
    in.hat = 8u;
    in.steer = 0.0f;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.steering == 8192u);

    in.steer = -1.0f;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.steering == 0u);

    in.steer = 1.0f;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.steering == 16383u);

    in.steer = -2.5f;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.steering == 0u);

    in.steer = 5.0f;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.steering == 16383u);

    in.steer = nanf("");
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.steering == 8192u);

    /* Pedal normalization [0.0..1.0] -> [0..255] with clamping. */
    memset(&in, 0, sizeof(in));
    in.hat = 8u;
    in.throttle = 0.0f;
    in.brake = 0.5f;
    in.clutch = 1.0f;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.throttle == 0u);
    CHECK(out.brake == 128u);
    CHECK(out.clutch == 255u);

    in.throttle = -0.2f;
    in.brake = 1.5f;
    in.clutch = -10.0f;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.throttle == 0u);
    CHECK(out.brake == 255u);
    CHECK(out.clutch == 0u);

    in.throttle = 1.5f;
    in.brake = -0.2f;
    in.clutch = 1.5f;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.throttle == 255u);
    CHECK(out.brake == 0u);
    CHECK(out.clutch == 255u);

    in.throttle = nanf("");
    in.brake = nanf("");
    in.clutch = nanf("");
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.throttle == 0u && out.brake == 0u && out.clutch == 0u);

    /* Hat 0..7 preserved; 8..255 clamped to 8 (centered). */
    memset(&in, 0, sizeof(in));
    for (unsigned h = 0; h <= 7u; ++h) {
        in.hat = (uint8_t)h;
        gt6_generic_wheel_to_g27(&in, &out);
        CHECK(out.hat == (uint8_t)h);
    }
    static const uint8_t bad_hats[] = { 8u, 9u, 15u, 128u, 255u };
    for (size_t i = 0; i < sizeof(bad_hats) / sizeof(bad_hats[0]); ++i) {
        in.hat = bad_hats[i];
        gt6_generic_wheel_to_g27(&in, &out);
        CHECK(out.hat == 8u);
    }

    /* Gear 0..6 preserved; 7+ clamped to 0. */
    memset(&in, 0, sizeof(in));
    in.hat = 8u;
    for (unsigned g = 0; g <= 6u; ++g) {
        in.gear = (uint8_t)g;
        gt6_generic_wheel_to_g27(&in, &out);
        CHECK(out.gear == (uint8_t)g);
        CHECK(out.reverse == 0u);
    }
    static const uint8_t bad_gears[] = { 7u, 8u, 15u, 255u };
    for (size_t i = 0; i < sizeof(bad_gears) / sizeof(bad_gears[0]); ++i) {
        in.gear = bad_gears[i];
        gt6_generic_wheel_to_g27(&in, &out);
        CHECK(out.gear == 0u);
        CHECK(out.shifter_x == 128u && out.shifter_y == 128u);
    }

    /* Reverse 0/1 and button preservation without phantom H-shifter injection. */
    memset(&in, 0, sizeof(in));
    in.hat = 8u;
    in.gear = 0u;
    in.reverse = 0u;
    const uint32_t btn_set = GT6_G27_CROSS | GT6_G27_CIRCLE | GT6_G27_R1 |
                             GT6_G27_L1 | GT6_G27_START | GT6_G27_L4 |
                             GT6_G27_R5 | GT6_G27_STICK_DOWN;
    in.buttons = btn_set;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.buttons == btn_set);
    CHECK(out.gear == 0u && out.reverse == 0u);
    CHECK(out.shifter_x == 128u && out.shifter_y == 128u);

    /* Reverse=1 sets reverse and clears conflicting forward gear. */
    in.gear = 3u;
    in.reverse = 1u;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.reverse == 1u);
    CHECK(out.gear == 0u);
    CHECK(out.shifter_x == 0xaau && out.shifter_y == 0x32u);
    CHECK(out.buttons == btn_set);

    /* Reverse non-zero normalizes to 1; out-of-range button bits do not leak gear. */
    in.gear = 0u;
    in.reverse = 5u;
    in.buttons = 0xffffffffu;
    gt6_generic_wheel_to_g27(&in, &out);
    CHECK(out.reverse == 1u);
    CHECK(out.gear == 0u);
    CHECK((out.buttons & btn_set) == btn_set);
}

static void test_motion_update_norm(void)
{
    Gt6G29Motion m;
    gt6_g29_motion_init(&m);
    CHECK(m.seen == 0u && m.position == 0.0f && m.velocity == 0.0f);

    /* First sample establishes baseline with zero velocity. */
    gt6_g29_motion_update_norm(&m, 0.0f, 1000u);
    CHECK(m.seen == 1u);
    CHECK(m.position == 0.0f && m.velocity == 0.0f);

    /* Center -> +0.5 in 100 ms yields positive finite velocity. */
    gt6_g29_motion_update_norm(&m, 0.5f, 1100u);
    CHECK(isfinite(m.position) && fabsf(m.position - 0.5f) < 1e-6f);
    CHECK(isfinite(m.velocity) && m.velocity > 0.0f && m.velocity <= 1.0f);
    CHECK(fabsf(m.velocity - 0.08f) < 1e-5f);

    /* dt == 0 must not divide by zero or produce NaN/Inf. */
    gt6_g29_motion_update_norm(&m, 0.9f, 1100u);
    CHECK(isfinite(m.position) && isfinite(m.velocity));
    CHECK(m.velocity == 0.0f);

    /* Non-monotonic timestamp (now < last) must remain safe and finite. */
    gt6_g29_motion_update_norm(&m, -0.5f, 1050u);
    CHECK(isfinite(m.position) && isfinite(m.velocity));
    CHECK(m.velocity == 0.0f);

    /* Huge dt (> 250 ms) decays stale velocity to 0 without NaN/Inf. */
    gt6_g29_motion_update_norm(&m, 0.75f, 100000u);
    CHECK(isfinite(m.position) && isfinite(m.velocity));
    CHECK(m.velocity == 0.0f);

    /* Fast slew clamps velocity cleanly into [-1.0, +1.0]. */
    gt6_g29_motion_update_norm(&m, -1.0f, 100004u);
    CHECK(isfinite(m.velocity) && m.velocity == -1.0f);
    gt6_g29_motion_update_norm(&m, 1.0f, 100008u);
    CHECK(isfinite(m.velocity) && m.velocity == 1.0f);

    /* Out-of-range and NaN steer_norm clamp safely without NaN/Inf. */
    gt6_g29_motion_update_norm(&m, 5.0f, 100024u);
    CHECK(isfinite(m.position) && m.position == 1.0f);
    CHECK(isfinite(m.velocity));
    gt6_g29_motion_update_norm(&m, -3.0f, 100040u);
    CHECK(isfinite(m.position) && m.position == -1.0f);
    CHECK(isfinite(m.velocity) && m.velocity >= -1.0f && m.velocity <= 1.0f);
    gt6_g29_motion_update_norm(&m, nanf(""), 100056u);
    CHECK(isfinite(m.position) && m.position == 0.0f);
    CHECK(isfinite(m.velocity) && isfinite(m.vel_smooth));

    /* Verify vel_smooth EMA (tau = 20 ms, norm/sec, clamped [-10, +10])
     * updates via BOTH gt6_g29_motion_update_norm and gt6_g29_motion_update. */
    gt6_g29_motion_init(&m);
    gt6_g29_motion_update_norm(&m, 0.0f, 1000u);
    CHECK(m.vel_smooth == 0.0f);
    /* Move +0.02 in 20 ms -> raw 1.0 norm/s; alpha = 20/(20+20) = 0.5 -> vel_smooth = 0.5 */
    gt6_g29_motion_update_norm(&m, 0.02f, 1020u);
    CHECK(fabsf(m.vel_smooth - 0.5f) < 1e-4f);
    /* Continue at +1.0 norm/s for 20 ms -> 0.5 + 0.5*(1.0 - 0.5) = 0.75 */
    gt6_g29_motion_update_norm(&m, 0.04f, 1040u);
    CHECK(fabsf(m.vel_smooth - 0.75f) < 1e-4f);
    /* Stale gap (> 100 ms) resets vel_smooth cleanly to 0. */
    gt6_g29_motion_update_norm(&m, 0.50f, 1200u);
    CHECK(m.vel_smooth == 0.0f);
    /* Raw int16_t path gt6_g29_motion_update also updates vel_smooth. */
    gt6_g29_motion_init(&m);
    gt6_g29_motion_update(&m, 0, 2000u);
    gt6_g29_motion_update(&m, 3277, 2020u); /* ~+0.1 in 20 ms -> raw ~5.0 -> EMA ~2.5 */
    CHECK(m.vel_smooth > 2.4f && m.vel_smooth < 2.6f);
    /* Clamping into [-10.0, +10.0]. */
    gt6_g29_motion_update(&m, 32767, 2021u);
    CHECK(m.vel_smooth <= 10.0f && m.vel_smooth > 9.9f);
    gt6_g29_motion_update(&m, -32768, 2022u);
    CHECK(m.vel_smooth >= -10.0f && m.vel_smooth < -9.9f);

    /* DirectInput polarity resolution: default -1 and NO double-negation. */
    CHECK(gt6_ffb_resolve_di_polarity(NULL, 0) == -1);
    CHECK(gt6_ffb_resolve_di_polarity(NULL, 1) == 1);
    CHECK(gt6_ffb_resolve_di_polarity("1", 0) == 1);
    CHECK(gt6_ffb_resolve_di_polarity("1", 1) == 1);
    CHECK(gt6_ffb_resolve_di_polarity("0", 1) == -1);
    CHECK(gt6_ffb_resolve_di_polarity("0", 0) == -1);
}

static void test_end_to_end_hid_in_report(void)
{
    Gt6VirtualG27 dev;
    Gt6GenericWheelInput generic;
    Gt6G27Input g27;
    uint8_t report[16];
    size_t got = 0;

    gt6_vusb_g27_init(&dev);

    /* 1. Neutral generic input: verify byte 10 has bit 1 (0x02 pedals connected). */
    memset(&generic, 0, sizeof(generic));
    generic.hat = 8u;
    gt6_generic_wheel_to_g27(&generic, &g27);
    gt6_vusb_g27_set_input(&dev, &g27);
    memset(report, 0, sizeof(report));
    CHECK(gt6_vusb_g27_interrupt_in(&dev, GT6_G27_EP_IN, report, sizeof(report), &got) == GT6_USB_OK);
    CHECK(got == GT6_G27_INPUT_LEN);
    CHECK((report[0] & 0x0fu) == 8u);
    CHECK(((report[3] | ((unsigned)report[4] << 8)) >> 2) == 8192u);
    CHECK(report[5] == 255u && report[6] == 255u && report[7] == 255u);
    CHECK((report[10] & 0x02u) == 0x02u); /* pedals connected bit */
    CHECK((report[10] & 0x41u) == 0x00u); /* neither stick-down nor reverse */

    /* 2. GT6_G27_STICK_DOWN must set bit 6 (0x40) and NOT bit 0 (0x01 Reverse). */
    memset(&generic, 0, sizeof(generic));
    generic.hat = 8u;
    generic.buttons = GT6_G27_STICK_DOWN;
    generic.reverse = 0u;
    gt6_generic_wheel_to_g27(&generic, &g27);
    gt6_vusb_g27_set_input(&dev, &g27);
    memset(report, 0, sizeof(report));
    CHECK(gt6_vusb_g27_interrupt_in(&dev, GT6_G27_EP_IN, report, sizeof(report), &got) == GT6_USB_OK);
    CHECK(got == GT6_G27_INPUT_LEN);
    CHECK((report[10] & 0x02u) == 0x02u);
    CHECK((report[10] & 0x40u) == 0x40u);
    CHECK((report[10] & 0x01u) == 0x00u);

    /* 3. reverse=1 must set 0x41 (both bit 6 and bit 0) plus bit 1 (0x02). */
    memset(&generic, 0, sizeof(generic));
    generic.hat = 8u;
    generic.reverse = 1u;
    gt6_generic_wheel_to_g27(&generic, &g27);
    gt6_vusb_g27_set_input(&dev, &g27);
    memset(report, 0, sizeof(report));
    CHECK(gt6_vusb_g27_interrupt_in(&dev, GT6_G27_EP_IN, report, sizeof(report), &got) == GT6_USB_OK);
    CHECK(got == GT6_G27_INPUT_LEN);
    CHECK((report[10] & 0x02u) == 0x02u);
    CHECK((report[10] & 0x41u) == 0x41u);

    /* 4. Combined driving state: full right, pedals, hat, gear 3, face/paddle/L4/R5 buttons. */
    memset(&generic, 0, sizeof(generic));
    generic.steer = 1.0f;
    generic.throttle = 1.0f;
    generic.brake = 0.5f;
    generic.clutch = 0.0f;
    generic.hat = 2u; /* East */
    generic.gear = 3u;
    generic.reverse = 0u;
    generic.buttons = GT6_G27_CROSS | GT6_G27_R1 | GT6_G27_L4 | GT6_G27_R5 | GT6_G27_STICK_DOWN;
    gt6_generic_wheel_to_g27(&generic, &g27);
    gt6_vusb_g27_set_input(&dev, &g27);
    memset(report, 0, sizeof(report));
    CHECK(gt6_vusb_g27_interrupt_in(&dev, GT6_G27_EP_IN, report, sizeof(report), &got) == GT6_USB_OK);
    CHECK(got == GT6_G27_INPUT_LEN);
    CHECK(report[0] == (2u | 0x10u));
    CHECK(report[1] == 0x01u);
    CHECK(report[2] == ((1u << 2) | 0x80u));
    CHECK((report[3] & 0x03u) == 0x01u);
    CHECK(((report[3] | ((unsigned)report[4] << 8)) >> 2) == 16383u);
    CHECK(report[5] == 0u);
    CHECK(report[6] == (uint8_t)(255u - 128u));
    CHECK(report[7] == 255u);
    CHECK((report[10] & 0x02u) == 0x02u);
    CHECK((report[10] & 0x41u) == 0x40u);
}

int main(void)
{
    test_logitech_supported_allowlist();
    test_legacy_raw_wheel_predicate();
    test_universal_wheels_and_excluded_gamepads();
    test_generic_wheel_to_g27();
    test_motion_update_norm();
    test_end_to_end_hid_in_report();

    if (g_failed != 0) {
        fprintf(stderr, "FAIL: test_universal_wheel (%d passed, %d failed)\n",
                g_passed, g_failed);
        return 1;
    }
    printf("PASS: test_universal_wheel (%d/%d assertions passed)\n",
           g_passed, g_passed);
    return 0;
}
