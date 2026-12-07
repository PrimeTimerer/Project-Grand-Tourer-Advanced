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
    assert(!gt6_g29_is_supported_wheel(GT6_LOGITECH_VID, 0xc260u));
    assert(!gt6_g29_is_supported_wheel(0x054cu, GT6_G29_PID));
    puts("G29/G923 -> virtual G27 input: all tests passed");
    return 0;
}
