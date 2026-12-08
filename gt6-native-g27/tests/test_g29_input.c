#include "../g29_input.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    Gt6G27Input g;
    Gt6G29RawInput r = {0};
    gt6_g29_to_g27(NULL,&g);
    assert(g.steering==8192 && g.hat==8 && g.shifter_x==128);
    r.steer=-32768;
    r.throttle=r.brake=r.clutch=32767;
    r.throttle_rests_high=r.brake_rests_high=r.clutch_rests_high=1;
    r.clutch_present=1;
    gt6_g29_to_g27(&r,&g);
    assert(g.steering==0 && g.throttle==0 && g.brake==0 && g.clutch==0);
    r.steer=32767;
    r.throttle=r.brake=r.clutch=-32768;
    r.hat_bits=1|2;
    r.g27_buttons=GT6_G27_CROSS|GT6_G27_START;
    gt6_g29_to_g27(&r,&g);
    assert(g.steering==16383 && g.throttle==255 && g.brake==255 && g.clutch==255);
    assert(g.hat==1 && g.buttons==(GT6_G27_CROSS|GT6_G27_START));
    r.hat_bits=1|4;
    gt6_g29_to_g27(&r,&g);
    assert(g.hat==8); /* contradictory D-pad input -> released */
    r.steer=0;
    r.throttle=r.brake=r.clutch=0;
    r.clutch_present=0;
    r.throttle_rests_high=r.brake_rests_high=r.clutch_rests_high=0;
    gt6_g29_to_g27(&r,&g);
    assert(g.steering==8192 && g.throttle==128 && g.brake==128 && g.clutch==0);
    r.g27_buttons=0;
    gt6_g29_decode_buttons(&r,(1u<<4)|(1u<<19)|(1u<<15));
    gt6_g29_to_g27(&r,&g);
    assert(g.buttons==(GT6_G27_R1|GT6_G27_L4));
    assert(g.gear==4 && !g.reverse && g.shifter_x==128 && g.shifter_y==0x32);
    gt6_g29_decode_buttons(&r,1u<<18);
    gt6_g29_to_g27(&r,&g);
    assert(g.reverse && !g.gear && g.shifter_x==0xaa);
    Gt6G29Motion m;
    gt6_g29_motion_init(&m);
    gt6_g29_motion_update(&m,0,10);
    assert(m.position==0.f && m.velocity==0.f);
    gt6_g29_motion_update(&m,16384,26);
    assert(m.position>0.49f && m.position<0.51f);
    assert(m.velocity>0.49f && m.velocity<0.51f);
    gt6_g29_motion_update(&m,-32768,42);
    assert(m.velocity==-1.f);
    gt6_g29_motion_update(&m,32767,500);
    assert(m.velocity==0.f); /* no force spike after stale input */
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, GT6_G29_PID));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, GT6_G923_PS_PID));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, GT6_G923_XBOX_PID));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc267u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc26du));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc272u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc268u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc269u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc276u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc261u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc262u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc29bu));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc29au));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc299u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc298u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc294u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc295u));
    assert(gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xca03u));
    assert(!gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc260u));
    assert(!gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc21fu));
    assert(!gt6_g29_is_supported_wheel(0x054cu, GT6_G29_PID));

    assert(gt6_g29_is_legacy_raw_wheel(GT6_LOGITECH_VID, GT6_G29_PID));
    assert(gt6_g29_is_legacy_raw_wheel(GT6_LOGITECH_VID, GT6_G923_PS_PID));
    assert(gt6_g29_is_legacy_raw_wheel(GT6_LOGITECH_VID, GT6_G923_XBOX_PID));
    assert(!gt6_g29_is_legacy_raw_wheel(GT6_LOGITECH_VID, 0xc272u));
    assert(!gt6_g29_is_legacy_raw_wheel(GT6_LOGITECH_VID, 0xc268u));
    assert(!gt6_g29_is_legacy_raw_wheel(GT6_LOGITECH_VID, 0xc29bu));
    assert(!gt6_g29_is_legacy_raw_wheel(GT6_LOGITECH_VID, 0xc260u));
    assert(!gt6_g29_is_legacy_raw_wheel(0x054cu, GT6_G29_PID));

    assert(gt6_is_excluded_gamepad(GT6_LOGITECH_VID, 0xc260u));
    assert(gt6_is_excluded_gamepad(GT6_LOGITECH_VID, 0xc216u));
    assert(gt6_is_excluded_gamepad(GT6_LOGITECH_VID, 0xc218u));
    assert(gt6_is_excluded_gamepad(GT6_LOGITECH_VID, 0xc219u));
    assert(gt6_is_excluded_gamepad(GT6_LOGITECH_VID, 0xc21du));
    assert(gt6_is_excluded_gamepad(GT6_LOGITECH_VID, 0xc21eu));
    assert(gt6_is_excluded_gamepad(GT6_LOGITECH_VID, 0xc21fu));
    assert(gt6_is_excluded_gamepad(0x054cu, 0x0ce6u));
    assert(gt6_is_excluded_gamepad(0x045eu, 0x0b12u));
    assert(gt6_is_excluded_gamepad(0x057eu, 0x2009u));
    assert(gt6_is_excluded_gamepad(0x28deu, 0x1142u));
    assert(gt6_is_excluded_gamepad(0x2dc8u, 0x3106u));
    assert(!gt6_is_excluded_gamepad(GT6_LOGITECH_VID, GT6_G29_PID));
    assert(!gt6_is_excluded_gamepad(GT6_LOGITECH_VID, 0xc272u));
    assert(!gt6_is_excluded_gamepad(0x044fu, 0xb66eu));
    assert(!gt6_is_excluded_gamepad(0x11ffu, 0x3331u));

    assert(gt6_is_known_universal_wheel(0x044fu, 0xb653u));
    assert(gt6_is_known_universal_wheel(0x044fu, 0xb66eu));
    assert(gt6_is_known_universal_wheel(0x044fu, 0xb69bu));
    assert(!gt6_is_known_universal_wheel(0x044fu, 0xb10au)); /* non-wheel TM */
    assert(gt6_is_known_universal_wheel(0x0eb7u, 0x0001u));
    assert(gt6_is_known_universal_wheel(0x0eb7u, 0x0024u));
    assert(gt6_is_known_universal_wheel(0x0eb7u, 0x0197u));
    assert(gt6_is_known_universal_wheel(0x0eb7u, 0x01e9u));
    assert(gt6_is_known_universal_wheel(0x0eb7u, 0x038eu));
    assert(gt6_is_known_universal_wheel(0x0eb7u, 0x0e03u));
    /* Standalone Fanatec pedals are aux devices, NOT primary wheels! */
    assert(!gt6_is_known_universal_wheel(0x0eb7u, 0x1839u));
    assert(!gt6_is_known_universal_wheel(0x0eb7u, 0x183bu));
    assert(!gt6_is_known_universal_wheel(0x0eb7u, 0x6204u));
    assert(!gt6_is_known_universal_wheel(0x0eb7u, 0x6205u));
    assert(!gt6_is_known_universal_wheel(0x0eb7u, 0x6206u));
    assert(gt6_is_known_aux_device(0x0eb7u, 0x1839u));
    assert(gt6_is_known_aux_device(0x0eb7u, 0x183bu));
    assert(gt6_is_known_aux_device(0x0eb7u, 0x6204u));
    assert(gt6_is_known_aux_device(0x0eb7u, 0x6205u));
    assert(gt6_is_known_aux_device(0x0eb7u, 0x6206u));
    assert(!gt6_is_known_aux_device(0x0eb7u, 0x0020u));
    assert(!gt6_is_known_universal_wheel(0x0eb7u, 0x0000u));
    assert(!gt6_is_known_universal_wheel(0x0eb7u, 0x0025u));
    assert(gt6_is_known_universal_wheel(0x36e6u, 0x400du));
    assert(!gt6_is_known_universal_wheel(0x36e6u, 0x0000u));
    assert(gt6_is_known_aux_device(0x4785u, 0x7353u));
    assert(!gt6_is_known_universal_wheel(0x4785u, 0x7353u));
    assert(gt6_is_known_aux_device(0x1a86u, 0xb2e5u));
    assert(!gt6_is_known_aux_device(0x1a86u, 0x0000u));
    assert(!gt6_is_known_universal_wheel(0x1a86u, 0xb2e5u));
    assert(!gt6_g29_is_supported_wheel(0x1a86u, 0xb2e5u));
    assert(!gt6_is_excluded_gamepad(0x1a86u, 0xb2e5u));
    assert(gt6_is_known_universal_wheel(0x346eu, 0x0000u));
    assert(gt6_is_known_universal_wheel(0x346eu, 0x0004u));
    assert(gt6_is_known_universal_wheel(0x346eu, 0x0016u));
    assert(!gt6_is_known_universal_wheel(0x346eu, 0x0003u));
    assert(gt6_is_known_universal_wheel(0x0483u, 0x0522u));
    assert(gt6_is_known_universal_wheel(0x0483u, 0xa355u));
    assert(!gt6_is_known_universal_wheel(0x0483u, 0x5740u)); /* non-wheel ST */
    assert(gt6_is_known_universal_wheel(0x3670u, 0x0500u));
    assert(gt6_is_known_universal_wheel(0x3670u, 0x0502u));
    assert(gt6_is_known_universal_wheel(0x11ffu, 0x0511u));
    assert(gt6_is_known_universal_wheel(0x11ffu, 0x3331u));
    assert(gt6_is_known_universal_wheel(0x11ffu, 0x3336u));
    assert(gt6_is_known_universal_wheel(0x3416u, 0x0301u));
    assert(gt6_is_known_universal_wheel(0x3416u, 0x1018u));
    assert(gt6_is_known_universal_wheel(0x16d0u, 0x0d5au));
    assert(gt6_is_known_universal_wheel(0x16d0u, 0x0ffbu));
    assert(gt6_is_known_universal_wheel(0x2433u, 0xf300u));
    assert(gt6_is_known_universal_wheel(0x2433u, 0xf306u));
    assert(!gt6_is_known_universal_wheel(GT6_LOGITECH_VID, GT6_G29_PID));
    assert(!gt6_is_known_universal_wheel(0x054cu, 0x0ce6u));

    /* Normalized universal wheel conversion and motion tracking. */
    gt6_generic_wheel_to_g27(NULL, &g);
    assert(g.steering == 8192 && g.hat == 8 && g.shifter_x == 128 && g.shifter_y == 128);

    Gt6GenericWheelInput gw = {0};
    gw.steer = 0.0f;
    gw.hat = 8;
    gt6_generic_wheel_to_g27(&gw, &g);
    assert(g.steering == 8192 && g.throttle == 0 && g.brake == 0 && g.clutch == 0 && g.hat == 8);

    gw.steer = -1.0f;
    gw.throttle = 1.0f;
    gw.brake = 0.5f;
    gw.clutch = 0.25f;
    gw.buttons = 0xffffffffu;
    gw.hat = 3;
    gw.gear = 5;
    gw.reverse = 0;
    gt6_generic_wheel_to_g27(&gw, &g);
    assert(g.steering == 0 && g.throttle == 255 && g.brake == 128 && g.clutch == 64);
    assert(g.buttons == 0x1ffffu && g.hat == 3 && g.gear == 5 && !g.reverse);
    assert(g.shifter_x == 0xb3 && g.shifter_y == 0xb7);

    gw.steer = 1.0f;
    gw.hat = 99;
    gw.gear = 9;
    gt6_generic_wheel_to_g27(&gw, &g);
    assert(g.steering == 16383 && g.hat == 8 && g.gear == 0);

    gw.steer = 2.5f;
    gw.throttle = 3.0f;
    gw.brake = -1.0f;
    gw.clutch = -0.25f;
    gw.gear = 2;
    gw.reverse = 1;
    gt6_generic_wheel_to_g27(&gw, &g);
    assert(g.steering == 16383 && g.throttle == 255 && g.brake == 0 && g.clutch == 0);
    assert(g.reverse == 1 && g.gear == 0 && g.shifter_x == 0xaa && g.shifter_y == 0x32);

    const volatile float zero_f = 0.0f;
    const float nan_f = zero_f / zero_f;
    gw.steer = nan_f;
    gw.throttle = nan_f;
    gw.brake = nan_f;
    gw.clutch = nan_f;
    gw.reverse = 0;
    gw.gear = 0;
    gt6_generic_wheel_to_g27(&gw, &g);
    assert(g.steering == 8192 && g.throttle == 0 && g.brake == 0 && g.clutch == 0);

    gt6_g29_motion_init(&m);
    gt6_g29_motion_update_norm(&m, 0.0f, 10);
    assert(m.position == 0.0f && m.velocity == 0.0f && m.vel_smooth == 0.0f);
    gt6_g29_motion_update_norm(&m, 0.5f, 26);
    assert(m.position == 0.5f && m.velocity > 0.49f && m.velocity < 0.51f);
    assert(m.vel_smooth > 9.9f && m.vel_smooth <= 10.0f); /* raw 31.25 norm/s, EMA 13.89 -> clamped 10.0 */
    gt6_g29_motion_update_norm(&m, -2.0f, 42);
    assert(m.position == -1.0f && m.velocity == -1.0f);
    assert(m.vel_smooth >= -10.0f && m.vel_smooth <= 10.0f);
    gt6_g29_motion_update_norm(&m, nan_f, 58);
    assert(m.position == 0.0f);
    gt6_g29_motion_update_norm(&m, 1.0f, 500);
    assert(m.position == 1.0f && m.velocity == 0.0f && m.vel_smooth == 0.0f);

    puts("G29/G923/Universal -> virtual G27 input: all tests passed");
    return 0;
}
