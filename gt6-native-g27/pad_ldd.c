/* SPDX-License-Identifier: MIT */
#include "pad_ldd.h"
#include <string.h>

enum {
    CAP_LDD=1|2|4, DEVICE_LDD=5, STATUS_CONNECTED=1, STATUS_CHANGED=2,
    INFO_STATUS=12, INFO_SETTING=40, INFO_CAP=68, INFO_TYPE=96,
    PERIPH_CLASS=124, PERIPH_PROFILE=152,
    INFO1_VENDOR=0x0c, INFO1_PRODUCT=0x10a, INFO1_STATUS=0x208,
    INFO1_BYTES=INFO1_STATUS+GT6_PAD_PORTS, PERIPH_BYTES=180
};
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static void put32(uint8_t *p,uint32_t v)
{
    p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);
    p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;
}

void gt6_pad_init(Gt6PadLdd *pad,void *opaque,Gt6UsbGuestRead read,
                 Gt6UsbGuestWrite write,Gt6PadOriginal original)
{
    memset(pad,0,sizeof *pad);
    pad->opaque=opaque;pad->read=read;pad->write=write;pad->original=original;
    pad->last_register=GT6_PAD_NOT_OPENED;
}

unsigned gt6_pad_active(const Gt6PadLdd *pad)
{
    unsigned count=0;
    for (unsigned p=0;p<GT6_PAD_PORTS;p++) count+=!!pad->ports[p].used;
    return count;
}

static int32_t register_ldd(Gt6PadLdd *pad,uint32_t scratch)
{
    uint8_t previous[GT6_PAD_INFO2_BYTES],info[GT6_PAD_INFO2_BYTES];
    if (!scratch) return GT6_PAD_FATAL;
    if (pad->read(pad->opaque,scratch,previous,sizeof previous))
        return GT6_PAD_INVALID;
    int32_t status=pad->original(pad->opaque,GT6_PAD_INFO2,scratch,0);
    int read_status=0;
    if (status==GT6_PAD_OK)
        read_status=pad->read(pad->opaque,scratch,info,sizeof info);
    const int restore_status=pad->write(pad->opaque,scratch,previous,sizeof previous);
    if (read_status || restore_status) return GT6_PAD_INVALID;
    if (status==GT6_PAD_NOT_OPENED) {
        pad->session_known=1;pad->session_open=0;
    }
    if (status!=GT6_PAD_OK) return status;
    pad->session_known=pad->session_open=1;
    const unsigned max=get32(info);
    if (!max || max>GT6_PAD_PORTS) return GT6_PAD_INVALID;
    int chosen=-1;
    for (unsigned p=0;p<max;p++) {
        const unsigned host=get32(info+INFO_STATUS+4*p);
        if (host&STATUS_CHANGED) pad->pending_host_changes|=(uint8_t)(1u<<p);
        if (p>=4 && chosen<0 && !pad->ports[p].used && !(host&STATUS_CONNECTED))
            chosen=(int)p;
    }
    for (int p=(int)max-1;chosen<0 && p>=1;p--)
        if (!pad->ports[p].used &&
            !(get32(info+INFO_STATUS+4*p)&STATUS_CONNECTED)) chosen=p;
    if (chosen<0) return GT6_PAD_TOO_MANY;
    Gt6PadLogical *slot=&pad->ports[chosen];
    memset(slot,0,sizeof *slot);
    slot->used=slot->changed=1;
    pad->registrations++;
    return chosen;
}

static int32_t merge_info(Gt6PadLdd *pad,Gt6PadOp op,uint64_t a,uint64_t b)
{
    int32_t result=pad->original(pad->opaque,op,a,b);
    if (result!=GT6_PAD_OK) return result;
    unsigned needs_merge=pad->pending_host_changes;
    for (unsigned p=0;p<GT6_PAD_PORTS;p++)
        needs_merge|=pad->ports[p].used|pad->ports[p].changed;
    if (!needs_merge) return result;
    if (!a || a>UINT32_MAX) return GT6_PAD_INVALID;
    uint8_t info[INFO1_BYTES];
    const unsigned size=op==GT6_PAD_INFO ? INFO1_BYTES :
                        op==GT6_PAD_INFO2 ? GT6_PAD_INFO2_BYTES : PERIPH_BYTES;
    if (pad->read(pad->opaque,(uint32_t)a,info,size)) return GT6_PAD_INVALID;
    const unsigned max=get32(info);
    if (!max || max>GT6_PAD_PORTS) return GT6_PAD_INVALID;
    unsigned connected=0;
    for (unsigned p=0;p<max;p++) {
        Gt6PadLogical *ld=&pad->ports[p];
        const unsigned status_offset=op==GT6_PAD_INFO ? INFO1_STATUS+p : INFO_STATUS+4*p;
        uint32_t port_status=op==GT6_PAD_INFO ? info[status_offset] : get32(info+status_offset);
        if (ld->used) {
            port_status|=STATUS_CONNECTED;
            if (op==GT6_PAD_INFO) {
                info[INFO1_VENDOR+2*p]=info[INFO1_VENDOR+2*p+1]=0;
                info[INFO1_PRODUCT+2*p]=info[INFO1_PRODUCT+2*p+1]=0;
            } else {
                put32(info+INFO_SETTING+4*p,ld->setting);
                put32(info+INFO_CAP+4*p,CAP_LDD);
                put32(info+INFO_TYPE+4*p,DEVICE_LDD);
                if (op==GT6_PAD_PERIPH_INFO) {
                    put32(info+PERIPH_CLASS+4*p,0);
                    put32(info+PERIPH_PROFILE+4*p,0);
                }
            }
        }
        if (ld->changed || (pad->pending_host_changes&(1u<<p))) port_status|=STATUS_CHANGED;
        if (op==GT6_PAD_INFO) info[status_offset]=(uint8_t)port_status;
        else put32(info+status_offset,port_status);
        connected+=!!(port_status&STATUS_CONNECTED);
    }
    put32(info+4,connected);
    if (pad->write(pad->opaque,(uint32_t)a,info,size)) return GT6_PAD_INVALID;
    for (unsigned p=0;p<max;p++) pad->ports[p].changed=0;
    pad->pending_host_changes=0;
    pad->info_calls++;
    return result;
}

int32_t gt6_pad_call(Gt6PadLdd *pad,Gt6PadOp op,uint64_t a,uint64_t b,
                     uint32_t scratch)
{
    if (!pad || !pad->original || !pad->read || !pad->write ||
        (unsigned)op>=GT6_PAD_OP_COUNT) return GT6_PAD_INVALID;
    if (op==GT6_PAD_LDD_REGISTER) {
        pad->register_attempts++;
        pad->last_register=register_ldd(pad,scratch);
        return pad->last_register;
    }
    if (op==GT6_PAD_INIT || op==GT6_PAD_END) {
        int32_t result=pad->original(pad->opaque,op,a,b);
        if (result==GT6_PAD_OK) {
            memset(pad->ports,0,sizeof pad->ports);
            pad->pending_host_changes=0;
            pad->session_known=1;
            pad->session_open=op==GT6_PAD_INIT;
        }
        return result;
    }
    if (op==GT6_PAD_INFO || op==GT6_PAD_INFO2 || op==GT6_PAD_PERIPH_INFO)
        return merge_info(pad,op,a,b);

    Gt6PadLogical *ld=a<GT6_PAD_PORTS ? &pad->ports[a] : NULL;
    if (op>=GT6_PAD_LDD_REGISTER) {
        if (pad->session_known && !pad->session_open) return GT6_PAD_NOT_OPENED;
        if (!ld) return GT6_PAD_INVALID;
        if (!ld->used) return op==GT6_PAD_LDD_PORT ? GT6_PAD_INVALID : GT6_PAD_NO_DEVICE;
        if (op==GT6_PAD_LDD_PORT) return (int32_t)a;
        if (op==GT6_PAD_LDD_UNREGISTER) {
            memset(ld,0,sizeof *ld);
            ld->changed=1;
            pad->unregistrations++;
            return GT6_PAD_OK;
        }
        uint8_t report[GT6_PAD_DATA_BYTES];
        if (!b || b>UINT32_MAX ||
            pad->read(pad->opaque,(uint32_t)b,report,sizeof report) ||
            get32(report)>64) return GT6_PAD_INVALID;
        memcpy(ld->report,report,sizeof report);
        uint32_t eff_len=get32(report);
        if (eff_len==0) {
            const uint16_t hdr=(uint16_t)(((uint16_t)report[6]<<8)|report[7]);
            if (((hdr>>4)&0xFu)==7u) {
                uint32_t words=(uint32_t)((hdr&0x0Fu)*2u);
                if (words==0 || words>64u) words=8u;
                eff_len=words;
                put32(ld->report,eff_len);
            }
        }
        ld->fresh=eff_len!=0;
        pad->inserts++;
        return GT6_PAD_OK;
    }
    if (!ld || !ld->used) return pad->original(pad->opaque,op,a,b);
    switch (op) {
    case GT6_PAD_DATA: {
        uint8_t report[GT6_PAD_DATA_BYTES];
        memcpy(report,ld->report,sizeof report);
        if (!ld->fresh) put32(report,0);
        if (!b || b>UINT32_MAX || pad->write(pad->opaque,(uint32_t)b,report,sizeof report))
            return GT6_PAD_INVALID;
        ld->fresh=0;
        pad->reads++;
        return GT6_PAD_OK;
    }
    case GT6_PAD_CAPABILITY: {
        uint8_t caps[64*4]={0};
        put32(caps,CAP_LDD);
        return !b || b>UINT32_MAX || pad->write(pad->opaque,(uint32_t)b,caps,sizeof caps) ?
               GT6_PAD_INVALID : GT6_PAD_OK;
    }
    case GT6_PAD_SETTING:
        ld->setting=(uint32_t)b;return GT6_PAD_OK;
    case GT6_PAD_PRESS:
    case GT6_PAD_SENSOR: {
        const unsigned mask=op==GT6_PAD_PRESS ? 2u : 4u;
        if (b) ld->setting|=mask;
        else ld->setting&=~mask;
        return GT6_PAD_OK;
    }
    case GT6_PAD_CLEAR:
        ld->fresh=0;return GT6_PAD_OK;
    case GT6_PAD_ACT: {
        /* Native effects come from the game's USB driver, never pad rumble. */
        uint8_t param[8];
        return !b || b>UINT32_MAX ||
               pad->read(pad->opaque,(uint32_t)b,param,sizeof param) ?
               GT6_PAD_INVALID : GT6_PAD_OK;
    }
    default:
        return pad->original(pad->opaque,op,a,b);
    }
}
