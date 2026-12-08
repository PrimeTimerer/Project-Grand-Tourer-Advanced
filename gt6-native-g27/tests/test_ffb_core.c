/* SPDX-License-Identifier: MIT */
#include "../ffb_core.h"
#include <assert.h>
#include <stdio.h>

static void near(float actual, float expected, float tolerance)
{
    assert(actual >= expected - tolerance && actual <= expected + tolerance);
}

static void constants_and_control(void)
{
    Gt6Ffb f;
    gt6_ffb_init(&f);
    const uint8_t right[7] = { 0x10, 0, 0, 0, 0, 0, 0 };
    const uint8_t play[7] = { 0x12, 0, 0, 0, 0, 0, 0 };
    const uint8_t stop[7] = { 0x13, 0, 0, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, right, sizeof right, 100) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 101), 0, 0.00001f); /* disabled by default */
    gt6_ffb_enable(&f, 1);
    near(gt6_ffb_force(&f, 0, 0, 101), 0, 0.00001f); /* downloaded but not playing */
    assert(gt6_ffb_report(&f, play, sizeof play, 110) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 110), 0.2f, .00001f);
    near(gt6_ffb_force(&f, 0, 0, 610), 0.2f, .00001f); /* watchdog boundary */
    near(gt6_ffb_force(&f, 0, 0, 611), 0.f, .00001f);    /* watchdog expiration */
    assert(gt6_ffb_report(&f, stop, sizeof stop, 615) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 616), 0.f, .00001f);

    const uint8_t left[7] = { 0x11, 0, 255, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, left, sizeof left, 620) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 620), -.2f, .00001f);
    const uint8_t neutral1[7] = { 0x11, 0, 127, 0, 0, 0, 0 };
    const uint8_t neutral2[7] = { 0x11, 0, 128, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, neutral1, 7, 625) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 625), 0.f, .00001f);
    assert(gt6_ffb_report(&f, neutral2, 7, 626) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 626), 0.f, .00001f);

    assert(gt6_ffb_report(&f,right,7,627)==GT6_FFB_ACCEPTED);
    assert(gt6_ffb_report(&f,play,7,628)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,628),.2f,.00001f);
    gt6_ffb_enable(&f,0);
    gt6_ffb_enable(&f,1);
    near(gt6_ffb_force(&f,0,0,629),0.f,.00001f);
    const uint8_t unrelated[7]={0x05,0,0,0,0,0,0};
    assert(gt6_ffb_report(&f,unrelated,7,630)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,630),0.f,.00001f); /* no stale slot restart */
    assert(gt6_ffb_report(&f,play,7,631)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,631),.2f,.00001f); /* explicit PLAY is legitimate */
}

static void multiple_slots_and_safety(void)
{
    Gt6Ffb f;
    gt6_ffb_init(&f);
    gt6_ffb_enable(&f, 1);
    const uint8_t right_01[7] = { 0x31, 0, 0, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, right_01, 7, 100) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 100), .2f, .00001f); /* saturation after summing */

    const uint8_t stop_slot0[7] = { 0x13, 0, 0, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, stop_slot0, 7, 120) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 120), .2f, .00001f); /* slot1 remains active */

    const uint8_t unsupported[7] = { 0x21, 0x7f, 0, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, unsupported, 7, 125) == GT6_FFB_UNSUPPORTED);
    near(gt6_ffb_force(&f, 0, 0, 126), 0.f, .00001f); /* unsupported slot is muted */

    assert(gt6_ffb_report(&f, right_01, 6, 200) == GT6_FFB_INVALID);
    assert(gt6_ffb_report(&f, NULL, 7, 200) == GT6_FFB_INVALID);
    assert(gt6_ffb_report(&f, right_01, 7, 200) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 199), 0.f, .00001f); /* backwards clock */

    gt6_ffb_set_gain(&f, 10.f);
    near(gt6_ffb_force(&f, 0, 0, 201), 1.f, .00001f);
    gt6_ffb_set_gain(&f, -1.f);
    near(gt6_ffb_force(&f, 0, 0, 201), 0.f, .00001f);
    gt6_ffb_set_watchdog(&f, 100000);
    assert(f.watchdog_ms == 2000);
    gt6_ffb_set_watchdog(&f, 0);
    assert(f.watchdog_ms == 0); /* Native effects can last without reports. */
}

static void gt6_variable_force_and_refresh(void)
{
    Gt6Ffb f;
    gt6_ffb_init(&f);
    gt6_ffb_enable(&f, 1);
    /* GT6's variable-force 0x08 with T=S=0 behaves as constant, F0/F2.
     * Per Logitech Classic v1.6: 0xFF pushes LEFT (-), 0x00 pushes RIGHT (+). */
    const uint8_t f0[7] = {0x11,0x08,255,0,0,0,0};
    assert(gt6_ffb_report(&f,f0,7,100)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,100),-.20f,.00001f);
    assert(f.slots[0].playing && f.slots[0].loaded);
    /* GT6 refresh must replace the level without stopping/restarting F0. */
    const uint8_t refresh[7]={0x1c,0x08,0,0,0,0,0};
    assert(gt6_ffb_report(&f,refresh,7,105)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,105),.20f,.00001f);
    assert(f.slots[0].playing);

    const uint8_t f2[7]={0x41,0x08,128,255,0,0,0};
    assert(gt6_ffb_report(&f,f2,7,110)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,110),0.f,.00001f); /* -F2 and +F0 */
    assert(f.slots[2].playing);
    /* Odd lanes must ignore variable force while preserving unrelated
     * effects, as RPCS3 does. */
    const uint8_t slot1[7]={0x21,0,128,255,128,128,0};
    const uint8_t invalid_lane[7]={0x21,8,0,0,0,0,0};
    assert(gt6_ffb_report(&f,slot1,7,110)==GT6_FFB_ACCEPTED);
    assert(gt6_ffb_report(&f,invalid_lane,7,110)==GT6_FFB_UNSUPPORTED);
    assert(f.slots[1].playing && f.slots[1].report[1]==0);
    const uint8_t stop1[7]={0x23,0,0,0,0,0,0};
    assert(gt6_ffb_report(&f,stop1,7,110)==GT6_FFB_ACCEPTED);
    const uint8_t stop0[7]={0x13,0,0,0,0,0,0};
    assert(gt6_ffb_report(&f,stop0,7,111)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,111),-.2f,.00001f);

    /* With a nonzero step, level increases toward 255 -> negative force. */
    const uint8_t variable[7]={0x41,0x08,128,128,0,0x11,0};
    assert(gt6_ffb_report(&f,variable,7,150)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,150),0.f,.00001f);
    assert(gt6_ffb_force(&f,0,0,200)<0.f);
    assert(gt6_ffb_force(&f,0,0,2000)==0.f); /* watchdog still expires */

    gt6_ffb_set_gain(&f,.50f);
    assert(gt6_ffb_report(&f,f0,7,2001)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,2001),-.50f,.00001f);
}

static void timed_play_and_ramp(void)
{
    Gt6Ffb f;
    gt6_ffb_init(&f);
    gt6_ffb_enable(&f,1);
    gt6_ffb_set_watchdog(&f,0);
    const uint8_t download[7]={0x10,8,128,128,0x11,0,0};
    const uint8_t play[7]={0x12,0,0,0,0,0,0};
    assert(gt6_ffb_report(&f,download,7,100)==GT6_FFB_ACCEPTED);
    assert(gt6_ffb_report(&f,play,7,1000)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,1000),0,.00001f);
    near(gt6_ffb_force(&f,0,0,1020),-.2f*10.f/127.f,.00001f);
    const uint8_t ramp[7]={0x11,9,255,128,0,0x1f,0};
    assert(gt6_ffb_report(&f,ramp,7,1040)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,1040),0,.00001f);
    near(gt6_ffb_force(&f,0,0,1042),-.2f*15.f/127.f,.00001f);
    near(gt6_ffb_force(&f,0,0,1058),0,.00001f); /* ramp ended */
    assert(gt6_ffb_report(&f,play,7,1100)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,0,1102),-.2f*15.f/127.f,.00001f);
}

static void constant_uses_its_own_slot_byte(void)
{
    Gt6Ffb f;
    gt6_ffb_init(&f);
    gt6_ffb_enable(&f, 1);
    const uint8_t multi[7] = { 0x31, 0, 0, 255, 0, 0, 0 };
    assert(gt6_ffb_report(&f, multi, 7, 100) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 100), 0.f, .00001f);
    const uint8_t stop_second[7] = { 0x23, 0, 0, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, stop_second, 7, 101) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 101), .2f, .00001f);
}

static void springs_and_dampers(void)
{
    Gt6Ffb f;
    gt6_ffb_init(&f);
    gt6_ffb_enable(&f, 1);

    /* One low-precision spring, dead zone [120,135], equal slopes, clip 50. */
    const uint8_t spring[7] = { 0x11, 1, 120, 135, 0x33, 0, 50 };
    assert(gt6_ffb_report(&f, spring, 7, 100) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 100), 0.f, .00001f);
    assert(gt6_ffb_force(&f, -1.f, 0, 100) > 0.f);
    assert(gt6_ffb_force(&f, 1.f, 0, 100) < 0.f);
    near(gt6_ffb_force(&f, -1.f, 0, 100), .2f * 50.f / 255.f, .0001f);

    /* Opposes speed, even with the wheel centred. */
    const uint8_t damper[7] = { 0x11, 2, 7, 0, 7, 0, 0 };
    assert(gt6_ffb_report(&f, damper, 7, 110) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 0, 0, 110), 0.f, .00001f);
    assert(gt6_ffb_force(&f, 0, 1.f, 110) < 0.f);
    assert(gt6_ffb_force(&f, 0, -1.f, 110) > 0.f);

    /* Auto-centering high-res spring uses its own parameter layout. */
    const uint8_t hires[7] = { 0x11, 13, 15, 15, 50, 0, 0 };
    assert(gt6_ffb_report(&f, hires, 7, 120) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,1.f,0,120),-.2f*50.f/255.f,.00001f);
    /* 11-bit boundary at 1023/1024; low bits occupy byte 5 except the sign bits. */
    const uint8_t exact[7]={0x11,11,127,128,0xff,0x0e,255};
    assert(gt6_ffb_report(&f,exact,7,121)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,-.003f,0,121),.2f*(.003f-.5f/1023.5f),.00001f);
    const uint8_t zero_coeff[7]={0x11,11,127,128,0,0,255};
    assert(gt6_ffb_report(&f,zero_coeff,7,122)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,.8f,0,122),0.f,.00001f);
    const uint8_t damper_clip[7]={0x11,12,15,0,15,0,64};
    assert(gt6_ffb_report(&f,damper_clip,7,123)==GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f,0,1.f,123),-.2f*64.f/255.f,.00001f);
}

static void default_spring(void)
{
    Gt6Ffb f;
    gt6_ffb_init(&f);
    gt6_ffb_enable(&f, 1);
    /* These global commands have no effect-slot mask in a real G27 stream.
     * RPCS3 processes 0x04/0x05/0x0e regardless of the upper nibble. */
    const uint8_t config[7] = { 0x0e, 0, 7, 7, 50, 0, 0 };
    const uint8_t on[7] = { 0x04, 0, 0, 0, 0, 0, 0 };
    const uint8_t off[7] = { 0x05, 0, 0, 0, 0, 0, 0 };
    /* No configuration required: the G27's default menu spring exists. */
    assert(gt6_ffb_report(&f, on, 7, 49) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_force(&f, .5f, 0, 49) < 0.f);
    assert(gt6_ffb_report(&f, config, 7, 50) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_report(&f, on, 7, 51) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_force(&f, 1.f, 0, 51) < 0.f);
    assert(gt6_ffb_report(&f, off, 7, 52) == GT6_FFB_ACCEPTED);
    near(gt6_ffb_force(&f, 1.f, 0, 52), 0.f, .00001f);
}

static void bounded_under_arbitrary_reports(void)
{
    Gt6Ffb f;
    gt6_ffb_init(&f);
    gt6_ffb_enable(&f, 1);
    uint32_t seed = 0x7146ab59u;
    for (uint64_t i = 0; i < 50000; ++i) {
        uint8_t report[7];
        for (unsigned j = 0; j < 7; ++j) {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            report[j] = (uint8_t)seed;
        }
        gt6_ffb_report(&f, report, 7, i);
        const float pos = (float)((int)(seed % 2001u) - 1000) / 1000.f;
        const float speed = (float)((int)((seed >> 8) % 2001u) - 1000) / 1000.f;
        const float force = gt6_ffb_force(&f, pos, speed, i);
        assert(force >= -.30f && force <= .30f);
    }
}

static void unified_menu_spring_and_race_constant_polarity(void)
{
    Gt6Ffb f_spring, f_const, f_damp;
    gt6_ffb_init(&f_spring);
    gt6_ffb_init(&f_const);
    gt6_ffb_init(&f_damp);
    gt6_ffb_enable(&f_spring, 1);
    gt6_ffb_enable(&f_const, 1);
    gt6_ffb_enable(&f_damp, 1);

    /* 21 0B High-Res Menu Spring centered at 1023..1024, full slope, full clip. */
    const uint8_t menu_spring[7] = { 0x21, 0x0B, 127, 128, 0xFF, 0x0E, 255 };
    /* 11 08 Constant/Variable Force L0 = 0xFF (push LEFT) and L0 = 0x00 (push RIGHT). */
    const uint8_t const_left[7]  = { 0x11, 0x08, 0xFF, 0x80, 0, 0, 0 };
    const uint8_t const_right[7] = { 0x11, 0x08, 0x00, 0x80, 0, 0, 0 };
    /* 11 0C High-Res Damper. */
    const uint8_t hires_damp[7]  = { 0x11, 0x0C, 15, 0, 15, 0, 255 };

    assert(gt6_ffb_report(&f_spring, menu_spring, 7, 100) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_report(&f_const, const_left, 7, 100) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_report(&f_damp, hires_damp, 7, 100) == GT6_FFB_ACCEPTED);

    /* Turned RIGHT (pos > 0), moving RIGHT (vel > 0), and L0 = 0xFF must ALL
     * push LEFT (< 0.f) with the exact same sign! */
    const float s_right = gt6_ffb_force(&f_spring, 0.5f, 0.f, 100);
    const float c_left  = gt6_ffb_force(&f_const, 0.f, 0.f, 100);
    const float d_right = gt6_ffb_force(&f_damp, 0.f, 0.5f, 100);
    assert(s_right < 0.f && c_left < 0.f && d_right < 0.f);

    /* Turned LEFT (pos < 0), moving LEFT (vel < 0), and L0 = 0x00 must ALL
     * push RIGHT (> 0.f) with the exact same sign! */
    assert(gt6_ffb_report(&f_const, const_right, 7, 101) == GT6_FFB_ACCEPTED);
    const float s_left  = gt6_ffb_force(&f_spring, -0.5f, 0.f, 101);
    const float c_right = gt6_ffb_force(&f_const, 0.f, 0.f, 101);
    const float d_left  = gt6_ffb_force(&f_damp, 0.f, -0.5f, 101);
    assert(s_left > 0.f && c_right > 0.f && d_left > 0.f);
}

int main(void)
{
    constants_and_control();
    multiple_slots_and_safety();
    constant_uses_its_own_slot_byte();
    gt6_variable_force_and_refresh();
    timed_play_and_ramp();
    springs_and_dampers();
    default_spring();
    unified_menu_spring_and_race_constant_polarity();
    bounded_under_arbitrary_reports();
    puts("GT6 FFB core: all tests passed");
    return 0;
}
