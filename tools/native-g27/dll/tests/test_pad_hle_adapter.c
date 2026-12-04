/* SPDX-License-Identifier: MIT
 * Exercise the actual DLL pad service registration with a generated-service
 * fixture, original host callbacks and a mock guest buffer. No game runs.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../win_minimal.h"
#define MEM_COMMIT 0x1000u
#define PAGE_GUARD 0x100u
#define PAGE_NOACCESS 1u

static _Alignas(8) uint8_t data_section[4096];
static uint8_t names[1024],guest[65536];
static int in_range(const void *base,size_t size,const void *p,size_t bytes)
{
    const uintptr_t start=(uintptr_t)base,at=(uintptr_t)p;
    return at>=start && at-start<=size && bytes<=size-(at-start);
}
static int table_is_readable(const void *p,uintptr_t n)
{
    return in_range(data_section,sizeof data_section,p,n) ||
           in_range(names,sizeof names,p,n);
}
static int same_bytes(const uint8_t *a,const uint8_t *b,uint32_t n)
{ return !memcmp(a,b,n); }
static uint16_t read16(const uint8_t *p)
{ return (uint16_t)p[0]|(uint16_t)p[1]<<8; }
static uint32_t read32(const uint8_t *p)
{ return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
WIN_ABI uintptr_t VirtualQuery(const void *p,gt6_mbi *out,uintptr_t n)
{
    if (n!=sizeof *out) return 0;
    memset(out,0,sizeof *out);
    if (in_range(data_section,sizeof data_section,p,1)) {
        out->base_address=data_section;out->region_size=sizeof data_section;
    } else if (in_range(names,sizeof names,p,1)) {
        out->base_address=names;out->region_size=sizeof names;
    } else return 0;
    out->state=MEM_COMMIT;out->protect=4;
    return sizeof *out;
}
#include "../gt6_runtime_layout.h"
#include "../pad_hle_binding.h"
#include "../wincompat/windows.h"

static Gt6RuntimeLayout s_layout;
static uint32_t g_hle_guest_descriptor_page;
static unsigned work_pages;
static uint32_t allocate_usb_guest_descriptors(void *ctx)
{
    assert(ctx);
    work_pages++;
    return 0x4000u;
}
static int locked;
WIN_ABI BOOL InitializeCriticalSectionEx(CRITICAL_SECTION *p,DWORD a,DWORD b)
{ (void)p;(void)a;(void)b;locked=0;return 1; }
WIN_ABI void EnterCriticalSection(CRITICAL_SECTION *p)
{ (void)p;assert(!locked);locked=1; }
WIN_ABI void LeaveCriticalSection(CRITICAL_SECTION *p)
{ (void)p;assert(locked);locked=0; }
static int native_guest_read(void *unused,uint32_t a,void *p,size_t n)
{
    (void)unused;
    if ((uint64_t)a+n>sizeof guest) return -1;
    memcpy(p,guest+a,n);return 0;
}
static int native_guest_write(void *unused,uint32_t a,const void *p,size_t n)
{
    (void)unused;
    if ((uint64_t)a+n>sizeof guest) return -1;
    memcpy(guest+a,p,n);return 0;
}
typedef struct { char text[512];size_t used; } report_buf;
static void append_text(report_buf *b,const char *s)
{ size_t n=strlen(s);assert(b->used+n<sizeof b->text);memcpy(b->text+b->used,s,n+1);b->used+=n; }
static void append_dec(report_buf *b,uint32_t v)
{ char s[32];snprintf(s,sizeof s,"%u",v);append_text(b,s); }
static void append_hex(report_buf *b,uintptr_t v,uint32_t n)
{ char s[32];snprintf(s,sizeof s,"0x%0*lx",(int)n,(unsigned long)v);append_text(b,s); }
typedef void (WIN_ABI *CtxFn)(void *);
static CtxFn wrappers[GT6_PAD_OP_COUNT];
static unsigned registered;
static WIN_ABI void capture(uint32_t nid,const char *name,CtxFn fn)
{
    assert(registered<GT6_PAD_OP_COUNT);
    assert(nid==pad_services[registered].nid &&
           !strcmp(name,pad_services[registered].name));
    wrappers[registered++]=fn;
}
static void (WIN_ABI *s_hle_register)(uint32_t,const char*,CtxFn)=capture;
#include "../pad_hle_adapter.c"

static void be32(uint8_t *p,uint32_t v)
{ p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v; }
static unsigned from_be32(const uint8_t *p)
{ return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3]; }
static unsigned orig_calls[GT6_PAD_BASE_COUNT];
static int32_t mock(Gt6PadOp op,uint64_t a,uint64_t b)
{
    assert(locked);
    orig_calls[op]++;
    if (op==GT6_PAD_INFO2) {
        memset(guest+a,0,124);
        be32(guest+a,7);be32(guest+a+4,1);be32(guest+a+12,1);
    }
    if (op==GT6_PAD_DATA) {
        assert(a==0);
        memset(guest+b,0,132);be32(guest+b,8);guest[b+8]=0x99;
    }
    return 0;
}
#define MOCK(id,nid,name) static int32_t WIN_ABI mock_##id(uint64_t a,uint64_t b) {return mock(GT6_PAD_##id,a,b);}
GT6_PAD_REAL_SERVICES(MOCK)
#undef MOCK
static Gt6PadRealFn originals[GT6_PAD_BASE_COUNT]={
#define MOCK_PTR(id,nid,name) mock_##id,
GT6_PAD_REAL_SERVICES(MOCK_PTR)
#undef MOCK_PTR
};
static int32_t WIN_ABI helper(uint64_t a,uint64_t b) { (void)a;(void)b;return 0; }
static int32_t invoke(Gt6PadOp op,uint64_t a,uint64_t b)
{
    uint64_t gpr[32]={0};
    gpr[3]=a;gpr[4]=b;
    wrappers[op](gpr);
    return (int32_t)gpr[3];
}
int main(void)
{
    const unsigned count=sizeof pad_block/sizeof pad_block[0];
    Gt6PadRuntimeEntry *block=(Gt6PadRuntimeEntry*)(void*)(data_section+0x100);
    uintptr_t low=(uintptr_t)helper,high=low;
    size_t at=0;
    for (unsigned i=0;i<count;i++) {
        block[i].nid=pad_block[i].nid;
        block[i].name=(const char*)names+at;
        strcpy((char*)names+at,pad_block[i].name);
        at+=strlen(pad_block[i].name)+1;
        block[i].handler=pad_block[i].op<0 ? helper : originals[pad_block[i].op];
        uintptr_t addr=(uintptr_t)block[i].handler;
        if (addr<low) low=addr;
        if (addr>high) high=addr;
    }
    s_layout.data=data_section;s_layout.data_size=sizeof data_section;
    s_layout.rdata=names;s_layout.rdata_size=sizeof names;
    s_layout.text=(const uint8_t*)low;s_layout.text_size=(uint32_t)(high-low+1);
    Gt6PadRealFn bound[GT6_PAD_BASE_COUNT];
    assert(bind_original_pad_services(&s_layout,bound));
    for (unsigned i=0;i<GT6_PAD_BASE_COUNT;i++) assert(bound[i]==originals[i]);
    const char *saved=block[4].name;
    block[4].name=block[3].name;
    assert(!bind_original_pad_services(&s_layout,bound));
    block[4].name=saved;
    memcpy(data_section+0x500,block,count*sizeof *block);
    assert(!bind_original_pad_services(&s_layout,bound));
    memset(data_section+0x500,0,count*sizeof *block);
    assert(prepare_pad_services());
    register_pad_services();
    assert(registered==GT6_PAD_OP_COUNT);
    assert(invoke(GT6_PAD_LDD_REGISTER,0,0)==4);
    assert(work_pages==1); /* logical registration precedes USB Init */
    assert(invoke(GT6_PAD_LDD_PORT,4,0)==4);
    be32(guest+0x1000,8);guest[0x1000+8]=0x42;
    assert(invoke(GT6_PAD_LDD_INSERT,4,0x1000)==0);
    assert(invoke(GT6_PAD_DATA,4,0x2000)==0);
    assert(!memcmp(guest+0x1000,guest+0x2000,132));
    assert(invoke(GT6_PAD_DATA,0,0x2000)==0 && guest[0x2000+8]==0x99);
    assert(orig_calls[GT6_PAD_DATA]==1);
    assert(invoke(GT6_PAD_INFO2,0x3000,0)==0);
    assert(from_be32(guest+0x3000+96+4*4)==5 && from_be32(guest+0x3000+4)==2);
    report_buf r={0};
    append_pad_ldd_report(&r);
    assert(strstr(r.text,"register_ok=1") && strstr(r.text,"data_insert=1"));
    assert(invoke(GT6_PAD_LDD_UNREGISTER,4,0)==0);
    assert(invoke(GT6_PAD_END,0,0)==0);
    puts("PASS: production DLL pad binding and all 16 registered context callbacks; originals preserved");
}
