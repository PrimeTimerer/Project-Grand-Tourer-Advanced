/* SPDX-License-Identifier: MIT */
/* Deterministic queue simulation using the production model, no sleep,
 * physical wheel or PPU execution. Counts are model outputs, not benchmarks. */
#include "../hle_usb_bridge.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t vm[0x14000];

static void simulate(unsigned step,unsigned depth,int moving)
{
    memset(vm,0,sizeof vm);
    Gt6Lv2Usb usb;
    Gt6HleUsb hle;
    gt6_lv2_usb_init(&usb,vm,sizeof vm);
    gt6_hle_usb_init(&hle,&usb);
    const uint64_t zero[8]={0};
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INIT,zero,100)==0);
    gt6_lv2_usb_set_connected(&usb,1);
    gt6_hle_usb_connection_changed(&hle,1);
    const uint8_t ep[]={7,5,GT6_G27_EP_IN,3,16,0,2};
    memcpy(vm+0x10100,ep,sizeof ep);
    const uint64_t open[8]={GT6_WHEEL_BUS_DEVICE_ID,0x10100};
    const int32_t pipe=gt6_hle_usb_call(&hle,GT6_HLE_USB_OPEN,open,100);
    assert(pipe>0);
    const uint64_t args[8]={(uint32_t)pipe,0x10200,11,0x10300,0x10310};
    for (unsigned i=0;i<depth;i++)
        assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INTERRUPT,args,100)==0);
    unsigned completions=0,burst=0;
    for (unsigned t=step;t<=1000;t+=step) {
        const uint64_t now=100u+t;
        if (moving) {
            Gt6G27Input sample=usb.bus.wheel.input;
            sample.steering=(uint16_t)(8192+16*(t/4));
            gt6_lv2_usb_set_input(&usb,&sample);
        }
        Gt6HleDone done;
        unsigned batch=0;
        while (gt6_hle_usb_take_done(&hle,&done,now)) {
            assert(done.result==0 && done.count==11 && done.pipe_id==(uint32_t)pipe);
            ++batch;
            assert(batch<=depth);
            /* Guest requeues its request immediately after each completion. */
            assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INTERRUPT,args,now)==0);
        }
        completions+=batch;
        if (batch>burst) burst=batch;
    }
    printf("step_ms=%u outstanding=%u moving=%d completions=%u max_same_tick=%u\n",
           step,depth,moving,completions,burst);
    assert(hle.done_count==depth);
#ifdef GT6_USB_COALESCE
    assert(burst<=1);
    if (step==1 && !moving) assert(completions==125);
    if (step==1 && moving) assert(completions>=249 && completions<=251);
#else
    if (step==1 && !moving) assert(completions==500);
    if (step==15 && depth==8) assert(burst>1);
#endif
}
int main(void)
{
#ifdef GT6_USB_COALESCE
    puts("Changed/unchanged completion policy (2/8 ms)");
#else
    puts("Original fixed 2-ms submission policy");
#endif
    simulate(1,1,0);
    simulate(1,8,0);
    simulate(1,1,1);
    simulate(1,8,1);
    simulate(15,1,0);
    simulate(15,8,0);
    return 0;
}
