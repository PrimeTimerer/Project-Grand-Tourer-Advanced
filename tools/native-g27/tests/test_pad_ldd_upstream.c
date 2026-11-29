/* SPDX-License-Identifier: MIT
 * DLL logical-pad layer with the original GT6 cellPad.c implementation.
 * Build against the upstream source after its own input patches, without
 * our 0083 patch. This validates the real ordinary pad callbacks.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../pad_ldd.h"
#ifndef GT6_PAD_SOURCE
#error "Define GT6_PAD_SOURCE to the original upstream cellPad.c file."
#endif
#include GT6_PAD_SOURCE
static uint8_t mem[65536];
uint8_t *vm_base=mem;
uint32_t g_ww_lo,g_ww_hi;
int g_resv_store_active;
void ps3_ww_report_inline(uint32_t a,uint64_t v,int w){(void)a;(void)v;(void)w;}
void ppu_resv_break_store(uint64_t a){(void)a;}
int spu_coh_is_reserved(uint32_t a){(void)a;return 0;}
void spu_lockline_lock(void){}
void spu_lockline_unlock(void){}
void spu_coh_notify_write(uint32_t a){(void)a;}
u32 cellGcm_flip_request_count(void){return 0;}

static int rd(void *opaque,uint32_t a,void *dst,size_t n)
{
    (void)opaque;
    if ((uint64_t)a+n>sizeof mem) return -1;
    memcpy(dst,mem+a,n);return 0;
}
static int wr(void *opaque,uint32_t a,const void *src,size_t n)
{
    (void)opaque;
    if ((uint64_t)a+n>sizeof mem) return -1;
    memcpy(mem+a,src,n);return 0;
}
static int32_t original(void *unused,Gt6PadOp op,uint64_t a,uint64_t b)
{
    (void)unused;
    switch(op) {
    case GT6_PAD_INIT: return cellPadInit((u32)a);
    case GT6_PAD_END: return cellPadEnd();
    case GT6_PAD_DATA: return cellPadGetData((u32)a,(CellPadData*)(uintptr_t)b);
    case GT6_PAD_INFO: return cellPadGetInfo((CellPadInfo2*)(uintptr_t)a);
    case GT6_PAD_INFO2: return cellPadGetInfo2((CellPadInfo2*)(uintptr_t)a);
    case GT6_PAD_PERIPH_INFO: return cellPadPeriphGetInfo((CellPadPeriphInfo*)(uintptr_t)a);
    case GT6_PAD_CAPABILITY: return cellPadGetCapabilityInfo((u32)a,(CellPadCapabilityInfo*)(uintptr_t)b);
    case GT6_PAD_SETTING: return cellPadSetPortSetting((u32)a,(u32)b);
    case GT6_PAD_PRESS: return cellPadSetPressMode((u32)a,(u32)b);
    case GT6_PAD_SENSOR: return cellPadSetSensorMode((u32)a,(u32)b);
    case GT6_PAD_CLEAR: return cellPadClearBuf((u32)a);
    case GT6_PAD_ACT: return cellPadSetActDirect((u32)a,(CellPadActParam*)(uintptr_t)b);
    default: return GT6_PAD_INVALID;
    }
}

int main(void)
{
    Gt6PadLdd p;
    gt6_pad_init(&p,0,rd,wr,original);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_REGISTER,0,0,0x4000)==GT6_PAD_NOT_OPENED);
    /* Simulate already-opened original cellPad. No physical joystick. */
    s_pad_initialized=1;s_max_connect=7;
    assert(gt6_pad_call(&p,GT6_PAD_LDD_REGISTER,0,0,0x4000)==4);
    assert(gt6_pad_call(&p,GT6_PAD_INFO2,0x3000,0,0)==0);
    assert(vm_read32(0x3000+offsetof(CellPadInfo2,device_type)+4*4)==CELL_PAD_DEV_TYPE_LDD);
    assert(vm_read32(0x3000+4)>=2);
    assert(vm_read32(0x3000+offsetof(CellPadInfo2,port_status))&CELL_PAD_STATUS_CONNECTED);
    vm_write32(0x1000,8);
    vm_write16(0x1000+4+2*2,0x1234);
    vm_write16(0x1000+4+2*6,0xab);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_INSERT,4,0x1000,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,4,0x2000,0)==0);
    assert(!memcmp(mem+0x1000,mem+0x2000,132));
    assert(gt6_pad_call(&p,GT6_PAD_DATA,4,0x2000,0)==0 && vm_read32(0x2000)==0);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,0,0x2000,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_UNREGISTER,4,0,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_INFO2,0x3000,0,0)==0);
    assert(!(vm_read32(0x3000+offsetof(CellPadInfo2,port_status)+4*4)&CELL_PAD_STATUS_CONNECTED));
    puts("PASS: DLL LDD overlay with the original GT6 cellPad implementation, no 0083");
}
