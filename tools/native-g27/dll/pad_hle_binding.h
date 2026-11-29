/* SPDX-License-Identifier: MIT
 * Match only the original cellPad service records in the pinned ps3recomp
 * runtime's documented ps3_nid_table representation. The game still owns
 * and executes its ordinary controller services. Only the guest logical
 * devices are supplied by our USB peripheral adapter.
 */
#ifndef GT6_PAD_HLE_BINDING_H
#define GT6_PAD_HLE_BINDING_H
#include "../pad_ldd.h"

/* Names and NIDs are the actual generated ps3recomp legacy table records,
 * not the stale NID comments in its cellPad.h. */
#define GT6_PAD_REAL_SERVICES(X) \
    X(INIT,0x1cf98800u,cellPadInit) \
    X(END,0x4d9b75d5u,cellPadEnd) \
    X(DATA,0x8b72cda1u,cellPadGetData) \
    X(INFO,0x3aaad464u,cellPadGetInfo) \
    X(INFO2,0xa703a51du,cellPadGetInfo2) \
    X(PERIPH_INFO,0x4cc9b68du,cellPadPeriphGetInfo) \
    X(CAPABILITY,0xdbf4c59cu,cellPadGetCapabilityInfo) \
    X(SETTING,0x578e3c98u,cellPadSetPortSetting) \
    X(PRESS,0xf83f8182u,cellPadSetPressMode) \
    X(SENSOR,0xbe5be3bau,cellPadSetSensorMode) \
    X(CLEAR,0x0d5f2c14u,cellPadClearBuf) \
    X(ACT,0xf65544eeu,cellPadSetActDirect)

#define GT6_PAD_LOGICAL_SERVICES(X) \
    X(LDD_REGISTER,0x20a97ba2u,cellPadLddRegisterController) \
    X(LDD_UNREGISTER,0xe442faa8u,cellPadLddUnregisterController) \
    X(LDD_INSERT,0xbafd6409u,cellPadLddDataInsert) \
    X(LDD_PORT,0x8b8231e5u,cellPadLddGetPortNo)

typedef struct {
    uint32_t nid;
    const char *name;
} Gt6PadService;
#define PAD_SERVICE(id,nid,name) {nid,#name},
static const Gt6PadService pad_services[GT6_PAD_OP_COUNT]={
    GT6_PAD_REAL_SERVICES(PAD_SERVICE)
    GT6_PAD_LOGICAL_SERVICES(PAD_SERVICE)
};
#undef PAD_SERVICE

typedef int32_t (WIN_ABI *Gt6PadRealFn)(uint64_t,uint64_t);

typedef struct {
    uint32_t nid,padding;
    const char *name;
    Gt6PadRealFn handler;
} Gt6PadRuntimeEntry;
_Static_assert(sizeof(Gt6PadRuntimeEntry)==24,"ps3_nid_entry ABI");

/* gen_hle_nids.py emits the original cellPad.c definitions in this order.
 * This exact pad-service block was regenerated from the pinned ps3recomp
 * plus the upstream GT6 input patches. The unrelated registry entries are
 * neither inspected nor exposed. */
static const struct { uint32_t nid; const char *name; int op; } pad_block[]={
    {0x1cf98800u,"cellPadInit",GT6_PAD_INIT},
    {0x4d9b75d5u,"cellPadEnd",GT6_PAD_END},
    {0xcbf99eeau,"cellPad_poll",-1},
    {0x8b72cda1u,"cellPadGetData",GT6_PAD_DATA},
    {0x3aaad464u,"cellPadGetInfo",GT6_PAD_INFO},
    {0xa703a51du,"cellPadGetInfo2",GT6_PAD_INFO2},
    {0x4cc9b68du,"cellPadPeriphGetInfo",GT6_PAD_PERIPH_INFO},
    {0x578e3c98u,"cellPadSetPortSetting",GT6_PAD_SETTING},
    {0x0e2dfaadu,"cellPadInfoPressMode",-1},
    {0xf83f8182u,"cellPadSetPressMode",GT6_PAD_PRESS},
    {0x78200559u,"cellPadInfoSensorMode",-1},
    {0xbe5be3bau,"cellPadSetSensorMode",GT6_PAD_SENSOR},
    {0xdbf4c59cu,"cellPadGetCapabilityInfo",GT6_PAD_CAPABILITY},
    {0xf65544eeu,"cellPadSetActDirect",GT6_PAD_ACT},
    {0x0d5f2c14u,"cellPadClearBuf",GT6_PAD_CLEAR}
};

static int pad_service_block(const Gt6RuntimeLayout *layout,
                             const Gt6PadRuntimeEntry *entries,
                             Gt6PadRealFn found[GT6_PAD_BASE_COUNT])
{
    const unsigned count=sizeof pad_block/sizeof pad_block[0];
    if (!runtime_data(layout,entries,count*sizeof *entries)) return 0;
    memset(found,0,GT6_PAD_BASE_COUNT*sizeof *found);
    for (unsigned i=0;i<count;i++) {
        const Gt6PadRuntimeEntry *entry=&entries[i];
        const char *name=pad_block[i].name;
        size_t length=0;
        while (name[length]) length++;
        if (entry->nid!=pad_block[i].nid ||
            !within_region(layout->rdata,layout->rdata_size,entry->name,length+1) ||
            !table_is_readable(entry->name,length+1) ||
            !same_bytes((const uint8_t*)entry->name,(const uint8_t*)name,(uint32_t)length+1) ||
            !within_region(layout->text,layout->text_size,(const void*)entry->handler,1))
            return 0;
        if (pad_block[i].op>=0) found[pad_block[i].op]=entry->handler;
    }
    return 1;
}

/* Validate the game's existing generated cellPad service block. Only the
 * fixed pad API above is bound; no arbitrary runtime handler lookup API. */
static int bind_original_pad_services(const Gt6RuntimeLayout *layout,
                                      Gt6PadRealFn found[GT6_PAD_BASE_COUNT])
{
    const uintptr_t block_bytes=sizeof pad_block/sizeof pad_block[0]*
                                sizeof(Gt6PadRuntimeEntry);
    if (!layout->rdata || !layout->data || layout->data_size<block_bytes) return 0;
    const uintptr_t end=(uintptr_t)layout->data+layout->data_size;
    uintptr_t cursor=(uintptr_t)layout->data;
    unsigned matches=0;
    while (cursor<end) {
        gt6_mbi info;
        if (VirtualQuery((const void*)cursor,&info,sizeof info)!=sizeof info) return 0;
        const uintptr_t next=(uintptr_t)info.base_address+info.region_size;
        if (next<=cursor) return 0;
        const uintptr_t limit=next<end ? next : end;
        if (info.state==MEM_COMMIT && !(info.protect&PAGE_GUARD) &&
            (info.protect&0xffu)!=PAGE_NOACCESS) {
            for (uintptr_t at=(cursor+7u)&~(uintptr_t)7u;
                 at<=limit && limit-at>=sizeof(Gt6PadRuntimeEntry);at+=8) {
                const Gt6PadRuntimeEntry *candidate=(const Gt6PadRuntimeEntry*)at;
                if (candidate->nid!=pad_block[0].nid) continue;
                Gt6PadRealFn records[GT6_PAD_BASE_COUNT];
                if (!pad_service_block(layout,candidate,records)) continue;
                if (++matches!=1) return 0;
                memcpy(found,records,sizeof records);
            }
        }
        cursor=next;
    }
    return matches==1;
}
#endif
