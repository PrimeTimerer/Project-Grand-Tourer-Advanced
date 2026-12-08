/* End-to-end offline guest USB OUT -> Logitech report -> pump -> mock motor.
 * This does NOT claim actual GT6 code generated the report. */
#include "../lv2_usb_bridge.h"
#include "../ffb_pump.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct { int sends, stops; int16_t last; uint32_t expected_duration, last_duration; } Motor;
static int send(void *p, int16_t level, uint32_t duration)
{
    Motor *m = p;
    assert(duration == (m->expected_duration ? m->expected_duration : GT6_PUMP_HOLD_MS));
    assert(level >= -16384 && level <= 16384);
    ++m->sends;
    m->last = level;
    m->last_duration=duration;
    return 0;
}
static void stop(void *p)
{
    Motor *m = p;
    ++m->stops;
    m->last = 0;
}

int main(void)
{
    uint8_t vm[512] = {0};
    Gt6Lv2Usb usb;
    Motor motor = {0};
    Gt6FfbPump pump;
    gt6_lv2_usb_init(&usb, vm, sizeof vm);
    gt6_ffb_pump_init(&pump, &motor, send, stop);
    assert(gt6_lv2_usb_initialize(&usb,16)==GT6_LV2_OK);
    gt6_lv2_usb_set_connected(&usb,1);
    memcpy(vm+32,"lgFF_c283_c29b",14);
    assert(gt6_lv2_usb_register_extra_ldd(&usb,GT6_LV2_USB_HANDLE,
          32,14,0x046d,0xc283,0xc29b)==GT6_LV2_OK);
    const int32_t out=gt6_lv2_usb_open_pipe(&usb,GT6_LV2_USB_HANDLE,
                       GT6_WHEEL_BUS_DEVICE_ID,GT6_G27_EP_OUT);
    assert(out>0);
    const uint8_t force_right[7]={0x11,0,0,0,0,0,0};
    memcpy(vm+64,force_right,sizeof force_right);
    /* No motor output occurs merely by receiving guest USB reports. */
    assert(gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,
                                     (uint32_t)out,64,7,0,100)>0);
    assert(!motor.sends && !usb.bus.wheel.ffb.enabled);
    assert(gt6_ffb_pump_enable(&pump,&usb.bus.wheel.ffb,1)==GT6_PUMP_IDLE);
    assert(gt6_ffb_pump_tick(&pump,&usb.bus.wheel.ffb,0,0,101)==GT6_PUMP_IDLE);
    /* Only a FRESH report after explicit arm may produce force. */
    assert(gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,
                                     (uint32_t)out,64,7,0,110)>0);
    assert(gt6_ffb_pump_tick(&pump,&usb.bus.wheel.ffb,0,0,110)==GT6_PUMP_SENT);
    assert(motor.sends==1 && motor.last>0);
    assert(gt6_ffb_pump_tick(&pump,&usb.bus.wheel.ffb,0,0,700)==GT6_PUMP_IDLE);
    assert(motor.last==0 && motor.stops==1);
    assert(gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,
                                     (uint32_t)out,64,7,0,710)>0);
    assert(gt6_ffb_pump_tick(&pump,&usb.bus.wheel.ffb,0,0,710)==GT6_PUMP_SENT);
    /* The actual native v0.3 profile: 16-byte USB OUT packet, GT6 variable
     * force command 0x08, continuous 50%-gain SDL2 effects up to 250ms. */
    gt6_ffb_pump_emergency_stop(&pump,&usb.bus.wheel.ffb);
    motor.expected_duration=250;
    assert(gt6_ffb_pump_configure(&pump,.50f,250,.08f)==0);
    gt6_ffb_set_gain(&usb.bus.wheel.ffb,.50f);
    assert(gt6_ffb_pump_enable(&pump,&usb.bus.wheel.ffb,1)==GT6_PUMP_IDLE);
    const uint8_t gt6_variable[16]={0x11,0x08,0,0x80,0,0,0};
    memcpy(vm+64,gt6_variable,sizeof gt6_variable);
    assert(gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,
                                     (uint32_t)out,64,16,0,720)>0);
    assert(usb.bus.wheel.ffb.slots[0].playing);
    for (uint64_t t=720;t<=848;t+=16) {
        int status=gt6_ffb_pump_tick(&pump,&usb.bus.wheel.ffb,0,0,t);
        assert(status==GT6_PUMP_SENT || status==GT6_PUMP_IDLE);
    }
    assert(motor.last>=16000 && motor.last_duration==250);
    /* Verify 21 0B menu spring (turned right, pos > 0) and 11 08 constant force
     * L0 = 0xFF (push left) emit the exact same sign through the USB pipeline. */
    const uint8_t stop_slot0[16]={0x13,0,0,0,0,0,0};
    memcpy(vm+64,stop_slot0,sizeof stop_slot0);
    assert(gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,(uint32_t)out,64,16,0,850)>0);
    const uint8_t menu_spring[16]={0x21,0x0B,127,128,0xFF,0x0E,255};
    memcpy(vm+64,menu_spring,sizeof menu_spring);
    assert(gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,(uint32_t)out,64,16,0,852)>0);
    for (uint64_t t=852;t<=980;t+=16) {
        int status=gt6_ffb_pump_tick(&pump,&usb.bus.wheel.ffb,0.5f,0,t);
        assert(status==GT6_PUMP_SENT || status==GT6_PUMP_IDLE);
    }
    const int16_t spring_level=motor.last;
    assert(spring_level<0);
    const uint8_t stop_slot1[16]={0x23,0,0,0,0,0,0};
    memcpy(vm+64,stop_slot1,sizeof stop_slot1);
    assert(gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,(uint32_t)out,64,16,0,990)>0);
    const uint8_t race_left[16]={0x11,0x08,0xFF,0x80,0,0,0};
    memcpy(vm+64,race_left,sizeof race_left);
    assert(gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,(uint32_t)out,64,16,0,992)>0);
    for (uint64_t t=992;t<=1120;t+=16) {
        int status=gt6_ffb_pump_tick(&pump,&usb.bus.wheel.ffb,0,0,t);
        assert(status==GT6_PUMP_SENT || status==GT6_PUMP_IDLE);
    }
    assert(motor.last<0 && (motor.last<0)==(spring_level<0));
    const int stops_before_disconnect=motor.stops;
    gt6_lv2_usb_set_connected(&usb,0);
    assert(gt6_ffb_pump_tick(&pump,&usb.bus.wheel.ffb,0,0,1121)==GT6_PUMP_IDLE);
    assert(motor.last==0 && motor.stops==stops_before_disconnect+1);
    gt6_ffb_pump_emergency_stop(&pump,&usb.bus.wheel.ffb);
    assert(!pump.enabled && !usb.bus.wheel.ffb.enabled);
    puts("Guest USB to motor pump: all tests passed (mock motor)");
    return 0;
}
