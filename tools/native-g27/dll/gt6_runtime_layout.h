/* SPDX-License-Identifier: MIT
 * GT6's Win64 HLE adapter only uses the three audited ps3recomp routines.
 * The linker can move them without changing their calling conventions.
 * Match their instruction layouts, then resolve their own data references.
 */
#ifndef GT6_RUNTIME_LAYOUT_H
#define GT6_RUNTIME_LAYOUT_H

typedef struct Gt6RuntimeLayout {
    const uint8_t *text;
    uint32_t text_size;
    const uint8_t *data;
    uint32_t data_size;
    const uint8_t *rdata;
    uint32_t rdata_size;
    const uint8_t *register_ctx;
    const uint8_t *ppu_guest_call;
    const uint8_t *ctx_count;
    const uint8_t *ctx_table;
    const uint8_t *ppu_functions;
    const uint8_t *ppu_keys;
    const uint8_t *lv2_handlers;
} Gt6RuntimeLayout;

static int within_region(const uint8_t *start, uint32_t size,
                         const void *address, uintptr_t bytes)
{
    const uintptr_t begin=(uintptr_t)start, at=(uintptr_t)address;
    return at>=begin && at-begin<=size && bytes<=size-(at-begin);
}

static int runtime_sections(const uint8_t *base, Gt6RuntimeLayout *layout)
{
    if (!base || !table_is_readable(base, 0x1000) ||
        read16(base)!=0x5a4d) return 0;
    const uint32_t nt=read32(base+0x3c);
    if (nt<0x40 || nt>0x800 ||
        read32(base+nt)!=0x4550 || read16(base+nt+4)!=0x8664 ||
        read16(base+nt+24)!=0x20b) return 0;
    const uint32_t sections=read16(base+nt+6);
    const uint32_t optional=read16(base+nt+20);
    const uint32_t image=read32(base+nt+24+56);
    const uint32_t headers=nt+24+optional;
    if (!image || optional<112 || !sections || sections>32 ||
        headers+sections*40>0x1000) return 0;
    for (uint32_t n=0; n<sections; ++n) {
        const uint8_t *s=base+headers+n*40;
        const uint32_t len=read32(s+8), rva=read32(s+12);
        const uint32_t flags=read32(s+36);
        if (!len || rva>=image || len>image-rva) continue;
        if (same_bytes(s,(const uint8_t*)".text\0\0\0",8) &&
            (flags&0x60000000u)==0x60000000u) {
            layout->text=base+rva; layout->text_size=len;
        } else if (same_bytes(s,(const uint8_t*)".data\0\0\0",8) &&
                   (flags&0xc0000000u)==0xc0000000u) {
            layout->data=base+rva; layout->data_size=len;
        } else if (same_bytes(s,(const uint8_t*)".rdata\0",8) &&
                   (flags&0x40000000u)==0x40000000u) {
            layout->rdata=base+rva; layout->rdata_size=len;
        }
    }
    return layout->text && layout->data &&
        table_is_readable(layout->text,layout->text_size);
}

/* Byte values and displacements were checked against the user's
 * 20261126-0229 Win64 game executable. Only link-relative operands are
 * allowed to change. An ambiguous or changed instruction layout is rejected. */
static const uint8_t register_bytes[]={
    0x8b,0x05,0,0,0,0,0x48,0x3d,0xff,0,0,0,0x77,0x2f,0x4c,0x8d,0x0c,0x40,
    0x4c,0x8d,0x15,0,0,0,0,0x43,0x89,0x0c,0xca,0x48,0x85,0xd2,
    0x48,0x8d,0x0d,0,0,0,0,0x48,0x0f,0x45,0xca,0x4f,0x89,0x44,0xca,0x08,
    0x4b,0x89,0x4c,0xca,0x10,0xff,0xc0,0x89,0x05,0,0,0,0,0xc3
};
static const uint8_t ppu_entry[]={
    0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,
    0x48,0x81,0xec,0xb8,0x04,0,0,0x48,0x8b,0x05
};
static const uint8_t ppu_lookup[]={
    0x69,0xd6,0xb1,0x79,0x03,0,0x41,0xb8,0,0,0x04,0,
    0x4c,0x8d,0x15,0,0,0,0,0x48,0x8d,0x0d,0,0,0,0,
    0x48,0x89,0x5c,0x24,0x58,0x81,0xe2,0xff,0xff,0x03,0,
    0x49,0x8b,0x3c,0xd2,0x48,0x85,0xff,0x74,0x10,0x39,0x34,0x91
};
static const uint8_t lv2_dispatch[]={
    0x48,0x8b,0x71,0x58,0x31,0xc0,0x81,0xfe,0xff,0x03,0,0,
    0x77,0x55,0x48,0x89,0xcf,0x41,0x89,0xf4,0x41,0x81,0xe4,0xff,0x03,0,0,
    0x44,0x89,0xe1,0x48,0x8d,0x15,0,0,0,0,0x48,0x8b,0x14,0xca,
    0x48,0x85,0xd2
};

static int matches_register(const uint8_t *p)
{
    return same_bytes(p,register_bytes,2) &&
           same_bytes(p+6,register_bytes+6,15) &&
           same_bytes(p+25,register_bytes+25,10) &&
           same_bytes(p+39,register_bytes+39,18) &&
           p[61]==register_bytes[61];
}

static int matches_ppu(const uint8_t *p)
{
    const uint8_t *lookup=p+0x52;
    return same_bytes(p,ppu_entry,sizeof ppu_entry) &&
           same_bytes(lookup,ppu_lookup,15) &&
           same_bytes(lookup+19,ppu_lookup+19,3) &&
           same_bytes(lookup+26,ppu_lookup+26,sizeof ppu_lookup-26);
}

static int matches_lv2(const uint8_t *p)
{
    return same_bytes(p,lv2_dispatch,33) &&
           same_bytes(p+37,lv2_dispatch+37,sizeof lv2_dispatch-37);
}

static const uint8_t *relative_target(const uint8_t *operand)
{
    return (const uint8_t *)((uintptr_t)(operand+4)+(int32_t)read32(operand));
}

static int runtime_data(const Gt6RuntimeLayout *layout,
                        const void *address, uintptr_t bytes)
{
    return within_region(layout->data,layout->data_size,address,bytes) &&
           table_is_readable(address,bytes);
}

static int resolve_runtime_layout(const uint8_t *base, Gt6RuntimeLayout *layout)
{
    if (!runtime_sections(base,layout)) return 0;
    const uint8_t *lv2=0;
    /* Functions in the audited Win64 clang-cl build begin at 16-byte
     * boundaries. The LV2 comparison starts at entry + 0x23. */
    for (uint32_t off=0; off+0x90<layout->text_size; off+=16) {
        const uint8_t *p=layout->text+off;
        if (matches_register(p)) {
            if (layout->register_ctx) return 0;
            layout->register_ctx=p;
        }
        if (matches_ppu(p)) {
            if (layout->ppu_guest_call) return 0;
            layout->ppu_guest_call=p;
        }
        if (matches_lv2(p+0x23)) {
            if (lv2) return 0;
            lv2=p+0x23;
        }
    }
    if (!layout->register_ctx || !layout->ppu_guest_call || !lv2) return 0;
    const uint8_t *reg=layout->register_ctx;
    const uint8_t *lookup=layout->ppu_guest_call+0x52;
    layout->ctx_count=relative_target(reg+2);
    layout->ctx_table=relative_target(reg+21);
    if (relative_target(reg+57)!=layout->ctx_count) return 0;
    layout->ppu_functions=relative_target(lookup+15);
    layout->ppu_keys=relative_target(lookup+22);
    layout->lv2_handlers=relative_target(lv2+33);
    return runtime_data(layout,layout->ctx_count,4) &&
        runtime_data(layout,layout->ctx_table,256u*24u) &&
        runtime_data(layout,layout->ppu_functions,0x40000u*8u) &&
        runtime_data(layout,layout->ppu_keys,0x40000u*4u) &&
        runtime_data(layout,layout->lv2_handlers,1024u*8u);
}
#endif
