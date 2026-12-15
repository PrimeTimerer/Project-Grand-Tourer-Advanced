/* SPDX-License-Identifier: MIT
 * Realistic HLE cellUsbd call-shape tests with big-endian guest pointers.
 * No SDL device and no physical motor are used.
 */
#define _POSIX_C_SOURCE 200809L
#include "../lv2_usb_sync.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

enum { VM_SIZE = 0x14000, BE_BASE = 0x10000 };
static uint8_t vm[VM_SIZE];

static uint32_t get32(uint32_t ea)
{
    return ((uint32_t)vm[ea] << 24) | ((uint32_t)vm[ea+1] << 16) |
           ((uint32_t)vm[ea+2] << 8) | vm[ea+3];
}

static void put32(uint32_t ea, uint32_t value)
{
    vm[ea] = (uint8_t)(value >> 24);
    vm[ea+1] = (uint8_t)(value >> 16);
    vm[ea+2] = (uint8_t)(value >> 8);
    vm[ea+3] = (uint8_t)value;
}

static int32_t call(Gt6UsbSync *usb, Gt6HleUsbOp op, uint64_t a0,
                    uint64_t a1, uint64_t a2, uint64_t a3,
                    uint64_t a4, uint64_t a5, uint64_t a6, uint64_t a7,
                    uint64_t now_ms)
{
    const uint64_t args[8] = {a0,a1,a2,a3,a4,a5,a6,a7};
    return gt6_usb_sync_hle_call(usb, op, args, now_ms);
}

#define HLE(usb,op,a0,a1,a2,a3,a4,a5,a6,a7) \
    call((usb),(op),(a0),(a1),(a2),(a3),(a4),(a5),(a6),(a7),100)

typedef struct {
    Gt6UsbSync *usb;
    unsigned calls;
    uint32_t visited[8];
    int unplug_on_probe;
    int fail_on_probe;
} MockPpu;

typedef struct {
    Gt6UsbSync *usb;
    unsigned calls;
    uint32_t last_opd;
    uint32_t last_arg;
    int32_t last_result;
    int32_t last_count;
    int reject;
} MockDone;

static int mock_ppu_done(void *opaque, uint32_t opd, int32_t result,
                         int32_t count, uint32_t arg)
{
    MockDone *mock=(MockDone *)opaque;
    ++mock->calls;
    mock->last_opd=opd;
    mock->last_result=result;
    mock->last_count=count;
    mock->last_arg=arg;
    /* The completion callback re-enters USB while its mutex is unlocked. */
    assert(HLE(mock->usb,GT6_HLE_USB_LIST,BE_BASE,0,BE_BASE+40,
               0,0,0,0,0)==0);
    return !mock->reject;
}

static int mock_ppu_invoke(void *opaque, uint32_t opd_ea,
                           uint32_t device_id, int32_t *guest_result)
{
    MockPpu *mock=(MockPpu *)opaque;
    assert(device_id==GT6_WHEEL_BUS_DEVICE_ID);
    assert(mock->calls < sizeof mock->visited/sizeof mock->visited[0]);
    mock->visited[mock->calls++]=opd_ea;
    /* Simulate PPU guest code calling back into the USB API. If the mutex
     * were still held here, this would deadlock instead of passing. */
    assert(HLE(mock->usb,GT6_HLE_USB_LIST,BE_BASE,0,BE_BASE+40,
               0,0,0,0,0)==0);
    if (opd_ea==BE_BASE+600 && mock->unplug_on_probe)
        gt6_usb_sync_set_connected(mock->usb,0);
    if (opd_ea==BE_BASE+600 && mock->fail_on_probe)
        return 0;
    *guest_result=0;
    return 1;
}

static void test_native_hle(void)
{
    memset(vm, 0xCE, sizeof vm);
    Gt6UsbSync *usb = gt6_usb_sync_create(vm, sizeof vm);
    assert(usb);
    uint32_t base = BE_BASE;
    assert(HLE(usb,GT6_HLE_USB_OPEN,0x27,0,0,0,0,0,0,0) != 0);
    assert(HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,0x27,0,1,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_GET_PRIVATE_DATA,0x27,0,0,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_SET_THREAD_PRIORITY2,1000,1001,1002,0,0,0,0,0)==(int32_t)0x80110001u);
    assert(HLE(usb,GT6_HLE_USB_INIT,0,0,0,0,0,0,0,0) == 0);
    assert(HLE(usb,GT6_HLE_USB_SET_THREAD_PRIORITY2,1000,1001,1002,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_INIT,0,0,0,0,0,0,0,0) == (int32_t)0x80110002u);
    put32(base+200,base+500); /* guest CellUsbdLddOps, big-endian EA */
    put32(base+204,base+600); /* probe */
    put32(base+208,base+604); /* attach */
    put32(base+212,base+608); /* detach */
    Gt6HleLdd found={0};
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD,base+200,0x046d,0xc29b,0,0,0,0,0)==0);
    assert(gt6_usb_sync_hle_find_ldd(usb,0x046d,0xc29b,&found));
    assert(found.ops_ea==base+200 && found.probe_ea==base+600 &&
           found.attach_ea==base+604 && found.detach_ea==base+608);
    assert(!gt6_usb_sync_hle_find_ldd(usb,0x046d,0xc24f,&found));
    assert(!gt6_usb_sync_hle_find_ldd(usb,0x054c,0xc29b,&found));
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD,base+200,0x046d,0xc29b,0,0,0,0,0)==(int32_t)0x80110006u);
    assert(HLE(usb,GT6_HLE_USB_LDD_REMOVE,base+200,0,0,0,0,0,0,0)==0);
    assert(!gt6_usb_sync_hle_find_ldd(usb,0x046d,0xc29b,&found));
    assert(HLE(usb,GT6_HLE_USB_LDD_REMOVE,base+200,0,0,0,0,0,0,0)==(int32_t)0x80110009u);
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD2,base+200,0x046d,0xc290,0xc2a0,0,0,0,0)==0);
    assert(gt6_usb_sync_hle_find_ldd(usb,0x046d,0xc29b,&found));
    assert(found.product_min==0xc290 && found.product_max==0xc2a0);
    assert(!gt6_usb_sync_hle_find_ldd(usb,0x046d,0xc2a1,&found));
    assert(HLE(usb,GT6_HLE_USB_LDD_REMOVE,base+200,0,0,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD2,base+200,0x046d,0xc2a0,0xc290,0,0,0,0)!=0);
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD,base+200,0x10000,0xc29b,0,0,0,0,0)==(int32_t)0x80110004u);
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD,base+200,0x046d,0x10000,0,0,0,0,0)!=0);
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD,VM_SIZE-8,0x046d,0xc29b,0,0,0,0,0)!=0);
    put32(base+208,0); /* mandatory attach callback */
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD,base+200,0x046d,0xc29b,0,0,0,0,0)!=0);
    put32(base+208,base+604);
    /* An absent G29 cannot be magically enumerated. */
    assert(HLE(usb,GT6_HLE_USB_LIST,base,1,base+20,0,0,0,0,0)==0);
    assert(get32(base+20)==0);
    assert(HLE(usb,GT6_HLE_USB_OPEN,0x27,0,0,0,0,0,0,0) != 0);

    gt6_usb_sync_set_connected(usb,1);
    assert(HLE(usb,GT6_HLE_USB_GET_PRIVATE_DATA,0x27,0,0,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_SET_PRIVATE_DATA,0x27,base+800,
               0,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_GET_PRIVATE_DATA,0x27,0,0,0,0,0,0,0)==
           (int32_t)(base+800));
    assert(HLE(usb,GT6_HLE_USB_GET_PRIVATE_DATA,0x26,0,0,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_GET_DEVICE_SPEED,0x27,base+850,
               0,0,0,0,0,0)==0);
    assert(vm[base+850]==1); /* PS3 full-speed USB */
    memset(vm+base+860,0xCC,7);
    assert(HLE(usb,GT6_HLE_USB_GET_DEVICE_LOCATION,0x27,base+860,
               0,0,0,0,0,0)==0);
    assert(vm[base+860]==1 && vm[base+861]==0 && vm[base+866]==0);
    assert(HLE(usb,GT6_HLE_USB_GET_DEVICE_SPEED,0x27,VM_SIZE,
               0,0,0,0,0,0)!=0);
    /* Static descriptor chain: device(18), config(9), interface(9),
     * HID(9), interrupt-IN(7), interrupt-OUT(7). The guest buffer has an
     * explicit owner here; no arbitrary PPU memory is reserved at runtime. */
    const uint32_t descriptors = base + 1000;
    assert(!gt6_usb_sync_hle_bind_static_descriptors(usb,descriptors,58));
    assert(!gt6_usb_sync_hle_bind_static_descriptors(usb,VM_SIZE-20,59));
    assert(gt6_usb_sync_hle_bind_static_descriptors(usb,descriptors,59));
    assert(vm[descriptors]==18 && vm[descriptors+1]==1);
    assert(vm[descriptors+18]==9 && vm[descriptors+19]==2);
    int32_t ddev = HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
                       0x27,0,1,0,0,0,0,0);
    assert(ddev==(int32_t)descriptors);
    int32_t diface = HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
                         0x27,ddev,4,0,0,0,0,0);
    assert(diface==(int32_t)(descriptors+27));
    int32_t depin = HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
                        0x27,diface,5,0,0,0,0,0);
    assert(depin==(int32_t)(descriptors+45));
    int32_t depout = HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
                         0x27,depin,5,0,0,0,0,0);
    assert(depout==(int32_t)(descriptors+52));
    assert(vm[depin+2]==0x81 && vm[depout+2]==0x01);
    assert(HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
               0x27,depout,5,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
               0x26,0,1,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
               0x27,descriptors+1,4,0,0,0,0,0)==0);
    vm[descriptors+18]=1; /* corrupt bLength: reject entire walk */
    assert(HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
               0x27,ddev,5,0,0,0,0,0)==0);
    vm[descriptors+18]=9;

    Gt6G27Input input={0};
    input.steering=0x2345; input.throttle=255; input.brake=128; input.hat=8;
    gt6_usb_sync_set_input(usb,&input);
    assert(HLE(usb,GT6_HLE_USB_LIST,base,1,base+20,0,0,0,0,0)==0);
    assert(get32(base+20)==1);
    assert(get32(base)==GT6_WHEEL_BUS_DEVICE_ID);
    assert(vm[base+4]==0x04 && vm[base+5]==0x6d); /* BE VID Logitech */
    assert(vm[base+6]==0xc2 && vm[base+7]==0x9b); /* BE PID G27 */
    assert(HLE(usb,GT6_HLE_USB_LIST,base,0,base+20,0,0,0,0,0)==0);
    assert(get32(base+20)==1); /* count even if capacity=0 */
    assert(HLE(usb,GT6_HLE_USB_LIST,base,1,0,0,0,0,0,0)!=0);
    assert(HLE(usb,GT6_HLE_USB_LIST,VM_SIZE-8,1,base+20,0,0,0,0,0)!=0);

    int32_t ctrl=HLE(usb,GT6_HLE_USB_OPEN,0x27,0,0,0,0,0,0,0);
    assert(ctrl);
    /* Endpoint descriptor: bLength, bDescriptorType, bEndpointAddress, ... */
    const uint8_t ed_in[7]={7,5,GT6_G27_EP_IN,3,0x40,0,1};
    const uint8_t ed_out[7]={7,5,GT6_G27_EP_OUT,3,0x40,0,1};
    memcpy(vm+base+300,ed_in,sizeof ed_in);
    memcpy(vm+base+320,ed_out,sizeof ed_out);
    int32_t pin=HLE(usb,GT6_HLE_USB_OPEN,0x27,base+300,0,0,0,0,0,0);
    assert(pin && pin != ctrl);
    int32_t pout=HLE(usb,GT6_HLE_USB_OPEN,0x27,base+320,0,0,0,0,0,0);
    assert(pout && pout != pin);
    vm[base+320+2]=0x82;
    assert(HLE(usb,GT6_HLE_USB_OPEN,0x27,base+320,0,0,0,0,0,0)!=0);
    vm[base+320+2]=GT6_G27_EP_OUT;

    /* PS3 HID GET_DESCRIPTOR (18-byte USB device descriptor). */
    const uint8_t getdesc[8]={0x80,6,1,0,0,0,0,18};
    memcpy(vm+base+400,getdesc,sizeof getdesc);
    assert(HLE(usb,GT6_HLE_USB_CONTROL,ctrl,base+400,base+100,0,0,0,0,0)==0);
    assert(vm[base+100]==18 && vm[base+101]==1);
    /* A report descriptor actually advertises 133 bytes; valid wLength
     * can be larger, and the short response must leave tail bytes alone. */
    const uint8_t get_report_desc[8]={0x81,6,0x22,0,0,0,0,200};
    memcpy(vm+base+400,get_report_desc,8);
    memset(vm+base+1200,0xcd,200);
    assert(HLE(usb,GT6_HLE_USB_CONTROL,ctrl,base+400,base+1200,
               base+604,base+559,0,0,0)==0);
    Gt6HleDone descriptor_done;
    assert(gt6_usb_sync_hle_take_done(usb,&descriptor_done));
    assert(descriptor_done.result==0 && descriptor_done.count==133);
    assert(vm[base+1200]==5 && vm[base+1332]==0xc0 && vm[base+1333]==0xcd);

    const uint8_t setcfg[8]={0,9,0,1,0,0,0,0};
    memcpy(vm+base+400,setcfg,sizeof setcfg);
    assert(HLE(usb,GT6_HLE_USB_CONTROL,ctrl,base+400,0,0,0,0,0,0)==0);

    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pin,base+100,11,0,0,0,0,0)==0);
    assert(vm[base+103]==((0x2345&63)<<2) && vm[base+104]==(0x2345>>6));
    /* A complete Logitech report traverses this HLE path; motors stay OFF. */
    const uint8_t report[16]={0x11,0x08,0,0x80,0,0,0};
    memcpy(vm+base+100,report,sizeof report);
    uint32_t accepted=0, unsupported=0;
    gt6_usb_sync_ffb_status(usb,&accepted,&unsupported,NULL,NULL,NULL);
    const uint32_t before=accepted;
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,base+100,16,base+604,
               base+560,0,0,0)==0);
    gt6_usb_sync_ffb_status(usb,&accepted,&unsupported,NULL,NULL,NULL);
    assert(accepted>before); /* USB OUT ran, but no physical motor exists */
    Gt6HleDone completed={0};
    assert(gt6_usb_sync_hle_take_done(usb,&completed));
    assert(completed.opd_ea==base+604 && completed.guest_arg==base+560);
    assert(completed.result==0 && completed.count==16 && completed.pipe_id==(uint32_t)pout);
    assert(!gt6_usb_sync_hle_take_done(usb,&completed));
    const uint8_t no_effect[12]={0};
    memcpy(vm+base+100,no_effect,sizeof no_effect);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,base+100,12,base+604,
               base+575,0,0,0)==0);
    assert(gt6_usb_sync_hle_take_done(usb,&completed));
    assert(completed.result==0 && completed.count==12);
    memcpy(vm+base+100,report,sizeof report);
    assert(HLE(usb,GT6_HLE_USB_CONTROL,ctrl,base+400,0,base+604,
               base+561,0,0,0)==0);
    assert(gt6_usb_sync_hle_take_done(usb,&completed));
    assert(completed.result==0 && completed.count==0 && completed.guest_arg==base+561);
    /* Real GT6 issues a short unsupported Feature GET_REPORT -> OHCI_CC_STALL=4,
     * not a fatal LDD detach. Full 145-byte G27 shifter calibration (0x0091)
     * succeeds with full [0,255] X/Y bounds so liblgff preserves shifter_x/y (#89). */
    const uint8_t feature[8]={0xa1,1,3,0,0,0,0,2};
    memcpy(vm+base+400,feature,sizeof feature);
    assert(HLE(usb,GT6_HLE_USB_CONTROL,ctrl,base+400,base+100,
               base+604,base+562,0,0,0)==0);
    assert(gt6_usb_sync_hle_take_done(usb,&completed));
    assert(completed.result==4 && completed.count==0 &&
           completed.guest_arg==base+562);
    const uint8_t calib_req[8]={0xa1,1,3,0,0,0,0,0x91};
    memcpy(vm+base+400,calib_req,sizeof calib_req);
    memset(vm+base+1400,0x55,0x91);
    assert(HLE(usb,GT6_HLE_USB_CONTROL,ctrl,base+400,base+1400,
               base+604,base+563,0,0,0)==0);
    assert(gt6_usb_sync_hle_take_done(usb,&completed));
    assert(completed.result==0 && completed.count==145 &&
           completed.guest_arg==base+563);
    assert(vm[base+1400+0x10]==0x00 && vm[base+1400+0x1A]==0xFF &&
           vm[base+1400+0x1B]==0x00 && vm[base+1400+0x11]==0xFF);
    memcpy(vm+base+400,setcfg,sizeof setcfg);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,base+100,16,1,0,0,0,0)==
           (int32_t)0x80110004u); /* invalid guest OPD: no USB side effect */
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,base+100,16,
               UINT64_C(0x100000000),0,0,0,0)==(int32_t)0x80110004u);
    assert(!gt6_usb_sync_hle_take_done(usb,&completed));
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,base+100,16,0,0,0,0,0)==0);
    gt6_usb_sync_ffb_status(usb,&accepted,&unsupported,NULL,NULL,NULL);
    assert(accepted>0);
    assert(gt6_usb_sync_last_ffb_report_ms(usb)==100);

    /* Independent budgets: a full IN queue must not reject FFB OUT,
     * and a full control/OUT queue must return the real IOREQ error. */
    for (unsigned i=0;i<GT6_HLE_IN_CAPACITY;++i)
        assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pin,base+100,11,
                   base+604,base+700+i,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pin,base+100,11,
               base+604,0,0,0,0)==(int32_t)0x8011000eu);
    const int32_t wrong_type=HLE(usb,GT6_HLE_USB_BULK,pout,base+100,16,
               base+604,0,0,0,0);
    assert(wrong_type==(int32_t)0x80110005u);
    for (unsigned i=0;i<GT6_HLE_CONTROL_OUT_CAPACITY;i++)
        assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,base+100,16,
                   base+604,base+900+i,0,0,0)==0);
    gt6_usb_sync_ffb_status(usb,&accepted,&unsupported,NULL,NULL,NULL);
    const uint32_t before_full=accepted;
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,base+100,16,
               base+604,0,0,0,0)==(int32_t)0x8011000eu);
    gt6_usb_sync_ffb_status(usb,&accepted,&unsupported,NULL,NULL,NULL);
    assert(accepted==before_full);
    MockDone done={0}; done.usb=usb;
#ifdef GT6_USB_COALESCE
    /* A backlog cannot burst multiple IN callbacks simply because all
     * submission deadlines are in the past. OUT stays independent. */
    unsigned total=gt6_usb_sync_hle_pump_done(usb,mock_ppu_done,&done,99);
    for (unsigned i=0;i<100 && total<GT6_HLE_DONE_CAPACITY;i++) {
        const struct timespec pause={0,10000000L};
        nanosleep(&pause,NULL);
        total+=gt6_usb_sync_hle_pump_done(usb,mock_ppu_done,&done,99);
    }
    assert(total==GT6_HLE_DONE_CAPACITY && done.calls==total);
    assert(done.last_result==0 && done.last_opd==base+604);
#else
    assert(gt6_usb_sync_hle_pump_done(usb,mock_ppu_done,&done,99)==GT6_HLE_DONE_CAPACITY);
    assert(done.calls==GT6_HLE_DONE_CAPACITY && done.last_result==0 &&
           done.last_count==16 && done.last_arg==base+963 &&
           done.last_opd==base+604);
#endif
    assert(gt6_usb_sync_hle_pump_done(usb,mock_ppu_done,&done,8)==0);

    /* Executor failure must not be reported as a successful guest callback. */
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pin,base+100,11,
               base+604,base+711,0,0,0)==0);
    done.reject=1;
#ifdef GT6_USB_COALESCE
    assert(gt6_usb_sync_hle_wait_work(usb));
#endif
    assert(gt6_usb_sync_hle_pump_done(usb,mock_ppu_done,&done,8)==1);
    assert(gt6_usb_sync_hle_pump_done(usb,mock_ppu_done,&done,8)==0);
    done.reject=0;

    /* A transfer completion must not outlive a closed pipe. */
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pin,base+100,11,
               base+604,base+712,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_CLOSE,ctrl,0,0,0,0,0,0,0)==0);
#ifdef GT6_USB_COALESCE
    assert(gt6_usb_sync_hle_wait_work(usb));
#endif
    assert(gt6_usb_sync_hle_take_done(usb,&completed));
    assert(completed.pipe_id==(uint32_t)pin && completed.guest_arg==base+712);
    assert(gt6_usb_sync_hle_done_current(usb,&completed));
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pin,base+100,11,
               base+604,base+713,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_CLOSE,pin,0,0,0,0,0,0,0)==0);
    /* A ticket already popped from the queue must still be rejected if
     * its pipe was closed before the PPU callback actually began. */
    assert(!gt6_usb_sync_hle_done_current(usb,&completed));
    assert(!gt6_usb_sync_hle_take_done(usb,&completed));

    /* Out-of-range guest addresses, excessive packets and pipe-direction mixups. */
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,VM_SIZE-2,16,0,0,0,0,0)!=0);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pin,base+100,65,0,0,0,0,0)!=0);
    assert(HLE(usb,GT6_HLE_USB_CONTROL,pin,base+400,base+100,0,0,0,0,0)!=0);
    assert(HLE(usb,GT6_HLE_USB_CLOSE,pout,0,0,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_CLOSE,pout,0,0,0,0,0,0,0)!=0);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,base+100,16,0,0,0,0,0)!=0);

    ctrl=HLE(usb,GT6_HLE_USB_OPEN,0x27,0,0,0,0,0,0,0);
    assert(ctrl);
    assert(HLE(usb,GT6_HLE_USB_CONTROL,ctrl,base+400,0,
               base+604,base+714,0,0,0)==0);
    gt6_usb_sync_set_connected(usb,0);
    assert(!gt6_usb_sync_hle_take_done(usb,&completed));
    assert(HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
               0x27,0,1,0,0,0,0,0)==0);
    assert(gt6_usb_sync_last_ffb_report_ms(usb)==0);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pin,base+100,11,0,0,0,0,0)!=0);
    assert(HLE(usb,GT6_HLE_USB_END,0,0,0,0,0,0,0,0)==0);
    assert(!gt6_usb_sync_hle_find_ldd(usb,0x046d,0xc29b,&found));
    assert(HLE(usb,GT6_HLE_USB_LIST,base,1,base+20,0,0,0,0,0)!=0);
    assert(HLE(usb,GT6_HLE_USB_INIT,0,0,0,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,
               0x27,0,1,0,0,0,0,0)==0);
    gt6_usb_sync_set_connected(usb,1);
    pout=HLE(usb,GT6_HLE_USB_OPEN,0x27,base+320,0,0,0,0,0,0);
    assert(pout>0);
    memcpy(vm+base+100,report,sizeof report);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,base+100,16,0,0,0,0,0)==0);
    assert(gt6_usb_sync_last_ffb_report_ms(usb)==100);
    assert(HLE(usb,GT6_HLE_USB_END,0,0,0,0,0,0,0,0)==0);
    assert(gt6_usb_sync_last_ffb_report_ms(usb)==0);
    uint8_t playing=0xff;
    gt6_usb_sync_ffb_status(usb,NULL,NULL,NULL,NULL,&playing);
    assert(playing==0);
    gt6_usb_sync_shutdown(usb);
    assert(HLE(usb,GT6_HLE_USB_INIT,0,0,0,0,0,0,0,0)!=0);
    gt6_usb_sync_destroy(usb);
}

static void test_callback_jobs_without_guest_execution(void)
{
    memset(vm, 0, sizeof vm);
    const uint32_t ops=BE_BASE+200;
    put32(ops,BE_BASE+500);
    put32(ops+4,BE_BASE+600);
    put32(ops+8,BE_BASE+604);
    put32(ops+12,BE_BASE+608);
    Gt6UsbSync *usb=gt6_usb_sync_create(vm,sizeof vm);
    assert(usb);
    assert(HLE(usb,GT6_HLE_USB_INIT,0,0,0,0,0,0,0,0)==0);
    gt6_usb_sync_set_connected(usb,1);
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD,ops,0x046d,0xc29b,0,0,0,0,0)==0);
    Gt6HleLiveStatus live={0};
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(live.registered_ldds==1 && live.matched_g27==1 &&
           live.bound_ops_ea==ops && live.callback_pending==1 &&
           live.callback_kind==GT6_HLE_CALLBACK_PROBE && !live.callback_attached);

    Gt6HleCallback probe={0}, attach={0}, detach={0};
    assert(gt6_usb_sync_hle_take_callback(usb,&probe));
    assert(probe.kind==GT6_HLE_CALLBACK_PROBE && probe.opd_ea==BE_BASE+600);
    assert(probe.ops_ea==ops && probe.device_id==GT6_WHEEL_BUS_DEVICE_ID);
    assert(gt6_usb_sync_hle_callback_current(usb,&probe));
    assert(!gt6_usb_sync_hle_take_callback(usb,&attach));
    /* A real bridge would now call ppu_guest_call(PROBE OPD, dev_id), on a
     * PPU thread OUTSIDE the USB mutex, and pass its guest return code. */
    assert(gt6_usb_sync_hle_complete_callback(usb,&probe,0));
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(live.last_callback_seen && live.last_callback_result==0 &&
           live.last_callback_kind==GT6_HLE_CALLBACK_PROBE && !live.callback_attached);
    assert(gt6_usb_sync_hle_take_callback(usb,&attach));
    assert(attach.kind==GT6_HLE_CALLBACK_ATTACH && attach.opd_ea==BE_BASE+604);
    assert(!gt6_usb_sync_hle_complete_callback(usb,&probe,0));
    assert(gt6_usb_sync_hle_complete_callback(usb,&attach,0));
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(live.callback_attached && live.last_callback_kind==GT6_HLE_CALLBACK_ATTACH);
    assert(!gt6_usb_sync_hle_take_callback(usb,&detach));
    assert(HLE(usb,GT6_HLE_USB_SET_PRIVATE_DATA,0x27,BE_BASE+990,
               0,0,0,0,0,0)==0);
    gt6_usb_sync_set_connected(usb,0);
    gt6_usb_sync_set_connected(usb,0); /* idempotent: no lost pending DETACH */
    assert(gt6_usb_sync_hle_take_callback(usb,&detach));
    assert(detach.kind==GT6_HLE_CALLBACK_DETACH && detach.opd_ea==BE_BASE+608);
    assert(gt6_usb_sync_hle_callback_current(usb,&detach));
    /* Detach callback must still access the driver-owned pointer after the
     * physical wheel disappeared; cleanup happens AFTER guest detach. */
    assert(HLE(usb,GT6_HLE_USB_GET_PRIVATE_DATA,0x27,0,0,0,0,0,0,0)==
           (int32_t)(BE_BASE+990));
    assert(gt6_usb_sync_hle_complete_callback(usb,&detach,0));
    assert(HLE(usb,GT6_HLE_USB_GET_PRIVATE_DATA,0x27,0,0,0,0,0,0,0)==0);
    assert(!gt6_usb_sync_hle_take_callback(usb,&detach));

    /* A physical unplug while PROBE is in flight invalidates that ticket.
     * Its stale result must not schedule ATTACH after the device disappears. */
    gt6_usb_sync_set_connected(usb,1);
    assert(gt6_usb_sync_hle_take_callback(usb,&probe));
    assert(gt6_usb_sync_hle_callback_current(usb,&probe));
    gt6_usb_sync_set_connected(usb,0);
    assert(!gt6_usb_sync_hle_callback_current(usb,&probe));
    assert(!gt6_usb_sync_hle_complete_callback(usb,&probe,0));
    assert(!gt6_usb_sync_hle_take_callback(usb,&attach));

    /* Failed PROBE -> no ATTACH; next physical reconnect can retry. */
    gt6_usb_sync_set_connected(usb,1);
    assert(gt6_usb_sync_hle_take_callback(usb,&probe));
    assert(gt6_usb_sync_hle_complete_callback(usb,&probe,-1));
    assert(!gt6_usb_sync_hle_take_callback(usb,&attach));
    gt6_usb_sync_set_connected(usb,0);
    gt6_usb_sync_set_connected(usb,1);
    assert(gt6_usb_sync_hle_take_callback(usb,&probe));
    assert(gt6_usb_sync_hle_complete_callback(usb,&probe,0));
    assert(gt6_usb_sync_hle_take_callback(usb,&attach));
    assert(gt6_usb_sync_hle_complete_callback(usb,&attach,0));

    /* Unregister may dispose its callback table: cancel jobs immediately.
     * Only physical disconnect emits DETACH. */
    assert(HLE(usb,GT6_HLE_USB_LDD_REMOVE,ops,0,0,0,0,0,0,0)==0);
    assert(!gt6_usb_sync_hle_take_callback(usb,&detach));
    assert(!gt6_usb_sync_hle_take_callback(usb,&probe));

    /* A real dispatcher supplies its guest PPU invoker. The pump enforces a
     * bounded budget and releases the mutex during each guest invocation. */
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD,ops,0x046d,0xc29b,0,0,0,0,0)==0);
    MockPpu mock={0}; mock.usb=usb;
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&mock,1)==1);
    assert(mock.calls==1 && mock.visited[0]==BE_BASE+600);
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&mock,99)==1);
    assert(mock.calls==2 && mock.visited[1]==BE_BASE+604);
    gt6_usb_sync_set_connected(usb,0);
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&mock,4)==1);
    assert(mock.visited[2]==BE_BASE+608);

    /* Disconnect inside the mock PPU PROBE: the old ticket is invalidated
     * and ATTACH is not invoked after the device is gone. */
    mock.calls=0; mock.unplug_on_probe=1;
    gt6_usb_sync_set_connected(usb,1);
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&mock,4)==1);
    assert(mock.calls==1 && mock.visited[0]==BE_BASE+600);
    mock.unplug_on_probe=0;

    /* An unavailable guest executor fails closed, no fake attach. */
    mock.calls=0; mock.fail_on_probe=1;
    gt6_usb_sync_set_connected(usb,1);
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&mock,4)==1);
    assert(mock.calls==1);
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&mock,4)==0);
    mock.fail_on_probe=0;

    assert(HLE(usb,GT6_HLE_USB_END,0,0,0,0,0,0,0,0)==0);
    gt6_usb_sync_destroy(usb);
}

typedef struct {
    Gt6UsbSync *usb;
    pthread_mutex_t mutex;
    pthread_cond_t condition;
    unsigned ldd_calls;
    unsigned done_calls;
    MockPpu ppu;
    MockDone done;
} AsyncUsbFixture;

static int async_ldd_call(void *opaque, uint32_t opd,
                           uint32_t device, int32_t *result)
{
    AsyncUsbFixture *f=(AsyncUsbFixture *)opaque;
    const int invoked=mock_ppu_invoke(&f->ppu,opd,device,result);
    pthread_mutex_lock(&f->mutex);
    ++f->ldd_calls;
    pthread_cond_broadcast(&f->condition);
    pthread_mutex_unlock(&f->mutex);
    return invoked;
}

static int async_done_call(void *opaque, uint32_t opd, int32_t result,
                            int32_t count, uint32_t arg)
{
    AsyncUsbFixture *f=(AsyncUsbFixture *)opaque;
    const int invoked=mock_ppu_done(&f->done,opd,result,count,arg);
    pthread_mutex_lock(&f->mutex);
    ++f->done_calls;
    pthread_cond_broadcast(&f->condition);
    pthread_mutex_unlock(&f->mutex);
    return invoked;
}

static void *async_usb_worker(void *opaque)
{
    AsyncUsbFixture *f=(AsyncUsbFixture *)opaque;
    while(gt6_usb_sync_hle_wait_work(f->usb)) {
        (void)gt6_usb_sync_hle_pump_callbacks(f->usb,async_ldd_call,f,4);
        (void)gt6_usb_sync_hle_pump_done(f->usb,async_done_call,f,8);
    }
    return NULL;
}

static void wait_async_calls(AsyncUsbFixture *f, unsigned ldd, unsigned done)
{
    struct timespec limit;
    assert(clock_gettime(CLOCK_REALTIME,&limit)==0);
    limit.tv_sec+=3;
    pthread_mutex_lock(&f->mutex);
    while(f->ldd_calls < ldd || f->done_calls < done)
        assert(pthread_cond_timedwait(&f->condition,&f->mutex,&limit)==0);
    pthread_mutex_unlock(&f->mutex);
}

static void test_async_worker_late_hotplug_and_transfer_done(void)
{
    memset(vm,0,sizeof vm);
    const uint32_t ops=BE_BASE+200;
    put32(ops,BE_BASE+500);
    put32(ops+4,BE_BASE+600);
    put32(ops+8,BE_BASE+604);
    put32(ops+12,BE_BASE+608);
    Gt6UsbSync *usb=gt6_usb_sync_create(vm,sizeof vm);
    assert(usb);
    assert(HLE(usb,GT6_HLE_USB_INIT,0,0,0,0,0,0,0,0)==0);
    assert(HLE(usb,GT6_HLE_USB_LDD_ADD,ops,0x046d,0xc29b,0,0,0,0,0)==0);
    AsyncUsbFixture f={0};
    f.usb=usb;
    f.ppu.usb=usb;
    f.done.usb=usb;
    assert(pthread_mutex_init(&f.mutex,NULL)==0);
    assert(pthread_cond_init(&f.condition,NULL)==0);
    pthread_t worker;
    assert(pthread_create(&worker,NULL,async_usb_worker,&f)==0);
    /* HLE LDD was registered BEFORE the physical wheel was plugged in. */
    gt6_usb_sync_set_connected(usb,1);
    wait_async_calls(&f,2,0); /* real host-thread PROBE followed by ATTACH */

    const uint8_t ed_in[7]={7,5,GT6_G27_EP_IN,3,0x40,0,1};
    memcpy(vm+BE_BASE+300,ed_in,sizeof ed_in);
    const int32_t pin=HLE(usb,GT6_HLE_USB_OPEN,0x27,BE_BASE+300,
                          0,0,0,0,0,0);
    assert(pin>0);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pin,BE_BASE+100,11,
               BE_BASE+900,BE_BASE+901,0,0,0)==0);
    wait_async_calls(&f,2,1); /* completion on worker; not inside HLE call */
    assert(f.done.last_opd==BE_BASE+900 && f.done.last_arg==BE_BASE+901 &&
           f.done.last_count==11 && f.done.last_result==0);

    gt6_usb_sync_set_connected(usb,0);
    wait_async_calls(&f,3,1); /* DETACH due to host-side disconnect */
    gt6_usb_sync_shutdown(usb);
    assert(pthread_join(worker,NULL)==0);
    assert(pthread_cond_destroy(&f.condition)==0);
    assert(pthread_mutex_destroy(&f.mutex)==0);
    gt6_usb_sync_destroy(usb);
}

static void test_interrupt_frames_and_independent_control(void)
{
    /* Deterministic host clock: two IN requests share submission time, but
     * must consume distinct 2-ms USB frames. An EP0 completion may bypass
     * both even when queued after them. No sleeping or physical wheel. */
    memset(vm, 0, sizeof vm);
    Gt6Lv2Usb guest;
    gt6_lv2_usb_init(&guest, vm, sizeof vm);
    Gt6HleUsb hle;
    gt6_hle_usb_init(&hle, &guest);
    const uint64_t zero[8] = {0};
    assert(gt6_hle_usb_call(&hle, GT6_HLE_USB_INIT, zero, 100) == 0);
    gt6_lv2_usb_set_connected(&guest, 1);
    gt6_hle_usb_connection_changed(&hle, 1);

    const uint8_t ep_in[7] = {7, 5, GT6_G27_EP_IN, 3, 16, 0, 2};
    const uint8_t set_config[8] = {0, 9, 0, 1, 0, 0, 0, 0};
    memcpy(vm + BE_BASE + 300, ep_in, sizeof ep_in);
    memcpy(vm + BE_BASE + 400, set_config, sizeof set_config);
    uint64_t open[8] = {GT6_WHEEL_BUS_DEVICE_ID, 0};
    const int32_t ctrl = gt6_hle_usb_call(&hle, GT6_HLE_USB_OPEN, open, 100);
    open[1] = BE_BASE + 300;
    const int32_t pin = gt6_hle_usb_call(&hle, GT6_HLE_USB_OPEN, open, 100);
    assert(ctrl > 0 && pin > 0 && ctrl != pin);

    const uint64_t in[8] = {(uint32_t)pin, BE_BASE + 100, 11,
                            BE_BASE + 700, BE_BASE + 701};
    memset(vm + BE_BASE + 100, 0xa5, 11);
    assert(gt6_hle_usb_call(&hle, GT6_HLE_USB_INTERRUPT, in, 100) == 0);
    assert(gt6_hle_usb_call(&hle, GT6_HLE_USB_INTERRUPT, in, 100) == 0);
    /* Submission reserves two USB frames; it does not snapshot the
     * position or overwrite the guest input buffer prematurely. */
    assert(vm[BE_BASE + 100 + 5] == 0xa5);
    assert(gt6_hle_usb_done_delay_ms(&hle, 100) == 2);
    const uint64_t control[8] = {(uint32_t)ctrl, BE_BASE + 400,
                                 0, BE_BASE + 700, BE_BASE + 702};
    assert(gt6_hle_usb_call(&hle, GT6_HLE_USB_CONTROL, control, 100) == 0);

    Gt6HleDone done = {0};
    assert(gt6_hle_usb_done_delay_ms(&hle, 100) == 0);
    assert(gt6_hle_usb_take_done(&hle, &done, 100));
    assert(done.pipe_id == (uint32_t)ctrl && done.guest_arg == BE_BASE + 702);
    assert(gt6_hle_usb_done_delay_ms(&hle, 100) == 2);
    assert(!gt6_hle_usb_take_done(&hle, &done, 101));
    Gt6G27Input live = guest.bus.wheel.input;
    live.throttle = 127;
    gt6_lv2_usb_set_input(&guest, &live);
    assert(gt6_hle_usb_take_done(&hle, &done, 102));
    assert(done.pipe_id == (uint32_t)pin && done.ready_ms == 102);
    assert(done.count == 11 && done.result == 0);
    assert(vm[BE_BASE + 100 + 5] == 128);
    live.throttle = 255;
    gt6_lv2_usb_set_input(&guest, &live);
    assert(gt6_hle_usb_done_delay_ms(&hle, 103) == 1);
    assert(gt6_hle_usb_take_done(&hle, &done, 104));
    assert(done.pipe_id == (uint32_t)pin && done.ready_ms == 104);
    assert(done.count == 11 && done.result == 0);
    assert(vm[BE_BASE + 100 + 5] == 0);
    assert(gt6_hle_usb_done_delay_ms(&hle, 104) == UINT32_MAX);
#ifdef GT6_PERF
    assert(hle.queue_stats.queued[GT6_QUEUE_IN]==2 &&
           hle.queue_stats.taken[GT6_QUEUE_IN]==2 &&
           hle.queue_stats.pending[GT6_QUEUE_IN]==0 &&
           hle.queue_stats.peak[GT6_QUEUE_IN]==2);
    assert(hle.queue_stats.queued[GT6_QUEUE_CONTROL]==1 &&
           hle.queue_stats.taken[GT6_QUEUE_CONTROL]==1 &&
           hle.queue_stats.peak_total==3);
#endif

#ifdef GT6_USB_COALESCE
    /* Three identical accepted requests, delayed wake at 120ms. */
    for (unsigned i=0;i<3;i++)
        assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INTERRUPT,in,104)==0);
    assert(gt6_hle_usb_done_delay_ms(&hle,104)==8);
    assert(!gt6_hle_usb_take_done(&hle,&done,111));
    assert(gt6_hle_usb_take_done(&hle,&done,120));
    assert(!gt6_hle_usb_take_done(&hle,&done,120));
    assert(gt6_hle_usb_done_delay_ms(&hle,121)==7);
    live.clutch=200;
    gt6_lv2_usb_set_input(&guest,&live);
    assert(gt6_hle_usb_done_delay_ms(&hle,121)==1);
    assert(gt6_hle_usb_take_done(&hle,&done,122));
    assert(vm[BE_BASE+100+7]==55);
    assert(!gt6_hle_usb_take_done(&hle,&done,129));
    assert(gt6_hle_usb_take_done(&hle,&done,130));
    assert(gt6_hle_usb_done_delay_ms(&hle,130)==UINT32_MAX);
    /* Reopen a pipe: first report is never throttled by the dead generation. */
    uint64_t close_args[8]={(uint32_t)pin};
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_CLOSE,close_args,131)==0);
    const int32_t reopened=gt6_hle_usb_call(&hle,GT6_HLE_USB_OPEN,open,131);
    assert(reopened>0 && reopened!=pin);
    uint64_t reopen_in[8]={(uint32_t)reopened,BE_BASE+100,11,BE_BASE+700,BE_BASE+703};
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INTERRUPT,reopen_in,131)==0);
    assert(gt6_hle_usb_done_delay_ms(&hle,131)==2);
    assert(gt6_hle_usb_take_done(&hle,&done,133));
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_CLOSE,reopen_in,134)==0);
    /* Reuse fixture's original sequence below with a new pipe generation. */
    const int32_t fresh_pin=gt6_hle_usb_call(&hle,GT6_HLE_USB_OPEN,open,135);
    uint64_t fresh_in[8]={(uint32_t)fresh_pin,BE_BASE+100,11,BE_BASE+700,BE_BASE+701};
#else
    const uint64_t *fresh_in=in;
#endif

    /* If the real host stops polling cellPad, the next USB IN must never
     * replay the last held full-throttle sample forever. The synchronized
     * runtime enables this lease; direct HLE fixtures opt in explicitly. */
    hle.enforce_input_liveness = 1;
    gt6_hle_usb_note_host_input(&hle, 104);
    assert(gt6_hle_usb_call(&hle, GT6_HLE_USB_INTERRUPT, fresh_in, 500) == 0);
    assert(gt6_hle_usb_take_done(&hle, &done, 502));
    assert(done.count == 11 && vm[BE_BASE + 100 + 5] == 255);
    gt6_hle_usb_note_host_input(&hle, 503);
    assert(gt6_hle_usb_call(&hle, GT6_HLE_USB_INTERRUPT, fresh_in, 503) == 0);
    assert(gt6_hle_usb_take_done(&hle, &done, 505));
    assert(done.count == 11 && vm[BE_BASE + 100 + 5] == 0);
#ifdef GT6_PERF
    assert(hle.queue_stats.in_stale_neutral==1);
    /* Fill the accepted IN budget while preserving the explicitly separate
     * OUT/control budget. Then cancel all accepted tickets by End. */
    for (unsigned i=0;i<GT6_HLE_IN_CAPACITY;i++)
        assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INTERRUPT,fresh_in,506)==0);
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INTERRUPT,fresh_in,506)!=0);
    assert(hle.queue_stats.full[GT6_QUEUE_IN]==1 &&
           hle.queue_stats.peak[GT6_QUEUE_IN]==GT6_HLE_IN_CAPACITY &&
           hle.queue_stats.pending[GT6_QUEUE_IN]==GT6_HLE_IN_CAPACITY);
#endif
    assert(gt6_hle_usb_call(&hle, GT6_HLE_USB_END, zero, 506) == 0);
#ifdef GT6_PERF
    assert(hle.queue_stats.pending[GT6_QUEUE_IN]==0);
    assert(hle.queue_stats.canceled[GT6_QUEUE_IN]==GT6_HLE_IN_CAPACITY);
    for (unsigned k=0;k<GT6_QUEUE_KINDS;k++)
        assert(hle.queue_stats.queued[k]==hle.queue_stats.taken[k]+
               hle.queue_stats.canceled[k]+hle.queue_stats.pending[k]);
#endif
}

static int s_reject_completion_opd;

static int sparse_guest_read(void *opaque, uint32_t ea, void *out, size_t len)
{
    const uint8_t *memory = (const uint8_t *)opaque;
    if ((uint64_t)ea + len > VM_SIZE ||
        (s_reject_completion_opd && ea == BE_BASE + 710)) return -1;
    memcpy(out, memory + ea, len);
    return 0;
}

static int sparse_guest_write(void *opaque, uint32_t ea,
                              const void *src, size_t len)
{
    uint8_t *memory = (uint8_t *)opaque;
    if ((uint64_t)ea + len > VM_SIZE) return -1;
    memcpy(memory + ea, src, len);
    return 0;
}

typedef struct {
    uint32_t page;
    unsigned preparations;
} MockSession;

static uint32_t prepare_session(void *opaque)
{
    MockSession *s=opaque;
    ++s->preparations;
    return s->page;
}

static void test_missed_init_and_multiple_filters(void)
{
    memset(vm,0,sizeof vm);
    const uint32_t ops=BE_BASE+200;
    put32(ops+4,BE_BASE+600);put32(ops+8,BE_BASE+604);put32(ops+12,BE_BASE+608);
    Gt6UsbSync *usb=gt6_usb_sync_create(vm,sizeof vm);
    assert(usb);
    gt6_usb_sync_set_connected(usb,1);
    MockSession session={0,0};
    const uint64_t first[8]={ops,0x044f,0xb660};
    const uint64_t g27[8]={ops,GT6_G27_VID,GT6_G27_PID,GT6_G27_PID};
    const uint64_t other[8]={ops,0x046d,0xca03,0xca03};
    const uint64_t none[8]={0};
    /* Live v0.7.3 saw LddAdd without Init. Failed descriptor allocation
     * must not falsely report successful session or block a later retry. */
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_LDD_ADD,first,
           100,prepare_session,&session)==(int32_t)0x80110003u);
    Gt6HleLiveStatus live;
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(!live.initialized && !live.late_init_recovered);
    session.page=BE_BASE+1000;
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_LDD_ADD,first,
           101,prepare_session,&session)==0);
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_LDD_ADD2,g27,
           102,prepare_session,&session)==0);
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_LDD_ADD2,other,
           103,prepare_session,&session)==0);
    assert(session.preparations==2);
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(live.initialized && live.late_init_recovered==1 &&
           live.registered_ldds==3 && live.matched_g27==1 && live.callback_pending);
    assert(HLE(usb,GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR,0x27,0,1,0,0,0,0,0)==(int32_t)session.page);
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_LDD_ADD2,g27,
           104,prepare_session,&session)==(int32_t)0x80110006u);
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_INIT,none,
           105,prepare_session,&session)==0);
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_INIT,none,
           106,prepare_session,&session)==(int32_t)0x80110002u);
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_LDD_REMOVE,first,
           107,prepare_session,&session)==0);
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(live.registered_ldds==0 && !live.callback_pending);
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_END,none,
           108,prepare_session,&session)==0);
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_LDD_ADD,first,
           109,prepare_session,&session)==(int32_t)0x80110001u);
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_INIT,none,
           110,prepare_session,&session)==0);
    assert(session.preparations==3);
    gt6_usb_sync_destroy(usb);
}

typedef struct {
    int sends;
    int stops;
    int16_t level;
} NativeMotor;

static int native_motor_send(void *opaque, int16_t level, uint32_t duration)
{
    NativeMotor *motor=opaque;
    assert(duration==GT6_PUMP_INFINITE_MS);
    motor->sends++;
    motor->level=level;
    return 0;
}

static void native_motor_stop(void *opaque)
{
    NativeMotor *motor=opaque;
    motor->stops++;
    motor->level=0;
}

static void test_native_motor_lifecycle(void)
{
    memset(vm,0,sizeof vm);
    const uint32_t ops=BE_BASE+200, page=BE_BASE+1000;
    put32(ops+4,BE_BASE+600);
    put32(ops+8,BE_BASE+604);
    put32(ops+12,BE_BASE+608);
    Gt6UsbSync *usb=gt6_usb_sync_create(vm,sizeof vm);
    assert(usb);
    MockSession session={page,0};
    const uint64_t g27[8]={ops,GT6_G27_VID,GT6_G27_PID,GT6_G27_PID};
    assert(gt6_usb_sync_hle_call_prepared(usb,GT6_HLE_USB_LDD_ADD2,g27,
           100,prepare_session,&session)==0);
    Gt6HleLiveStatus live;
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(live.initialized && live.late_init_recovered && !live.callback_pending);

    Gt6FfbPump pump;
    NativeMotor motor={0};
    gt6_ffb_pump_init(&pump,&motor,native_motor_send,native_motor_stop);
    assert(gt6_ffb_pump_configure_native(&pump,.30f)==0);
    gt6_usb_sync_ffb_set_gain(usb,.30f);
    gt6_usb_sync_ffb_set_watchdog(usb,0);
    assert(gt6_usb_sync_connect_motor(usb,&pump,1)==GT6_PUMP_IDLE);
    assert(pump.enabled);
    MockPpu ppu={0}; ppu.usb=usb;
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&ppu,1)==1);
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&ppu,1)==1);
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(live.callback_attached);
    const int32_t pipe=HLE(usb,GT6_HLE_USB_OPEN,GT6_WHEEL_BUS_DEVICE_ID,
                           page+52,0,0,0,0,0,0);
    assert(pipe>0);
    /* Real GT6-style variable-force command with zero steps, padded to
     * 16 bytes. The initial command must survive the first motor tick. */
    const uint8_t force[16]={0x11,0x08,0,0x80,0,0,0};
    memcpy(vm+BE_BASE+400,force,sizeof force);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pipe,BE_BASE+400,16,
               BE_BASE+604,BE_BASE+560,0,0,0)==0);
    Gt6HleDone done;
    assert(gt6_usb_sync_hle_take_done(usb,&done));
    assert(done.result==0 && done.count==16);
    assert(gt6_usb_sync_ffb_tick(usb,&pump,0,0,101)==GT6_PUMP_SENT);
    assert(motor.sends==1 && motor.level==9830);
    assert(gt6_usb_sync_ffb_tick(usb,&pump,0,0,10000)==GT6_PUMP_IDLE);
    assert(motor.sends==1 && motor.level==9830);
    vm[BE_BASE+400]=0x13;
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pipe,BE_BASE+400,16,0,0,0,0,0)==0);
    assert(gt6_usb_sync_ffb_tick(usb,&pump,0,0,10001)==GT6_PUMP_IDLE);
    assert(motor.stops==1 && motor.level==0);
    memcpy(vm+BE_BASE+400,force,sizeof force);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pipe,BE_BASE+400,16,0,0,0,0,0)==0);
    assert(gt6_usb_sync_ffb_tick(usb,&pump,0,0,10002)==GT6_PUMP_SENT);
    assert(gt6_usb_sync_ffb_enable(usb,&pump,0)==GT6_PUMP_IDLE);
    gt6_usb_sync_set_connected(usb,0);
    assert(motor.stops==2 && motor.level==0);
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&ppu,1)==1);
    assert(gt6_usb_sync_connect_motor(usb,&pump,1)==GT6_PUMP_IDLE);
    assert(gt6_usb_sync_ffb_tick(usb,&pump,0,0,10003)==GT6_PUMP_IDLE);
    assert(motor.sends==2 && motor.level==0);
    assert(gt6_usb_sync_hle_pump_callbacks(usb,mock_ppu_invoke,&ppu,4)==2);
    const int32_t new_pipe=HLE(usb,GT6_HLE_USB_OPEN,GT6_WHEEL_BUS_DEVICE_ID,
                               page+52,0,0,0,0,0,0);
    assert(new_pipe>0 && new_pipe!=pipe);
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(live.wheel_range_deg==900);
    const uint8_t range[7]={0xf8,0x02,0,0,0,0,0};
    memcpy(vm+BE_BASE+400,range,sizeof range);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,new_pipe,BE_BASE+400,7,0,0,0,0,0)==0);
    gt6_usb_sync_hle_live_status(usb,&live);
    assert(live.wheel_range_deg==200);
    const uint8_t spring[7]={4,0,0,0,0,0,0};
    memcpy(vm+BE_BASE+400,spring,sizeof spring);
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,new_pipe,BE_BASE+400,7,0,0,0,0,0)==0);
    /* 45 physical degrees becomes 45% of virtual range, not 10%. */
    assert(gt6_usb_sync_ffb_tick(usb,&pump,.1f,0,10004)==GT6_PUMP_SENT);
    assert(motor.level < -4300 && motor.level > -4450);
    gt6_usb_sync_shutdown(usb);
    assert(gt6_usb_sync_ffb_tick(usb,&pump,0,0,10004)==GT6_PUMP_IDLE);
    assert(!pump.enabled && motor.stops==3 && motor.level==0);
    assert(gt6_usb_sync_connect_motor(usb,&pump,1)==GT6_PUMP_FAULT);
    gt6_usb_sync_destroy(usb);
}

static void test_reconnect_pipe_lifetime(void)
{
    memset(vm,0,sizeof vm);
    Gt6Lv2Usb guest;
    Gt6HleUsb hle;
    gt6_lv2_usb_init(&guest,vm,sizeof vm);
    gt6_hle_usb_init(&hle,&guest);
    const uint64_t empty[8]={0};
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INIT,empty,100)==0);
    const uint64_t open[8]={GT6_WHEEL_BUS_DEVICE_ID,0};
    int32_t previous=0;
    for (unsigned i=0;i<GT6_WHEEL_BUS_PIPES+4;i++) {
        gt6_lv2_usb_set_connected(&guest,1);
        gt6_hle_usb_connection_changed(&hle,1);
        const int32_t pipe=gt6_hle_usb_call(&hle,GT6_HLE_USB_OPEN,open,100);
        assert(pipe>0 && pipe!=previous);
        if (previous) {
            const uint64_t old[8]={(uint32_t)previous};
            assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_CLOSE,old,100)!=0);
        }
        gt6_lv2_usb_set_connected(&guest,0);
        gt6_hle_usb_connection_changed(&hle,0);
        assert(hle.opened[0]==0);
        previous=pipe;
    }
    gt6_lv2_usb_set_connected(&guest,1);
    gt6_hle_usb_connection_changed(&hle,1);
    const uint32_t ops=BE_BASE+200;
    put32(ops+4,BE_BASE+600);put32(ops+8,BE_BASE+604);put32(ops+12,BE_BASE+608);
    const uint64_t add[8]={ops,GT6_G27_VID,GT6_G27_PID};
    Gt6HleCallback job;
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_LDD_ADD,add,101)==0);
    assert(gt6_hle_usb_take_callback(&hle,&job));
    assert(gt6_hle_usb_complete_callback(&hle,&job,0,101));
    assert(gt6_hle_usb_take_callback(&hle,&job));
    const int32_t pipe=gt6_hle_usb_call(&hle,GT6_HLE_USB_OPEN,open,101);
    assert(pipe>0);
    assert(gt6_hle_usb_complete_callback(&hle,&job,0,101));
    gt6_lv2_usb_set_connected(&guest,0);
    gt6_hle_usb_connection_changed(&hle,0);
    gt6_lv2_usb_set_connected(&guest,1);
    gt6_hle_usb_connection_changed(&hle,1);
    gt6_lv2_usb_set_connected(&guest,0);
    gt6_hle_usb_connection_changed(&hle,0);
    assert(gt6_hle_usb_take_callback(&hle,&job) && job.kind==GT6_HLE_CALLBACK_DETACH);
    assert(gt6_hle_usb_complete_callback(&hle,&job,0,102));
    assert(!gt6_hle_usb_take_callback(&hle,&job));
}
static void test_driver_fallback_and_optional_callbacks(void)
{
    memset(vm,0,sizeof vm);
    Gt6Lv2Usb guest;
    Gt6HleUsb hle;
    gt6_lv2_usb_init(&guest,vm,sizeof vm);
    gt6_hle_usb_init(&hle,&guest);
    const uint64_t none[8]={0};
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INIT,none,100)==0);
    gt6_lv2_usb_set_connected(&guest,1);
    gt6_hle_usb_connection_changed(&hle,1);
    const uint32_t first=BE_BASE+200,second=BE_BASE+220;
    put32(first+4,BE_BASE+600);put32(first+8,BE_BASE+604);
    put32(second+8,BE_BASE+624); /* optional probe and detach */
    const uint64_t add_first[8]={first,GT6_G27_VID,GT6_G27_PID};
    const uint64_t add_repeat[8]={first,GT6_G27_VID,GT6_G27_PID,GT6_G27_PID+1};
    const uint64_t add_second[8]={second,GT6_G27_VID,GT6_G27_PID};
    Gt6HleCallback job;
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_LDD_ADD,add_first,100)==0);
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_LDD_ADD2,add_repeat,100)==0);
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_LDD_ADD,add_second,100)==0);
    assert(gt6_hle_usb_take_callback(&hle,&job));
    assert(job.ops_ea==first && job.kind==GT6_HLE_CALLBACK_PROBE);
    assert(gt6_hle_usb_complete_callback(&hle,&job,-1,100));
    assert(gt6_hle_usb_probe_retry_delay_ms(&hle,2100)==0);
    assert(gt6_hle_usb_take_callback(&hle,&job));
    assert(job.ops_ea==second && job.kind==GT6_HLE_CALLBACK_ATTACH);
    assert(gt6_hle_usb_complete_callback(&hle,&job,0,2100));
    assert(hle.callback_attached && hle.bound_ops_ea==second);
    const uint64_t open[8]={GT6_WHEEL_BUS_DEVICE_ID,0};
    const int32_t pipe=gt6_hle_usb_call(&hle,GT6_HLE_USB_OPEN,open,2100);
    assert(pipe>0);
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_LDD_REMOVE,add_second,2101)==0);
    assert(gt6_hle_usb_take_callback(&hle,&job) && job.ops_ea==first &&
           job.kind==GT6_HLE_CALLBACK_PROBE);
    const uint64_t close[8]={(uint32_t)pipe};
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_CLOSE,close,2101)!=0);
}

static void test_probe_retry(void)
{
    memset(vm,0,sizeof vm);
    Gt6Lv2Usb guest;
    Gt6HleUsb hle;
    gt6_lv2_usb_init(&guest,vm,sizeof vm);
    gt6_hle_usb_init(&hle,&guest);
    const uint64_t empty[8]={0};
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_INIT,empty,100)==0);
    gt6_lv2_usb_set_connected(&guest,1);
    gt6_hle_usb_connection_changed(&hle,1);
    const uint32_t ops=BE_BASE+200;
    put32(ops+4,BE_BASE+600);
    put32(ops+8,BE_BASE+604);
    put32(ops+12,BE_BASE+608);
    const uint64_t ldd[8]={ops,GT6_G27_VID,GT6_G27_PID};
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_LDD_ADD,ldd,100)==0);
    Gt6HleCallback job;
    assert(gt6_hle_usb_take_callback(&hle,&job) && job.kind==GT6_HLE_CALLBACK_PROBE);
    assert(gt6_hle_usb_complete_callback(&hle,&job,-1,100));
    assert(gt6_hle_usb_probe_retry_delay_ms(&hle,2099)==1);
    assert(!gt6_hle_usb_take_callback(&hle,&job));
    assert(gt6_hle_usb_probe_retry_delay_ms(&hle,2100)==0);
    assert(gt6_hle_usb_take_callback(&hle,&job) && job.kind==GT6_HLE_CALLBACK_PROBE);
    assert(gt6_hle_usb_complete_callback(&hle,&job,0,2100));
    assert(gt6_hle_usb_take_callback(&hle,&job) && job.kind==GT6_HLE_CALLBACK_ATTACH);
    const uint64_t open[8]={GT6_WHEEL_BUS_DEVICE_ID,0};
    const int32_t pipe=gt6_hle_usb_call(&hle,GT6_HLE_USB_OPEN,open,2100);
    assert(pipe>0);
    assert(gt6_hle_usb_complete_callback(&hle,&job,-1,2100));
    const uint64_t close[8]={(uint32_t)pipe};
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_CLOSE,close,2100)!=0);
    assert(gt6_hle_usb_call(&hle,GT6_HLE_USB_LDD_REMOVE,ldd,2101)==0);
    assert(gt6_hle_usb_probe_retry_delay_ms(&hle,4100)==UINT32_MAX);
    assert(!gt6_hle_usb_take_callback(&hle,&job));
}

static void test_unmapped_callback_has_no_out_side_effect(void)
{
    /* Address lies inside the legal guest address range, but the provider
     * refuses to read its OPD. An OUT request must not decode FFB first. */
    memset(vm, 0, sizeof vm);
    Gt6UsbSync *usb = gt6_usb_sync_create_with_guest_io(
        VM_SIZE, vm, sparse_guest_read, sparse_guest_write);
    assert(usb);
    assert(HLE(usb,GT6_HLE_USB_INIT,0,0,0,0,0,0,0,0)==0);
    gt6_usb_sync_set_connected(usb,1);
    const uint8_t ed_out[7] = {7,5,GT6_G27_EP_OUT,3,0x40,0,2};
    const uint8_t force[16] = {0x11,0x08,0,0x80,0,0,0};
    memcpy(vm + BE_BASE + 300, ed_out, sizeof ed_out);
    memcpy(vm + BE_BASE + 400, force, sizeof force);
    const int32_t pout = HLE(usb,GT6_HLE_USB_OPEN,
                             GT6_WHEEL_BUS_DEVICE_ID,BE_BASE+300,0,0,0,0,0,0);
    assert(pout > 0);
    uint32_t before = 0, after = 0;
    gt6_usb_sync_ffb_status(usb,&before,NULL,NULL,NULL,NULL);
    s_reject_completion_opd = 1;
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,BE_BASE+400,16,
               BE_BASE+710,0,0,0,0)==(int32_t)0x80110004u);
    gt6_usb_sync_ffb_status(usb,&after,NULL,NULL,NULL,NULL);
    assert(after == before);
    Gt6HleDone done = {0};
    assert(!gt6_usb_sync_hle_take_done(usb,&done));
    s_reject_completion_opd = 0;
    assert(HLE(usb,GT6_HLE_USB_INTERRUPT,pout,BE_BASE+400,16,
               BE_BASE+710,0,0,0,0)==0);
    gt6_usb_sync_ffb_status(usb,&after,NULL,NULL,NULL,NULL);
    assert(after > before);
    assert(gt6_usb_sync_hle_take_done(usb,&done));
    assert(done.count == 16 && done.result == 0);
    gt6_usb_sync_destroy(usb);
}

int main(void)
{
    test_native_hle();
    test_callback_jobs_without_guest_execution();
    test_interrupt_frames_and_independent_control();
    test_async_worker_late_hotplug_and_transfer_done();
    test_unmapped_callback_has_no_out_side_effect();
    test_probe_retry();
    test_driver_fallback_and_optional_callbacks();
    test_reconnect_pipe_lifetime();
    test_missed_init_and_multiple_filters();
    test_native_motor_lifecycle();
    puts("Partial PS3 HLE USB ABI model: offline tests passed (NOT game-ready)");
    return 0;
}
