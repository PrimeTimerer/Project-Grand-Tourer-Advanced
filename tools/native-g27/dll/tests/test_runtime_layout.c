/* Targeted regression for the relocated GT6 HLE layout. The optional PE input
 * is the user's own old game build; the fixture never executes it. */
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

static const uint8_t *mapped;
static size_t mapped_size;

static int same_bytes(const uint8_t *a,const uint8_t *b,uint32_t count)
{ return memcmp(a,b,count)==0; }
static uint16_t read16(const uint8_t *p)
{ return (uint16_t)p[0] | ((uint16_t)p[1]<<8); }
static uint32_t read32(const uint8_t *p)
{ return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24); }
static int table_is_readable(const void *p,uintptr_t bytes)
{
    return (uintptr_t)p>=(uintptr_t)mapped &&
        (uintptr_t)p-(uintptr_t)mapped<=mapped_size &&
        bytes<=mapped_size-((uintptr_t)p-(uintptr_t)mapped);
}
#include "../gt6_runtime_layout.h"

static void put32(uint8_t *p,uint32_t value)
{ memcpy(p,&value,4); }
static void put_rel(uint8_t *oper,uint8_t *target)
{ put32(oper,(uint32_t)(target-(oper+4))); }

static void test_relocated(void)
{
    mapped_size=0x500000;
    uint8_t *base=calloc(1,mapped_size);
    assert(base);
    mapped=base;
    memcpy(base,"MZ",2);
    put32(base+0x3c,0x80);
    memcpy(base+0x80,"PE\0\0",4);
    put32(base+0x84,0x28664);
    base[0x94]=0xf0;
    base[0x98]=0x0b; base[0x99]=2;
    put32(base+0x98+56,(uint32_t)mapped_size);
    uint8_t *sec=base+0x80+24+0xf0;
    memcpy(sec,".text",5);
    put32(sec+8,0x2000);put32(sec+12,0x2000);
    put32(sec+36,0x60000020);
    sec+=40;
    memcpy(sec,".data",5);
    put32(sec+8,0x4e0000);put32(sec+12,0x10000);
    put32(sec+36,0xc0000040);
    uint8_t *reg=base+0x2100,*ppu=base+0x2600,*lv2=base+0x3000;
    uint8_t *count=base+0x12000,*ctx=base+0x12010,*funcs=base+0x18000;
    uint8_t *keys=base+0x230000,*handlers=base+0x340000;
    memcpy(reg,register_bytes,sizeof register_bytes);
    put_rel(reg+2,count);put_rel(reg+21,ctx);
    put_rel(reg+35,base+0x11000);put_rel(reg+57,count);
    memcpy(ppu,ppu_entry,sizeof ppu_entry);
    memcpy(ppu+0x52,ppu_lookup,sizeof ppu_lookup);
    put_rel(ppu+0x52+15,funcs);put_rel(ppu+0x52+22,keys);
    memcpy(lv2+0x23,lv2_dispatch,sizeof lv2_dispatch);
    put_rel(lv2+0x23+33,handlers);
    Gt6RuntimeLayout layout={0};
    assert(resolve_runtime_layout(base,&layout));
    assert(layout.register_ctx==reg && layout.ppu_guest_call==ppu);
    assert(layout.ctx_count==count && layout.ctx_table==ctx);
    assert(layout.ppu_functions==funcs && layout.ppu_keys==keys && layout.lv2_handlers==handlers);
    /* Changed link offsets are accepted while incompatible or ambiguous
     * code and out-of-section data pointers are refused. */
    put_rel(reg+57,count+4);
    memset(&layout,0,sizeof layout);
    assert(!resolve_runtime_layout(base,&layout));
    put_rel(reg+57,count);
    put_rel(ppu+0x52+15,base+0x400);
    memset(&layout,0,sizeof layout);
    assert(!resolve_runtime_layout(base,&layout));
    put_rel(ppu+0x52+15,funcs);
    memcpy(base+0x3300,register_bytes,sizeof register_bytes);
    memset(&layout,0,sizeof layout);
    assert(!resolve_runtime_layout(base,&layout));
    free(base);
}

static void test_pe(const char *path, const uint32_t expected[7])
{
    FILE *f=fopen(path,"rb");
    assert(f);
    uint8_t hdr[4096];
    assert(fread(hdr,1,sizeof hdr,f)==sizeof hdr);
    uint32_t nt=read32(hdr+0x3c);
    mapped_size=read32(hdr+nt+24+56);
    uint8_t *image=mmap(NULL,mapped_size,PROT_READ|PROT_WRITE,
                        MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(image!=MAP_FAILED);
    mapped=image;
    memcpy(image,hdr,sizeof hdr);
    uint32_t count=read16(hdr+nt+6);
    uint32_t pos=nt+24+read16(hdr+nt+20);
    for (uint32_t n=0;n<count;n++) {
        const uint8_t *sec=hdr+pos+40*n;
        if (memcmp(sec,".text",5)!=0) continue;
        uint32_t rva=read32(sec+12),raw_size=read32(sec+16);
        assert((uint64_t)rva+raw_size<=mapped_size);
        assert(fseek(f,read32(sec+20),SEEK_SET)==0);
        assert(fread(image+rva,1,raw_size,f)==raw_size);
    }
    fclose(f);
    Gt6RuntimeLayout layout={0};
    assert(resolve_runtime_layout(image,&layout));
    const uint8_t *resolved[]={layout.register_ctx,layout.ppu_guest_call,
        layout.ctx_count,layout.ctx_table,layout.ppu_functions,layout.ppu_keys,
        layout.lv2_handlers};
    for (unsigned i=0;i<7;i++) assert((uint32_t)(resolved[i]-image)==expected[i]);
    munmap(image,mapped_size);
    printf("PASS: resolved all seven audited locations from %s\n",path);
}

int main(int argc,char **argv)
{
    test_relocated();
    puts("PASS: relocation-independent layout and invalid/ambiguous layout rejection");
    static const uint32_t old[]={0x60770,0x80a6930,0x1341ebb4,0x1341ebc0,
                                 0x12c153e0,0x12e153e0,0x182b8410};
    static const uint32_t latest[]={0x27e4230,0x74dd380,0x134fbcc4,0x134fbcd0,
                                    0x12cf24d0,0x12ef24d0,0x19462e00};
    if (argc>=2) test_pe(argv[1],old);
    if (argc>=3) test_pe(argv[2],latest);
    return 0;
}
