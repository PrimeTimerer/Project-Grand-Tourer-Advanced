#include <assert.h>
#include <stdint.h>
#include <stdio.h>
/* Compile separately against the real upstream source after patch 0091. */
#ifndef GT6_PAD_SOURCE
#error "Define GT6_PAD_SOURCE to the patched upstream cellPad.c path."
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
int main(void){
    assert(cellPadLddRegisterController()==(s32)CELL_PAD_ERROR_NOT_OPENED);
    /* Set the initialized pad state without opening any physical hardware. */
    s_pad_initialized=1; s_max_connect=7;
    const s32 port=cellPadLddRegisterController();
    assert(port==4);
    assert(cellPadLddGetPortNo(port)==port);
    const u32 in=0x1000, out=0x1100, info=0x1200;
    vm_write32(in,8);
    vm_write16(in+4+2*2,0x1234);
    vm_write16(in+4+2*6,0x00ab);
    assert(cellPadLddDataInsert(port,(CellPadData*)(uintptr_t)in)==0);
    assert(cellPadGetData(port,(CellPadData*)(uintptr_t)out)==0);
    assert(vm_read32(out)==8 && vm_read16(out+4+2*2)==0x1234 && vm_read16(out+4+2*6)==0xab);
    assert(cellPadGetData(port,(CellPadData*)(uintptr_t)out)==0 && vm_read32(out)==0);
    assert(cellPadGetInfo2((CellPadInfo2*)(uintptr_t)info)==0);
    assert(vm_read32(info+offsetof(CellPadInfo2,device_type)+4*port)==CELL_PAD_DEV_TYPE_LDD);
    assert(vm_read32(info+offsetof(CellPadInfo2,port_status)+4*port)&CELL_PAD_STATUS_CONNECTED);
    assert(cellPadLddUnregisterController(port)==0);
    assert(cellPadLddGetPortNo(port)==(s32)CELL_PAD_ERROR_INVALID_PARAMETER);
    assert(cellPadGetInfo2((CellPadInfo2*)(uintptr_t)info)==0);
    assert(!(vm_read32(info+offsetof(CellPadInfo2,port_status)+4*port)&CELL_PAD_STATUS_CONNECTED));
    assert(cellPadLddRegisterController()==port);
    assert(cellPadGetData(port,(CellPadData*)(uintptr_t)out)==0 && vm_read32(out)==0);
    puts("PASS direct upstream logical-device smoke: register, guest report, info, drain, unregister, reuse");
}
