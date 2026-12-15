/* SPDX-License-Identifier: MIT */
#include "../lv2_usb_abi.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define HANDLE GT6_LV2_USB_HANDLE
#define DEV GT6_WHEEL_BUS_DEVICE_ID

static Gt6Lv2Usb usb;
static uint8_t vm[1024];
static uint64_t regs[32];

static uint32_t u32be(uint32_t ea)
{
    return ((uint32_t)vm[ea] << 24) | ((uint32_t)vm[ea+1] << 16) |
           ((uint32_t)vm[ea+2] << 8) | vm[ea+3];
}

static uint64_t u64be(uint32_t ea)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; i++) value = (value << 8) | vm[ea+i];
    return value;
}

static Gt6UsbAbiResult call(uint32_t nr, uint64_t a, uint64_t b, uint64_t c,
                            uint64_t d, uint64_t e, uint64_t f)
{
    memset(regs, 0, sizeof regs);
    regs[3]=a; regs[4]=b; regs[5]=c; regs[6]=d; regs[7]=e; regs[8]=f;
    return gt6_usb_abi_call(&usb, nr, regs, 42);
}

static int32_t ok(Gt6UsbAbiResult r)
{
    assert(r.handled && !r.must_wait);
    return r.value;
}

static void expect_event(uint32_t event_type, uint32_t value)
{
    assert(ok(call(540,HANDLE,40,48,56,0,0))==0);
    assert(u64be(40)==event_type && u64be(48)==value);
    assert(u64be(56)==0);
}

static void setup(uint8_t req_type, uint8_t req, uint16_t value,
                  uint16_t index, uint16_t length)
{
    vm[200]=req_type; vm[201]=req;
    vm[202]=(uint8_t)(value>>8); vm[203]=(uint8_t)value;
    vm[204]=(uint8_t)(index>>8); vm[205]=(uint8_t)index;
    vm[206]=(uint8_t)(length>>8); vm[207]=(uint8_t)length;
}

int main(void)
{
    uint32_t guest_word=0xdeadbeef;
    assert(!gt6_usb_abi_guest_result((Gt6UsbAbiResult){ .value=0,
                                 .handled=0 }, &guest_word));
    assert(guest_word==0xdeadbeef);
    assert(!gt6_usb_abi_guest_result((Gt6UsbAbiResult){ .value=GT6_LV2_NO_EVENT,
                                 .handled=1, .must_wait=1 }, &guest_word));
    assert(guest_word==0xdeadbeef);
    assert(gt6_usb_abi_guest_result((Gt6UsbAbiResult){ .value=GT6_LV2_BAD_MEMORY,
                                 .handled=1 }, &guest_word));
    assert(guest_word==0x8001000du);
    assert(gt6_usb_abi_guest_result((Gt6UsbAbiResult){ .value=GT6_LV2_BUSY,
                                 .handled=1 }, &guest_word));
    assert(guest_word==0x8001000au);
    assert(gt6_usb_abi_guest_result((Gt6UsbAbiResult){ .value=GT6_LV2_INVALID,
                                 .handled=1 }, &guest_word));
    assert(guest_word==0x80010002u);
    assert(gt6_usb_abi_guest_result((Gt6UsbAbiResult){ .value=GT6_LV2_UNSUPPORTED,
                                 .handled=1 }, &guest_word));
    assert(guest_word==0x80010037u);
    assert(!gt6_usb_abi_guest_result((Gt6UsbAbiResult){ .value=-12345,
                                 .handled=1 }, &guest_word));
    assert(guest_word==0x80010037u);

    memset(vm,0,sizeof vm);
    gt6_lv2_usb_init(&usb,vm,sizeof vm);
    gt6_lv2_usb_set_connected(&usb,1);

    assert(!gt6_usb_abi_call(NULL, 530, regs, 0).handled);
    assert(!gt6_usb_abi_call(&usb, 530, NULL, 0).handled);
    assert(!call(542,0,0,0,0,0,0).handled);
    assert(!call(535,0,0,0,0,0,0).handled);
    assert(!call(536,0,0,0,0,0,0).handled);
    assert(!call(558,0,0,0,0,0,0).handled);
    assert(!call(541,0,0,0,0,0,0).handled);

    /* A PPU register argument can carry high bits; effective address is u32. */
    assert(ok(call(530,0x1111111100000014ULL,0,0,0,0,0))==0);
    assert(u32be(20)==HANDLE);
    assert(ok(call(530,20,0,0,0,0,0))==GT6_LV2_BUSY);

    memcpy(vm+80,"lgFF_c283_c29b",14);
    assert(ok(call(559,HANDLE,80,14,0x046d,0xc283,0xc29b))==0);
    expect_event(GT6_LV2_USB_ATTACH,DEV);

    assert(ok(call(532,HANDLE,100,1,0,0,0))==1);
    assert(vm[100]==0 && vm[101]==DEV && vm[102]==2 && vm[103]==0x40);
    assert(ok(call(533,HANDLE,DEV,0,0,0,0))==59);
    assert(ok(call(534,HANDLE,DEV,128,59,0,0))==0);
    assert(vm[128]==18 && vm[129]==1);

    const int32_t ctrl=ok(call(538,HANDLE,DEV,0,0,0,0));
    assert(ok(call(537,HANDLE,DEV,0x1234,0,0,0x181))==GT6_LV2_INVALID);
    const int32_t in=ok(call(537,HANDLE,DEV,0x1234,0,0,GT6_G27_EP_IN));
    const int32_t out=ok(call(537,HANDLE,DEV,0x1234,0,0,GT6_G27_EP_OUT));
    assert(ctrl>0 && in>0 && out>0 && ctrl!=in && in!=out);

    /* GT6 liblgff 145-byte shifter calibration GET_REPORT(FEATURE, id=0):
     * must succeed with full [0, 255] X/Y bounds so shifter_x/y are not clamped (#89). */
    setup(0xa1,0x01,0x0300,0,0x0091);
    const int32_t calib=ok(call(543,HANDLE,ctrl,300,145,200,0));
    assert(calib>0);
    expect_event(GT6_LV2_USB_TRANSFER_COMPLETE,(uint32_t)calib);
    assert(ok(call(545,HANDLE,calib,0xbad,400,404,0))==0);
    assert(u32be(400)==0 && u32be(404)==145);
    assert(vm[300+0x10]==0x00 && vm[300+0x1A]==0xFF &&
           vm[300+0x1B]==0x00 && vm[300+0x11]==0xFF);
    /* Unsupported feature GET_REPORT (report id=1) still STALLs cleanly without detaching. */
    setup(0xa1,0x01,0x0301,0,0x0091);
    const int32_t stall=ok(call(543,HANDLE,ctrl,300,145,200,0));
    assert(stall>0);
    expect_event(GT6_LV2_USB_TRANSFER_COMPLETE,(uint32_t)stall);
    /* r5 is a currently unknown ABI field; output pointers are r6 and r7. */
    assert(ok(call(545,HANDLE,stall,0xbad,400,404,0))==0);
    assert(u32be(400)==0x50 && u32be(404)==0);
    assert(usb.attached && ok(call(532,HANDLE,100,1,0,0,0))==1);

    setup(0x80,0x06,0x0100,0,18);
    const int32_t descriptor=ok(call(543,HANDLE,ctrl,300,18,200,0));
    expect_event(GT6_LV2_USB_TRANSFER_COMPLETE,(uint32_t)descriptor);
    assert(ok(call(545,HANDLE,descriptor,0,400,404,0))==0);
    assert(u32be(400)==0 && u32be(404)==18);
    assert(vm[300]==18 && vm[301]==1);

    Gt6G27Input input={0};
    input.hat=8; input.steering=0x2000;
    gt6_lv2_usb_set_input(&usb,&input);
    const int32_t read=ok(call(543,HANDLE,in,300,11,0,0));
    expect_event(GT6_LV2_USB_TRANSFER_COMPLETE,(uint32_t)read);
    assert(ok(call(545,HANDLE,read,0,400,404,0))==0);
    assert(u32be(404)==11);

    vm[300]=0x11; vm[301]=0; vm[302]=0x7f;
    memset(vm+303,0x7f,4);
    const int32_t write=ok(call(543,HANDLE,out,300,7,0,0));
    expect_event(GT6_LV2_USB_TRANSFER_COMPLETE,(uint32_t)write);
    assert(ok(call(545,HANDLE,write,0,400,404,0))==0);
    assert(u32be(400)==0 && u32be(404)==7);
    assert(usb.bus.wheel.ffb.enabled==0); /* never drive the motor */

    /* A native binding must wait at #540, not tell GT6 success/no event. */
    const Gt6UsbAbiResult empty=call(540,HANDLE,40,48,56,0,0);
    assert(empty.handled && empty.must_wait && empty.value==GT6_LV2_NO_EVENT);
    assert(!gt6_usb_abi_guest_result(empty,&guest_word));
    assert(ok(call(539,HANDLE,ctrl,0,0,0,0))==0);
    assert(ok(call(539,HANDLE,in,0,0,0,0))==0);
    assert(ok(call(539,HANDLE,out,0,0,0,0))==0);
    assert(ok(call(531,HANDLE,0,0,0,0,0))==0);
    puts("LV2 USB ABI dispatch: all tests passed (no native registration)");
    return 0;
}
