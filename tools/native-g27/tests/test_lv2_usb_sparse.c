/* A mock sparse 32-bit guest address space: no 4 GB vm_base reservation. */
#include "../lv2_usb_bridge.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define BASE 0x18000000u
static uint8_t mapped[512];
static Gt6Lv2Usb usb;
static int reject_ea;
static int reject_read_ea;

static int range(uint32_t addr, size_t len)
{
    return addr >= BASE && (uint64_t)addr + len <= (uint64_t)BASE + sizeof mapped;
}
static int rd(void *ctx, uint32_t addr, void *dst, size_t len)
{
    (void)ctx;
    if (!range(addr,len) || (reject_read_ea && addr == (uint32_t)reject_read_ea))
        return -1;
    memcpy(dst,mapped + addr - BASE,len);
    return 0;
}
static int wr(void *ctx, uint32_t addr, const void *src, size_t len)
{
    (void)ctx;
    if (!range(addr,len) || (reject_ea && addr == (uint32_t)reject_ea)) return -1;
    memcpy(mapped + addr - BASE,src,len);
    return 0;
}
static uint32_t read_u32(unsigned offset)
{
    return (uint32_t)mapped[offset] << 24 | (uint32_t)mapped[offset+1] << 16 |
           (uint32_t)mapped[offset+2] << 8 | mapped[offset+3];
}

int main(void)
{
    memset(mapped,0,sizeof mapped);
    gt6_lv2_usb_init_with_guest_io(&usb,0x20000000u,NULL,rd,wr);
    assert(usb.vm==NULL && usb.vm_size==0x20000000u);
    assert(gt6_lv2_usb_initialize(&usb,BASE+12)==GT6_LV2_OK);
    assert(read_u32(12)==GT6_LV2_USB_HANDLE);
    gt6_lv2_usb_set_connected(&usb,1);
    memcpy(mapped+28,"lgFF_c283_c29b",14);
    assert(gt6_lv2_usb_register_extra_ldd(&usb,GT6_LV2_USB_HANDLE,
          BASE+28,14,0x046d,0xc283,0xc29b)==GT6_LV2_OK);
    assert(gt6_lv2_usb_get_device_list(&usb,GT6_LV2_USB_HANDLE,BASE+52,1)==1);
    assert(mapped[53]==GT6_WHEEL_BUS_DEVICE_ID);
    assert(gt6_lv2_usb_get_descriptor(&usb,GT6_LV2_USB_HANDLE,
          GT6_WHEEL_BUS_DEVICE_ID,BASE+80,59)==GT6_LV2_OK);
    assert(mapped[80]==18 && mapped[81]==1);

    /* A fully legal 32-bit EA can still be unmapped. Never issue a host read
     * past the sparse provider, and never consume an event on failed write. */
    assert(gt6_lv2_usb_get_descriptor(&usb,GT6_LV2_USB_HANDLE,
          GT6_WHEEL_BUS_DEVICE_ID,BASE+600,59)==GT6_LV2_BAD_MEMORY);
    reject_ea=(int)(BASE+200);
    assert(gt6_lv2_usb_receive_event(&usb,GT6_LV2_USB_HANDLE,
          BASE+160,BASE+180,BASE+200)==GT6_LV2_BAD_MEMORY);
    assert(usb.event_count==1);
    reject_ea=0;
    assert(gt6_lv2_usb_receive_event(&usb,GT6_LV2_USB_HANDLE,
          BASE+160,BASE+180,BASE+200)==GT6_LV2_OK);
    assert(mapped[167]==GT6_LV2_USB_ATTACH);
    assert(mapped[187]==GT6_WHEEL_BUS_DEVICE_ID);

    const int32_t out = gt6_lv2_usb_open_pipe(&usb,GT6_LV2_USB_HANDLE,
          GT6_WHEEL_BUS_DEVICE_ID,GT6_G27_EP_OUT);
    assert(out>0);
    mapped[240]=0x11; mapped[241]=0;
    memset(mapped+242,0x7f,5);
    const int32_t transfer=gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,
          (uint32_t)out,BASE+240,7,0,5);
    assert(transfer>0);
    assert(gt6_lv2_usb_get_transfer_status(&usb,GT6_LV2_USB_HANDLE,
          (uint32_t)transfer,BASE+320,BASE+324)==GT6_LV2_OK);
    assert(read_u32(324)==7);
    assert(usb.bus.wheel.ffb.enabled==0);
    const int32_t in = gt6_lv2_usb_open_pipe(&usb,GT6_LV2_USB_HANDLE,
          GT6_WHEEL_BUS_DEVICE_ID,GT6_G27_EP_IN);
    assert(in>0);
    reject_read_ea=(int)(BASE+240);
    /* Guest receive buffers are write-only from the device's perspective. */
    const int32_t inbound=gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,
          (uint32_t)in,BASE+240,11,0,6);
    assert(inbound>0 && mapped[240]!=0x11);
    assert(gt6_lv2_usb_transfer_data(&usb,GT6_LV2_USB_HANDLE,
          (uint32_t)out,BASE+240,7,0,7)==GT6_LV2_BAD_MEMORY);
    reject_read_ea=0;
    assert(gt6_lv2_usb_finalize(&usb,GT6_LV2_USB_HANDLE)==GT6_LV2_OK);
    puts("Sparse guest memory USB bridge: all tests passed");
    return 0;
}
