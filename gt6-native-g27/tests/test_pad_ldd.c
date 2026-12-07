/* SPDX-License-Identifier: MIT */
#include "../pad_ldd.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { DATA=0x100, OUT=0x200, INFO=0x400, SCRATCH=0x800 };
typedef struct {
    uint8_t vm[4096];
    unsigned calls[GT6_PAD_BASE_COUNT];
    unsigned max,host_mask,changes,opened,fail_write;
} Fixture;
static void put32(uint8_t *p,uint32_t v)
{
    p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;
}
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
}
static int rd(void *opaque,uint32_t ea,void *dst,size_t size)
{
    Fixture *f=opaque;
    if ((uint64_t)ea+size>sizeof f->vm) return -1;
    memcpy(dst,f->vm+ea,size);return 0;
}
static int wr(void *opaque,uint32_t ea,const void *src,size_t size)
{
    Fixture *f=opaque;
    if ((uint64_t)ea+size>sizeof f->vm || f->fail_write) return -1;
    memcpy(f->vm+ea,src,size);return 0;
}
static int32_t original(void *opaque,Gt6PadOp op,uint64_t a,uint64_t b)
{
    Fixture *f=opaque;
    assert(op<GT6_PAD_BASE_COUNT);
    ++f->calls[op];
    if (op==GT6_PAD_INIT) { f->opened=1;f->max=(unsigned)a;return 0; }
    if (!f->opened) return GT6_PAD_NOT_OPENED;
    if (op==GT6_PAD_END) { f->opened=0;return 0; }
    if (op==GT6_PAD_INFO || op==GT6_PAD_INFO2 || op==GT6_PAD_PERIPH_INFO) {
        unsigned size=op==GT6_PAD_INFO ? 0x287 : op==GT6_PAD_INFO2 ? 124 : 180;
        assert(a+size<=sizeof f->vm);
        uint8_t *p=f->vm+a;
        memset(p,0,size);
        put32(p,f->max);
        unsigned count=0;
        for (unsigned port=0;port<f->max;port++) {
            unsigned on=!!(f->host_mask&(1u<<port));
            unsigned change=(f->changes&(1u<<port))?2:0;
            count+=on;
            if (op==GT6_PAD_INFO) {
                p[0x208+port]=on|change;
                if (on) {p[12+2*port]=5;p[13+2*port]=0x4c;}
            } else {
                put32(p+12+port*4,on|change);
                put32(p+68+port*4,on?0x1f:0);
            }
        }
        put32(p+4,count);
        f->changes=0;
        return 0;
    }
    if (op==GT6_PAD_DATA) {
        assert(b+132<=sizeof f->vm);
        memset(f->vm+b,0,132);
        put32(f->vm+b,8);
        f->vm[b+5]=0x5a;
        return 0;
    }
    return 0;
}
int main(void)
{
    Fixture f={0};
    Gt6PadLdd p;
    gt6_pad_init(&p,&f,rd,wr,original);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_REGISTER,0,0,SCRATCH)==GT6_PAD_NOT_OPENED);
    /* Init may have already executed before the DLL registered its services. */
    f.opened=1;f.max=7;f.host_mask=3;f.changes=2;
    memset(f.vm+SCRATCH,0xa5,124);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_REGISTER,0,0,SCRATCH)==4);
    for (unsigned i=0;i<124;i++) assert(f.vm[SCRATCH+i]==0xa5);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_PORT,4,0,0)==4);
    assert(gt6_pad_call(&p,GT6_PAD_INFO2,INFO,0,0)==0);
    assert(get32(f.vm+INFO+4)==3);
    assert(get32(f.vm+INFO+12+16)==3);
    assert(get32(f.vm+INFO+12+4)==3); /* host assignment change preserved */
    assert(get32(f.vm+INFO+68+16)==7);
    assert(get32(f.vm+INFO+96+16)==5);
    assert(get32(f.vm+INFO+68)==31); /* ordinary pad capabilities intact */
    assert(gt6_pad_call(&p,GT6_PAD_INFO2,INFO,0,0)==0);
    assert(get32(f.vm+INFO+12+16)==1);
    put32(f.vm+DATA,8);
    f.vm[DATA+16]=0x12;f.vm[DATA+17]=0x34;
    assert(gt6_pad_call(&p,GT6_PAD_LDD_INSERT,4,DATA,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,4,UINT32_MAX,0)==GT6_PAD_INVALID);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,4,OUT,0)==0);
    assert(!memcmp(f.vm+DATA,f.vm+OUT,132));
    assert(f.calls[GT6_PAD_DATA]==0);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,4,OUT,0)==0 && get32(f.vm+OUT)==0);
    /* Regression: liblgff inserts len=0 with button[1]=0x74 (header nibble 7, 4*2=8 words). */
    memset(f.vm+DATA,0,132);
    put32(f.vm+DATA,0);
    f.vm[DATA+6]=0x00;f.vm[DATA+7]=0x74;
    f.vm[DATA+8]=0x00;f.vm[DATA+9]=0x10;
    f.vm[DATA+10]=0x00;f.vm[DATA+11]=0x40;
    assert(gt6_pad_call(&p,GT6_PAD_LDD_INSERT,4,DATA,0)==0);
    memset(f.vm+OUT,0,132);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,4,OUT,0)==0);
    assert(get32(f.vm+OUT)==8);
    assert(f.vm[OUT+6]==0x00 && f.vm[OUT+7]==0x74);
    assert(f.vm[OUT+9]==0x10 && f.vm[OUT+11]==0x40);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,4,OUT,0)==0 && get32(f.vm+OUT)==0);
    put32(f.vm+DATA,8);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,0,OUT,0)==0);
    assert(f.vm[OUT+5]==0x5a && f.calls[GT6_PAD_DATA]==1);
    assert(gt6_pad_call(&p,GT6_PAD_SETTING,4,2,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_SENSOR,4,1,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_PERIPH_INFO,INFO,0,0)==0);
    assert(get32(f.vm+INFO+40+16)==6 && get32(f.vm+INFO+96+16)==5);
    assert(gt6_pad_call(&p,GT6_PAD_INFO,INFO,0,0)==0);
    assert(f.vm[INFO+0x208+4]==1 && get32(f.vm+INFO+4)==3);
    assert(gt6_pad_call(&p,GT6_PAD_CAPABILITY,4,OUT,0)==0 && get32(f.vm+OUT)==7);
    assert(gt6_pad_call(&p,GT6_PAD_ACT,4,OUT,0)==0 && f.calls[GT6_PAD_ACT]==0);
    assert(gt6_pad_call(&p,GT6_PAD_ACT,0,OUT,0)==0 && f.calls[GT6_PAD_ACT]==1);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_INSERT,4,DATA,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_CLEAR,4,0,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,4,OUT,0)==0 && get32(f.vm+OUT)==0);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_UNREGISTER,4,0,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_PORT,4,0,0)==GT6_PAD_INVALID);
    assert(gt6_pad_call(&p,GT6_PAD_PERIPH_INFO,INFO,0,0)==0);
    assert(get32(f.vm+INFO+12+16)==2 && get32(f.vm+INFO+4)==2);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_REGISTER,0,0,SCRATCH)==4);
    assert(gt6_pad_call(&p,GT6_PAD_DATA,4,OUT,0)==0 && get32(f.vm+OUT)==0);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_REGISTER,0,0,SCRATCH)==5);
    assert(gt6_pad_active(&p)==2);
    assert(gt6_pad_call(&p,GT6_PAD_END,0,0,0)==0 && gt6_pad_active(&p)==0);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_PORT,4,0,0)==GT6_PAD_NOT_OPENED);
    assert(gt6_pad_call(&p,GT6_PAD_INIT,7,0,0)==0);
    assert(gt6_pad_call(&p,GT6_PAD_LDD_REGISTER,0,0,SCRATCH)==4);
    puts("PASS: native logical-pad service path; input, all info formats, host pass-through, lifecycle");
}
