/* Generate smoothmesh_cases.inc with native_smoothmesh_hook.py --fixture.
 * Compile this TU with gt6_native_smoothmesh.c and pdi_leaf_callbacks.c.
 * Run without arguments for differential testing, or --bench lifted|native. */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
int g_spu_ls_watch_n;
uint8_t g_spu_stack_reset_hint[1024];
spu_context* trace_ctx;
uint64_t trace_hash;
unsigned trace_calls;
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}
static volatile unsigned continuation158;
static volatile unsigned continuation0be38;
static void jobmod_9039b3cc346b_e0030_spu_func_00011D10(spu_context* ctx)
{
    (void)ctx;
    ++continuation158;
}
static void jobmod_9039b3cc346b_e0030_spu_func_0000C158(spu_context* ctx)
{
    (void)ctx;
    ++continuation0be38;
}
#define installed_11D10 jobmod_9039b3cc346b_e0030_spu_func_00011D10
#define installed_0C158 jobmod_9039b3cc346b_e0030_spu_func_0000C158
#include "smoothmesh_cases.inc"
#undef installed_0C158
#undef installed_11D10

int gt6_native_smoothmesh_11590(spu_context*);
int gt6_native_smoothmesh_11698(spu_context*);
int gt6_native_smoothmesh_0BE38(spu_context*);
int gt6_native_smoothmesh_14480(spu_context*);
int gt6_native_smoothmesh_0C250(spu_context*);
int gt6_native_smoothmesh_11B30(spu_context*);
static spu_context state, a, b;
static unsigned trial, rng=0x91233u, accepted[2], rejected[2];
static int disabled, inject;
#define VERIFY(x) do {if(!(x)){fprintf(stderr,"FAIL trial=%u line=%d %s\n",trial,__LINE__,#x);exit(1);}}while(0)
static unsigned rnd(void) { rng^=rng<<13; rng^=rng>>17; rng^=rng<<5; return rng; }
static void copy_state(spu_context* dst)
{
    memcpy(dst,&state,sizeof(*dst));
    dst->ls=dst->ls_store;
}
static void configure(int rz, int watch)
{
    _mm_setcsr(rz ? SPU_MXCSR_RZFZ : 0x1f80u);
    spu__rz_mark(rz);
    g_spu_ls_rdiag=g_spu_ls_wdiag=watch;
    g_spu_ls_watch_n=g_spu_ls_probe=g_spu_smc_watch=g_spu_wws_probe=0;
    trace_hash=trace_calls=0;
    g_spu_direct=1;
}
static const uint32_t edge[]={
    0,0x80000000u,1,0x80000001u,0x007fffffu,0x807fffffu,0x00800000u,0x80800000u,
    0x3f800000u,0xbf800000u,0x7f7fffffu,0xff7fffffu,0x7f800000u,0xff800000u,
    0x7fc00000u,0xffc00000u,0x7fffffffu,0xffffffffu,0x7f7ffffeu,0xff7ffffeu,
    0x7f000000u,0xff000000u,0x00800001u,0x80800001u,0x6f1fa123u,0x0f123456u
};
static void vec(uint32_t addr,unsigned kind)
{
    for(unsigned i=0;i<4;++i) {
        uint32_t u=rnd();
        if(kind==1) u=edge[u%(sizeof edge/sizeof *edge)];
        else if(kind==2) u=i&1?0xbf800000u:0x3f800000u;
        else if(kind!=3) u=(u&0x807fffffu)|((119+u%12)<<23);
        u=SPU_BSWAP32(u);
        memcpy(state.ls+(addr&0x3fff0u)+4*i,&u,4);
    }
}
static void make(int q,uint32_t n,uint32_t s,unsigned kind)
{
    state.pc=q?0x11698:0x11590;state.host_depth=trial&1;state.steps=1;
    state.status=SPU_STATUS_RUNNING;state.int_enable=(trial&2)?1:0;
    state.event_status=0; state.event_mask=0xFFu; state.irq_frame=NULL;
    memset(state.resident_code_pages,0,sizeof state.resident_code_pages);
    for (unsigned r=0;r<128;++r) for(unsigned i=0;i<4;++i)state.gpr[r]._u32[i]=rnd();
    const uint32_t start=kind==5?0x3ff00u:0x1000+(kind==6?(rnd()&15):0);
    state.gpr[0]._u32[0]=q?0x109e0:0xf8e8;
    state.gpr[3]._u32[0]=start;state.gpr[4]._u32[0]=s;state.gpr[5]._u32[0]=n;
    for(unsigned i=0;i<4;++i) {
        uint32_t src=0x25000+((rnd()&0x1ffu)<<4)+i*0x3000u;
        if(kind==4) src=0x24000;
        if(kind==6)src+=rnd()&15;
        if(kind==7 && !i)src=start;
        if(kind==8 && !i)src=start-16;
        if(kind==9 && !i)src=0x3fff0;
        state.gpr[6]._u32[i]=src;
        for(unsigned k=16;k<s;k+=16)vec(src+k,kind==10&&k==s-16?1:kind);
    }
    for(unsigned j=0;j<n+3;++j)vec(start+j*s,kind==10&&j>=n/2?1:kind);
    if (kind==11) {
        const uint32_t p=(start+16)>>SPU_CODE_PAGE_SHIFT;
        state.resident_code_pages[p>>6]=UINT64_C(1)<<(p&63);
    }
    if(kind==12){state.int_enable=1;state.event_status=1;state.event_mask=1;}
    if(kind==13)state.host_depth=0;
}
static void original(spu_context* ctx,int q)
{
    if(q)jobmod_9039b3cc346b_e0030_spu_func_00011698(ctx);
    else jobmod_9039b3cc346b_e0030_spu_func_00011590(ctx);
}
static int try_native(spu_context* ctx,int q)
{
    return q?gt6_native_smoothmesh_11698(ctx):gt6_native_smoothmesh_11590(ctx);
}
static void returned(spu_context* ctx) { SPU_RET(ctx); }
static void verify(int q,unsigned n,unsigned s,unsigned kind)
{
    make(q,n,s,kind);
    const int rz=kind!=14,watch=kind==15;
    const int eligible=!disabled && n && s>=32 && (kind<=4||kind==6||kind==10||kind==13);
    copy_state(&a);copy_state(&b);
    configure(rz,watch); trace_ctx=&a;SPU__TRAMP(&a)=NULL;
    original(&a,q);
    void (*tr)(spu_context*)=SPU__TRAMP(&a);
    const unsigned csr=_mm_getcsr() & ~63u;
    const uint64_t expected_hash=trace_hash;
    const unsigned expected_calls=trace_calls;
    configure(rz,watch); trace_ctx=&b;SPU__TRAMP(&b)=NULL;
    int used=try_native(&b,q);
    if (used) {
        VERIFY(eligible || (kind==5 && (uint64_t)0x3ff00+(n+2)*s+16<=SPU_LS_SIZE));
        returned(&b);accepted[q]++;
    } else {
        VERIFY(!eligible);
        b.ls=state.ls;VERIFY(!memcmp(&b,&state,sizeof b));b.ls=b.ls_store;
        original(&b,q);rejected[q]++;
    }
    if(inject && used)b.ls[0]^=1;
    VERIFY(!memcmp(a.ls,b.ls,SPU_LS_SIZE));
    for(unsigned i=0;i<128;++i)if(memcmp(&a.gpr[i],&b.gpr[i],16)) {
        fprintf(stderr,"pc=%x n=%u s=%u kind=%u r%u %08x/%08x\n",state.pc,n,s,kind,i,a.gpr[i]._u32[0],b.gpr[i]._u32[0]);
        VERIFY(0);
    }
    VERIFY(a.pc==b.pc && (kind==12 || b.pc==state.gpr[0]._u32[0]));
    VERIFY(tr==SPU__TRAMP(&b) && (kind==12 || tr==(b.host_depth?NULL:spu_indirect_branch)));
    VERIFY(csr==(_mm_getcsr()&~63u) && csr==(rz?SPU_MXCSR_RZFZ:0x1f80u));
    VERIFY(trace_hash==expected_hash && trace_calls==expected_calls);
    a.ls=b.ls=NULL;
    VERIFY(!memcmp(&a,&b,sizeof a));
}

static void refuse(int q)
{
    copy_state(&b);
    const unsigned csr=_mm_getcsr();
    VERIFY(!try_native(&b,q));
    b.ls=state.ls;
    VERIFY(!memcmp(&b,&state,sizeof b) && csr==_mm_getcsr());
}
static void guards(int q)
{
    static const unsigned pcs[]={0x11590,0x115c0,0x11628,0x11690,0x11698,0x116c0,0x11738,0x11750,0x117a8};
    configure(1,0); make(q,16,64,0);
    for (unsigned i=q?4:0; i<(q?9:4); ++i) {
        const unsigned slot=(pcs[i]>>2)&1023;
        g_spu_stack_reset_hint[slot]=1; refuse(q); g_spu_stack_reset_hint[slot]=0;
    }
    g_spu_direct=0; refuse(q); g_spu_direct=1;
    state.steps=0; refuse(q); state.steps=1;
    state.int_enable=1; state.event_status=1; state.event_mask=1; refuse(q);
    state.event_status=0; state.irq_frame=(void*)&state; refuse(q);
    state.irq_frame=NULL; state.int_enable=0;
    g_spu_ls_rdiag=1; refuse(q); g_spu_ls_rdiag=0;
    g_spu_ls_wdiag=1; refuse(q); g_spu_ls_wdiag=0;
    _mm_setcsr(0x1f80u); refuse(q); configure(1,0);
    state.gpr[6]._u32[2]=0xfffffff0u; refuse(q);
    make(q,16,64,0);
    state.gpr[3]._u32[0]=0xfffffff0u; refuse(q);
    state.gpr[3]._u32[0]=0x40000u-18*64; refuse(q);
    state.gpr[3]._u32[0]=0x1000;
    state.gpr[5]._u32[0]=65537; refuse(q);
    state.gpr[5]._u32[0]=1;
    const unsigned invalid[]={0,15,33,4112,0xfffffff0u};
    for (unsigned i=0;i<sizeof invalid/sizeof *invalid;++i) {
        state.gpr[4]._u32[0]=invalid[i]; refuse(q);
    }
}

/* Set up the unchanged prologues. For normal inputs use cyclic swizzles
 * and packed output, then vary every selector and matrix bit in stress runs. */
static void stream_make(int affine, unsigned n, unsigned s, unsigned kind)
{
    state.pc=affine?0x114c0:0x11010;
    state.host_depth=trial&1; state.steps=1; state.status=SPU_STATUS_RUNNING;
    state.int_enable=(trial&2)!=0; state.event_mask=1; state.event_status=2;
    state.irq_frame=NULL;
    memset(state.resident_code_pages,0,sizeof state.resident_code_pages);
    u128* r=state.gpr;
    for (unsigned j=0;j<128;++j) for(int k=0;k<4;++k) r[j]._u32[k]=rnd();
    const unsigned base=0x2000, table=0x20000;
    r[0]._u32[0]=affine?(trial&1?0xf938:0x10a38):0x109f4;
    r[3]._u32[0]=base;
    r[4]._u32[0]=affine?base+n*s:table;
    r[5]._u32[0]=affine?rnd()%s:s;
    if(affine) {
        r[7]._u32[0]=table; r[8]._u32[0]=s;
        if(!kind)for(unsigned k=0;k<4;k++)r[6]._u32[k]=0x10111213u+0x04040404u*k;
    } else r[6]._u32[0]=n;
    for(unsigned j=0;j<n+3;++j)vec(base+j*s,kind);
    for(unsigned j=0;j<20;++j)vec(table+j*16,kind);
    const unsigned ls[]={0x164f0,0x162d0,0x164c0,0x164e0,0x164b0,0x16380,0x16360};
    const unsigned sels[][4]={
        {0,0,16,16},{0,16,0,16},{4,8,0,12},{8,0,4,12},{0,22,12,2},{0x3ff00000,0xffc00,0x3ff,0},{16,4,8,12}};
    for(unsigned j=0;j<7;++j) {
        if(kind==3 || kind==1) {vec(ls[j],3);continue;}
        for(unsigned k=0;k<4;k++) {
            unsigned x=sels[j][k];
            if(j!=4 && j!=5)x=x*0x01010101u+0x00010203u;
            x=SPU_BSWAP32(x);
            memcpy(state.ls+ls[j]+4*k,&x,4);
        }
    }
}
static unsigned stream_native[2],stream_fallback[2],armed[2],pending[2];
static void stream_original(spu_context* c,int q)
{
    if(q) jobmod_9039b3cc346b_e0030_spu_func_000114C0(c);
    else jobmod_9039b3cc346b_e0030_spu_func_00011010(c);
}
static void stream_installed(spu_context* c,int q)
{
    if(q) installed_114C0(c);
    else installed_11010(c);
}
static int stream_try(spu_context* c,int q)
{
    return q?gt6_native_smoothmesh_11548(c):gt6_native_smoothmesh_11298(c);
}
static void stream_run(int q,unsigned n,unsigned s,unsigned kind,unsigned guard)
{
    const unsigned pc=q?0x11548:0x11298, slot=(pc>>2)&1023;
    configure(1,0);
    stream_make(q,n,s,kind);
    trace_ctx=&state;
    g_spu_stack_reset_hint[slot]=1;
    SPU__TRAMP(&state)=NULL;
    stream_original(&state,q);
    g_spu_stack_reset_hint[slot]=0;
    VERIFY(state.pc==pc && SPU__TRAMP(&state));
    SPU__TRAMP(&state)=NULL;
    u128* r=state.gpr;
    switch(guard) {
    case 1: state.int_enable=1; state.event_status=1; break;
    case 2: state.irq_frame=(void*)&state; break;
    case 3: state.steps=0; break;
    case 4: r[q?25:44]._u32[0]+=16; break;
    case 5: r[q?25:7]._u32[0]++; break;
    case 6: r[q?19:44]._u32[0]=0xfffffff0u; break;
    case 7: {
        unsigned p=0x2000>>SPU_CODE_PAGE_SHIFT;
        state.resident_code_pages[p>>6]=UINT64_C(1)<<(p&63);break;
    }
    case 8: g_spu_stack_reset_hint[slot]=1; break;
    case 9: r[q?19:44]._u32[0]+=2*s; break;
    }
    copy_state(&a);copy_state(&b);
    for(int which=0;which<2;++which) {
        spu_context* c=which?&b:&a;
        configure(guard!=10,guard==11);
        if(guard==12)g_spu_direct=0;
        trace_ctx=c; SPU__TRAMP(c)=NULL;
        int used=which && stream_try(c,q);
        if(which) {
            const int eligible=!guard && !disabled && (!q||n>=2);
            if(used!=eligible)fprintf(stderr,"pc=%x n=%u s=%u guard=%u used=%d\n",pc,n,s,guard,used);
            VERIFY(used==eligible);
            if(used) {++stream_native[q];armed[q]+=c->int_enable!=0;}
            else {
                ++stream_fallback[q];pending[q]+=guard==1;
                c->ls=state.ls; VERIFY(!memcmp(c,&state,sizeof state));c->ls=c->ls_store;
            }
        }
        if(used)returned(c);
        else if(q)jobmod_9039b3cc346b_e0030_spu_func_00011548(c);
        else jobmod_9039b3cc346b_e0030_spu_func_00011298(c);
        VERIFY(c->pc==state.gpr[0]._u32[0]);
        VERIFY(SPU__TRAMP(c)==(state.host_depth?NULL:spu_indirect_branch));
        VERIFY((_mm_getcsr()&~63u)==(guard==10?0x1f80u:SPU_MXCSR_RZFZ));
    }
    g_spu_stack_reset_hint[slot]=0;
    if(inject)b.ls[0]^=1;
    VERIFY(!memcmp(a.ls,b.ls,SPU_LS_SIZE));
    for(unsigned j=0;j<128;++j)if(memcmp(a.gpr+j,b.gpr+j,16)){
        fprintf(stderr,"pc=%x n=%u s=%u kind=%u r%u\n",pc,n,s,kind,j);VERIFY(0);
    }
    a.ls=b.ls=NULL;
    VERIFY(!memcmp(&a,&b,sizeof a));
}
static void stream_guards(int q)
{
    const unsigned slot=((q?0x11548:0x11298)>>2)&1023;
    stream_make(q,16,64,0);
    configure(1,0);trace_ctx=&state;
    g_spu_stack_reset_hint[slot]=1;
    stream_original(&state,q);
    g_spu_stack_reset_hint[slot]=0;SPU__TRAMP(&state)=NULL;
    const unsigned count=q?18:6, stride=q?8:5;
    for(int k=0;k<9;++k) {
        copy_state(&b); u128* r=b.gpr;
        switch(k) {
        case 0:r[count]._u32[0]=0;break;
        case 1:r[count]._u32[0]=0xfffffff0u;break;
        case 2:r[stride]._u32[0]=0;break;
        case 3:r[stride]._u32[0]=17;break;
        case 4:r[stride]._u32[0]=4112;break;
        case 5:r[q?25:7]._u32[0]=0x3fff0;break;
        case 6:r[q?27:44]._u32[0]^=2;break;
        case 7:r[q?16:44]._u32[0]^=1;break;
        case 8:r[q?4:7]._u32[0]^=1;break;
        }
        memcpy(&a,&b,sizeof a);
        unsigned csr=_mm_getcsr();
        VERIFY(!stream_try(&b,q) && !memcmp(&a,&b,sizeof b) && _mm_getcsr()==csr);
    }
}
/* Compare the installed call sites, including a real deferred SPU_DIRECT
 * for a pending interrupt. These have different function addresses. */
static void stream_pair(int q,unsigned mode)
{
    stream_make(q,3+rnd()%128,16*(1+rnd()%7),trial%4);
    state.int_enable=1;state.event_status=mode==1?1:2;
    if(mode==2)state.irq_frame=(void*)&state;
    copy_state(&a);copy_state(&b);
    configure(1,0);trace_ctx=&a;SPU__TRAMP(&a)=NULL;
    stream_original(&a,q);
    void (*tra)(spu_context*)=SPU__TRAMP(&a);
    const unsigned csr=_mm_getcsr()&~63u;
    configure(1,0);trace_ctx=&b;SPU__TRAMP(&b)=NULL;
    stream_installed(&b,q);
    VERIFY(csr==(_mm_getcsr()&~63u));
    if(mode==1) {
        VERIFY(a.pc==(q?0x11548u:0x11298u));
        VERIFY(tra==(q?jobmod_9039b3cc346b_e0030_spu_func_00011548:jobmod_9039b3cc346b_e0030_spu_func_00011298));
        VERIFY(SPU__TRAMP(&b)==(q?installed_11548:installed_11298));
    } else VERIFY(tra==SPU__TRAMP(&b) && a.pc==state.gpr[0]._u32[0]);
    SPU__TRAMP(&a)=NULL;SPU__TRAMP(&b)=NULL;
    a.ls=b.ls=NULL;
    VERIFY(!memcmp(&a,&b,sizeof a));
}
static void stream_cases(int q,int full)
{
    stream_guards(q);
    for(trial=0;trial<384;trial++) stream_pair(q,trial%3);
    const unsigned count=full?53248:832;
    for(trial=0;trial<count;trial++) {
        const unsigned s=16*(1+rnd()%8);
        stream_run(q,2+rnd()%64,s,trial%5,0);
        if(!(trial%16))stream_run(q,2+rnd()%32,s,0,1+trial/16%12);
    }
    stream_run(q,1,32,1,0);
    stream_run(q,2,4096,0,0);
    stream_run(q,256,96,0,0);
    VERIFY(pending[q] && (disabled?!stream_native[q]:(armed[q] && stream_native[q]>=count)));
    printf("pc=%x cases=%u accepted=%u fallback=%u armed=%u pending=%u mismatches=0\n",
        q?0x11548:0x11298,stream_native[q]+stream_fallback[q],stream_native[q],stream_fallback[q],armed[q],pending[q]);
}
static void stream_bench(int use)
{
    LARGE_INTEGER hz,t0,t1;
    QueryPerformanceFrequency(&hz);
    const unsigned sizes[]={48,64,96};
    trial=3;
    for (int q=0;q<2;++q) for(unsigned n=16;n<=256;n*=4) for (unsigned z=0;z<3;++z) {
        const unsigned s=sizes[z], iters=(q?4194304:262144)/n;
        configure(1,0); trace_ctx=&state; stream_make(q,n,s,0);
        /* Restore input registers and headers before each in-place call. */
        u128 inputs[9];memcpy(inputs,state.gpr,sizeof inputs);
        static unsigned char headers[256][16];
        for(unsigned j=0;j<n;++j)memcpy(headers[j],state.ls+0x2000+j*s,16);
        if(q)inputs[5]._u32[0]=0;
        for (unsigned rep=0;rep<iters+16;++rep) {
            if(rep==16)QueryPerformanceCounter(&t0);
            memcpy(state.gpr,inputs,sizeof inputs);
            for(unsigned j=0;j<n;++j)memcpy(state.ls+0x2000+j*s,headers[j],16);
            state.pc=q?0x114c0:0x11010;
            if(use)stream_installed(&state,q);
            else stream_original(&state,q);
            VERIFY(state.pc==state.gpr[0]._u32[0]);
        }
        QueryPerformanceCounter(&t1);
        unsigned hash=0;
        for(unsigned j=0;j<n*s;++j)hash=hash*31+state.ls[0x2000+j];
        double ms=(t1.QuadPart-t0.QuadPart)*1000.0/hz.QuadPart;
        printf("pc=%x n=%u s=%u ms=%.6f ns=%.6f hash=%08x\n",q?0x11548:0x11298,n,s,ms,ms*1.e6/(iters*n),hash);
    }
}

static void bench(int use)
{
    LARGE_INTEGER hz,t0,t1;
    QueryPerformanceFrequency(&hz);
    const unsigned sizes[]={48,64,96};
    trial=1;
    for (int q=0;q<2;++q) for(unsigned n=16;n<=256;n*=4) for (unsigned z=0;z<3;++z) {
        const unsigned s=sizes[z], iters=262144/n;
        configure(1,0); trace_ctx=&state; make(q,n,s,0);
        const u128 pointers=state.gpr[6];
        for (unsigned rep=0;rep<iters+16;++rep) {
            if(rep==16)QueryPerformanceCounter(&t0);
            state.gpr[6]=pointers;
            state.pc=q?0x11698:0x11590;
            if(use){ VERIFY(try_native(&state,q)); returned(&state); }
            else original(&state,q);
            VERIFY(state.pc==state.gpr[0]._u32[0]);
        }
        QueryPerformanceCounter(&t1);
        unsigned hash=0;
        for(unsigned j=0;j<n*s;++j)hash=hash*31+state.ls[0x1000+j];
        double ms=(t1.QuadPart-t0.QuadPart)*1000.0/hz.QuadPart;
        printf("pc=%x n=%u s=%u ms=%.6f ns=%.6f hash=%08x\n",q?0x11698:0x11590,n,s,ms,ms*1.e6/(iters*n),hash);
    }
}
/* The measured block is straight-line and register-only. Stop at the
 * real outgoing edge, checking both tail dispatch and parked transfer. */
static void pack_input(unsigned n)
{
    u128* g=state.gpr;
    for (int i=0;i<128;i++) for(int j=0;j<4;j++)
        g[i]._u32[j]=(n%4) ? rnd() : edge[rnd()%(sizeof edge/sizeof *edge)];
    state.steps=100; state.host_depth=n&1; state.pc=0x11c38;
    state.int_enable=n&1; state.event_mask=1; state.event_status=0; state.irq_frame=NULL;
    g[1]._u32[0]&=~15u;
    g[11]=spu_ilh(0x303); g[16]=spu_cwd_pos(4); g[22]=spu_cwd_pos(8);
    g[28]=spu_cwd_pos(12); g[30]=spu_cdd_pos(0); g[41]=spu_cbd_pos(9);
    if ((n&3)==1) for(int i=0;i<16;i++) g[14]._u8[i]=(uint8_t)(n+i);
    if ((n&3)==2) { /* aliased cursors in LS, including the stack */
        g[4]=g[9]=g[21]=g[1];
        g[14]=spu_ilh(0x303);
    }
    state.ls[rnd()&SPU_LS_MASK]^=(uint8_t)rnd();
}
static void pack_cases(int full)
{
    const unsigned count=full?50176u:512u;
    unsigned native=0;
    for(trial=0;trial<count+16;++trial) {
        const unsigned guard=trial<count?0:trial-count+1, slot=(0x11c38>>2)&1023;
        configure(1,0); pack_input(trial);
        if(guard && guard<=6) {
            const int regs[]={11,16,22,28,30,41};
            state.gpr[regs[guard-1]]._u8[rnd()&15]^=1;
        }
        switch(guard) {
        case 7: state.gpr[1]._u32[0]++; break;
        case 8: state.steps=0; break;
        case 9: state.int_enable=state.event_status=1; break;
        case 10: state.irq_frame=(void*)&state; break;
        case 11: g_spu_stack_reset_hint[slot]=1; break;
        case 12: g_spu_direct=0; break;
        case 13: g_spu_ls_rdiag=1; break;
        case 14: g_spu_ls_wdiag=1; break;
        case 15: g_spu_stack_reset_hint[(0x11d10>>2)&1023]=1; break;
        case 16: configure(0,0); break; /* integer only */
        }
        copy_state(&a); copy_state(&b);
        SPU__TRAMP(&a)=NULL;
        const unsigned before=_mm_getcsr()&~63u;
        continuation158=0;
        jobmod_9039b3cc346b_e0030_spu_func_00011C38(&a);
        void (*next)(spu_context*)=SPU__TRAMP(&a);
        const unsigned calls=continuation158;
        VERIFY(a.pc==0x11D10 && calls+(next!=NULL)==1);
        VERIFY((_mm_getcsr()&~63u)==before);
        SPU__TRAMP(&b)=NULL;
        const int ok=gt6_native_smoothmesh_11C38(&b);
        VERIFY(ok==(!disabled && (!guard || guard>=15)));
        if (ok) {
            native++;
            VERIFY(!memcmp(a.gpr,b.gpr,sizeof a.gpr));
        } else {
            VERIFY(!memcmp(state.gpr,b.gpr,sizeof b.gpr) && b.pc==state.pc);
        }
        VERIFY(!memcmp(state.ls,b.ls,SPU_LS_SIZE));
        memcpy(b.gpr,state.gpr,sizeof b.gpr);
        continuation158=0;
        installed_11C38(&b);
        VERIFY(b.pc==a.pc && next==SPU__TRAMP(&b) && calls==continuation158);
        VERIFY(a.steps==b.steps && a.host_depth==b.host_depth && a.irq_frame==b.irq_frame);
        VERIFY(!memcmp(a.gpr,b.gpr,sizeof b.gpr) && !memcmp(a.ls,b.ls,SPU_LS_SIZE));
        VERIFY((_mm_getcsr()&~63u)==before);
        g_spu_stack_reset_hint[slot]=g_spu_stack_reset_hint[(0x11d10>>2)&1023]=0;
    }
    VERIFY(disabled ? !native : native>=count);
    printf("pc=11C38 cases=%u native=%u guard=16 LS=262144 GPR=128 PC=11D10 MXCSR=ok mismatches=0\n",
        count+16,native);
    configure(1,0);
    state.irq_frame=NULL;
}
static void pack_bench(int use)
{
    LARGE_INTEGER hz,t0,t1;
    const unsigned n=8000000;
    configure(1,0); pack_input(3);
    void (*volatile target)(spu_context*)=use?installed_11C38:jobmod_9039b3cc346b_e0030_spu_func_00011C38;
    QueryPerformanceFrequency(&hz);
    for(unsigned pass=0;pass<2;pass++) {
        const unsigned runs=pass?n:4096;
        QueryPerformanceCounter(&t0);
        for(unsigned i=0;i<runs;i++) {
            state.gpr[41]=spu_cbd_pos(9);
            state.gpr[22]=spu_cwd_pos(8);
            target(&state);
        }
        QueryPerformanceCounter(&t1);
    }
    unsigned hash=0;
    for(unsigned i=0;i<128;i++) for(unsigned j=0;j<4;j++) hash=hash*16777619u^state.gpr[i]._u32[j];
    printf("pc=11C38 native=%d calls=%u ns=%.6f hash=%08x\n",use,n,
        (t1.QuadPart-t0.QuadPart)*1e9/((double)hz.QuadPart*n),hash);
}
static void be38_seed(unsigned id, unsigned n, int kind)
{
    state.pc = 0x0BE38u; state.host_depth = id & 1u; state.steps = 1;
    state.status = SPU_STATUS_RUNNING; state.int_enable = (id & 2u) ? 1 : 0;
    state.event_status = 0; state.event_mask = 0xFFu; state.irq_frame = NULL;
    memset(state.resident_code_pages, 0, sizeof state.resident_code_pages);
    for (unsigned r = 0; r < 128u; ++r)
        for (unsigned k = 0; k < 4u; ++k) {
            uint32_t u = rnd();
            if (kind == 1) u = edge[u % (sizeof edge / sizeof *edge)];
            else u = (u & 0x807fffffu) | ((119u + (u % 10u)) << 23);
            state.gpr[r]._u32[k] = u;
        }
    for (unsigned p = 0x20000u; p < 0x33000u; p += 4u) {
        uint32_t u = rnd();
        if (kind == 1) u = edge[u % (sizeof edge / sizeof *edge)];
        else u = (u & 0x807fffffu) | ((119u + (u % 10u)) << 23);
        u = SPU_BSWAP32(u);
        memcpy(state.ls + p, &u, 4);
    }
    state.gpr[32] = spu__x8_st(_mm_setr_epi32(0x00010203, 0x10111213, 0x04050607, 0x14151617));
    state.gpr[38] = spu__x8_st(_mm_setr_epi32(0x08090a0b, 0x18191a1b, 0x0c0d0e0f, 0x1c1d1e1f));
    state.gpr[33] = spu__x8_st(_mm_set1_epi32(0x00010203));
    state.gpr[36] = spu__x8_st(_mm_set1_epi32(0x04050607));
    state.gpr[35] = spu__x8_st(_mm_set1_epi32(0x08090a0b));
    state.gpr[34] = spu__x8_st(_mm_set1_epi32(0x0c0d0e0f));
    if (kind == 2) state.gpr[32]._u32[0] ^= 1u;
    state.gpr[30]._u32[0] = n;
    for (unsigned k = 0; k < 4u; ++k) state.gpr[31]._u32[k] = rnd();
    state.gpr[39]._u32[0] = 0x20000u;
    state.gpr[29]._u32[0] = 0x22000u;
    state.gpr[28]._u32[0] = 0x24000u;
    state.gpr[37]._u32[0] = 0x28000u;
    state.gpr[26]._u32[0] = (kind == 3) ? 0x24000u : (kind == 4) ? 0x16200u : 0x30000u;
    state.gpr[105]._u32[0] = 0x32000u;
    for (unsigned i = 0; i < n && i < 65u; ++i) {
        for (unsigned lane = 0; lane < 4u; ++lane) {
            uint32_t off = (rnd() & 0x3Fu) * 16u;
            if (kind == 5 && i == 1u && lane == 2u) off = 0x30000u - 0x28000u + 0x40u;
            uint32_t be = SPU_BSWAP32(off);
            memcpy(state.ls + 0x20000u + i * 16u + lane * 4u, &be, 4);
        }
    }
    if (kind == 6) {
        const uint32_t pg = 0x30000u >> SPU_CODE_PAGE_SHIFT;
        state.resident_code_pages[pg >> 6] = UINT64_C(1) << (pg & 63);
    }
    if (kind == 7) { state.int_enable = 1; state.event_status = 1; state.event_mask = 1; }
    if (kind == 0 && (id & 1u) == 0u) {
        static const uint8_t accs[60] = {
            78,77,76,75,74,73,72,71,70,69,68,67,66,96,95,94,93,92,91,98,
            65,64,63,62,61,60,59,58,57,56,55,54,53,90,89,88,87,86,85,97,
            52,51,50,49,48,47,46,45,44,43,42,41,40,84,83,82,81,80,79,27
        };
        for (unsigned k = 0; k < 60u; ++k) memset(&state.gpr[accs[k]], 0, 16);
    }
}
static void be38_cases(int full)
{
    const unsigned total = full ? 5000u : 256u;
    unsigned acc = 0, fb = 0;
    for (unsigned id = 0; id < total; ++id) {
        trial = id;
        const unsigned n = (id == total - 1u) ? 65u : (id % 16u) + 1u;
        const int kind = (id < (total * 3u) / 5u) ? 0
                       : (id < (total * 4u) / 5u) ? 1
                       : (int)(2u + (id % 6u));
        be38_seed(id, n, kind);
        const int watch = (kind == 7 && (id & 1u)) ? 1 : 0;
        copy_state(&a); trace_ctx = &a; configure(1, watch); continuation0be38 = 0; g_spu_trampoline_fn = NULL;
        jobmod_9039b3cc346b_e0030_spu_func_0000BE38(&a);
        const unsigned c_a = continuation0be38;
        void (*const tramp_a)(spu_context*) = g_spu_trampoline_fn;
        const uint64_t h_a = trace_hash; const unsigned tc_a = trace_calls;
        const unsigned csr_a = _mm_getcsr() & ~63u;

        copy_state(&b); trace_ctx = &b; configure(1, watch); g_spu_trampoline_fn = NULL;
        const int taken = gt6_native_smoothmesh_0BE38(&b);
        if (taken) ++acc; else ++fb;
        copy_state(&b); trace_ctx = &b; configure(1, watch); continuation0be38 = 0; g_spu_trampoline_fn = NULL;
        installed_0BE38(&b);
        VERIFY(c_a == continuation0be38 && (kind == 7 ? c_a == 0u : c_a == 1u));
        VERIFY(tramp_a == g_spu_trampoline_fn);
        VERIFY(h_a == trace_hash && tc_a == trace_calls && csr_a == (_mm_getcsr() & ~63u));
        VERIFY(a.pc == b.pc);
        VERIFY(!memcmp(a.ls, b.ls, SPU_LS_SIZE));
        if (taken && (state.gpr[0]._u32[0] & 0x3FFFCu) == 0x09B7Cu) {
            VERIFY(!memcmp(&a.gpr[0], &b.gpr[0], 32u));
            VERIFY(!memcmp(&a.gpr[80], &b.gpr[80], 48u * 16u));
            memcpy(&b.gpr[2], &a.gpr[2], 78u * 16u);
        } else {
            VERIFY(!memcmp(a.gpr, b.gpr, sizeof a.gpr));
        }
        a.ls = b.ls = NULL; VERIFY(!memcmp(&a, &b, sizeof a));
        a.ls = a.ls_store; b.ls = b.ls_store;
    }
    VERIFY(disabled ? !acc : (acc > 0u && fb > 0u));
    printf("pc=0be38 cases=%u accepted=%u fallback=%u mismatches=0\n", total, acc, fb);
}
static void be38_bench(int use)
{
    LARGE_INTEGER hz, t0, t1;
    QueryPerformanceFrequency(&hz);
    static const unsigned ns[] = { 1u, 4u, 8u, 12u, 16u, 32u };
    void (*volatile target)(spu_context*) = use ? installed_0BE38 : jobmod_9039b3cc346b_e0030_spu_func_0000BE38;
    for (unsigned k = 0; k < 6u; ++k) {
        be38_seed(42u, ns[k], 0);
        configure(1, 0);
        const unsigned runs = ns[k] >= 16u ? 20000u : 60000u;
        copy_state(&a);
        for (unsigned i = 0; i < 1024u; ++i) { memcpy(a.gpr, state.gpr, sizeof a.gpr); a.pc = 0x0BE38u; target(&a); }
        QueryPerformanceCounter(&t0);
        for (unsigned i = 0; i < runs; ++i) { memcpy(a.gpr, state.gpr, sizeof a.gpr); a.pc = 0x0BE38u; target(&a); }
        QueryPerformanceCounter(&t1);
        printf("pc=0BE38 native=%d N=%2u calls=%u ns=%.2f\n", use, ns[k], runs,
            (t1.QuadPart - t0.QuadPart) * 1e9 / ((double)hz.QuadPart * runs));
    }
}

static const uint8_t k_16a40[48] = {
    0x80,0x80,0x80,0x80, 0x00,0x01,0x10,0x11, 0x04,0x05,0x14,0x15, 0x08,0x09,0x18,0x19,
    0x02,0x03,0x12,0x13, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80,
    0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x0C,0x0D,0x0E,0x0F, 0x10,0x11,0x12,0x13,
};
static void xform_14480_seed(unsigned id, unsigned n, unsigned stride, int kind)
{
    state.pc = 0x14480u; state.host_depth = id & 1u; state.steps = 1;
    state.status = SPU_STATUS_RUNNING; state.int_enable = (id & 2u) ? 1 : 0;
    state.event_status = 0; state.event_mask = 0xFFu; state.irq_frame = NULL;
    memset(state.resident_code_pages, 0, sizeof state.resident_code_pages);
    for (unsigned r = 0; r < 128u; ++r)
        for (unsigned k = 0; k < 4u; ++k) state.gpr[r]._u32[k] = rnd();
    state.gpr[0]._u32[0] = (id & 1u) ? 0x09B7Cu : 0x09B80u;
    memcpy(state.ls + 0x16A40u, k_16a40, sizeof k_16a40);
    if (kind == 4 && (id & 1u)) state.ls[0x16A40u] ^= 1u;

    const uint32_t in_base = 0x20000u + ((id & 3u) ? 0u : (rnd() & 12u));
    const uint32_t mat_base = 0x1E000u;
    const uint32_t out_base = (kind == 3) ? (in_base + 16u) : (kind == 4 && !(id & 1u)) ? 0x16A00u : 0x28000u;
    state.gpr[3]._u32[0] = out_base;
    state.gpr[4]._u32[0] = in_base;
    state.gpr[5]._u32[0] = stride;
    state.gpr[6]._u32[0] = mat_base;
    state.gpr[8]._u32[0] = n;
    for (unsigned k = 0; k < 4u; ++k) {
        uint32_t u = rnd();
        u = (u & 0x807fffffu) | ((120u + (u % 10u)) << 23);
        if (kind == 2 && k == 1u) u = 0x7F800000u;
        state.gpr[7]._u32[k] = u;
    }
    for (unsigned q = 0; q < 4u; ++q) {
        for (unsigned k = 0; k < 4u; ++k) {
            uint32_t u = rnd();
            u = (u & 0x807fffffu) | ((120u + (u % 10u)) << 23);
            if (kind == 2 && q == 2u && k == 0u && (id & 1u)) u = 0x7F800001u;
            uint32_t be = SPU_BSWAP32(u);
            memcpy(state.ls + mat_base + q * 16u + k * 4u, &be, 4);
        }
    }
    static const uint32_t packed_w[4] = { 0xFFFFFFFFu, 0x7F800001u, 0xFF800005u, 0x7F7FFFFFu };
    for (unsigned i = 0; i < n + 3u; ++i) {
        const uint32_t a0 = (in_base + i * stride) & 0x3FFF0u;
        for (unsigned k = 0; k < 4u; ++k) {
            uint32_t u = rnd();
            if (kind == 1 && (i % 3u == 0u)) u = edge[u % (sizeof edge / sizeof *edge)];
            else if (kind == 0 && k == 3u) u = packed_w[(id + i) & 3u];
            else u = (u & 0x807fffffu) | ((120u + (u % 12u)) << 23);
            uint32_t be = SPU_BSWAP32(u);
            memcpy(state.ls + a0 + k * 4u, &be, 4);
        }
    }
    for (unsigned i = 0; i < n + 2u; ++i) {
        const uint32_t o0 = (out_base + i * 16u) & 0x3FFF0u;
        for (unsigned k = 0; k < 4u; ++k) {
            uint32_t be = SPU_BSWAP32(rnd());
            memcpy(state.ls + o0 + k * 4u, &be, 4);
        }
    }
    if (kind == 5) {
        const uint32_t pg = out_base >> SPU_CODE_PAGE_SHIFT;
        state.resident_code_pages[pg >> 6] = UINT64_C(1) << (pg & 63);
    }
    if (kind == 6) { state.int_enable = 1; state.event_status = 1; state.event_mask = 1; }
}
static void xform_14480_cases(int full)
{
    const unsigned total = full ? 5000u : 256u;
    static const unsigned strides[] = { 16u, 32u, 48u, 64u, 0u, 80u };
    unsigned acc = 0, fb = 0;
    for (unsigned id = 0; id < total; ++id) {
        trial = id;
        const unsigned n = (id % 33u) + 1u;
        const unsigned stride = strides[(id / 33u) % 6u];
        const int kind = (id < (total * 3u) / 5u) ? 0
                       : (id < (total * 4u) / 5u) ? 1
                       : (int)(2u + (id % 6u));
        xform_14480_seed(id, n, stride, kind);
        const int watch = (kind == 7) ? 1 : 0;

        copy_state(&a); trace_ctx = &a; configure(1, watch); g_spu_trampoline_fn = NULL;
        jobmod_9039b3cc346b_e0030_spu_func_00014480(&a);
        void (*const tramp_a)(spu_context*) = g_spu_trampoline_fn;
        const uint64_t h_a = trace_hash; const unsigned tc_a = trace_calls;
        const unsigned csr_a = _mm_getcsr() & ~63u;

        copy_state(&b); trace_ctx = &b; configure(1, watch); g_spu_trampoline_fn = NULL;
        const int taken = gt6_native_smoothmesh_14480(&b);
        if (taken) ++acc; else ++fb;
        copy_state(&b); trace_ctx = &b; configure(1, watch); g_spu_trampoline_fn = NULL;
        installed_14480(&b);

        if (kind == 6) {
            VERIFY(tramp_a == jobmod_9039b3cc346b_e0030_spu_func_00014548 && g_spu_trampoline_fn == installed_14548);
        } else {
            VERIFY(tramp_a == g_spu_trampoline_fn);
        }
        VERIFY(h_a == trace_hash && tc_a == trace_calls && csr_a == (_mm_getcsr() & ~63u));
        VERIFY(a.pc == b.pc);
        VERIFY(!memcmp(a.ls, b.ls, SPU_LS_SIZE));
        if (taken && (state.gpr[0]._u32[0] & 0x3FFFCu) == 0x09B7Cu) {
            VERIFY(!memcmp(&a.gpr[0], &b.gpr[0], 32u));
            VERIFY(!memcmp(&a.gpr[80], &b.gpr[80], 48u * 16u));
            memcpy(&b.gpr[2], &a.gpr[2], 78u * 16u);
        } else {
            VERIFY(!memcmp(a.gpr, b.gpr, sizeof a.gpr));
        }
        a.ls = b.ls = NULL; VERIFY(!memcmp(&a, &b, sizeof a));
        a.ls = a.ls_store; b.ls = b.ls_store;
    }
    VERIFY(disabled ? !acc : (acc > 0u && fb > 0u));
    printf("pc=14480 cases=%u accepted=%u fallback=%u mismatches=0\n", total, acc, fb);
}
static void xform_14480_bench(int use)
{
    LARGE_INTEGER hz, t0, t1;
    QueryPerformanceFrequency(&hz);
    static const unsigned ns[] = { 8u, 32u, 64u, 128u, 256u, 512u };
    void (*volatile target)(spu_context*) = use ? installed_14480 : jobmod_9039b3cc346b_e0030_spu_func_00014480;
    for (unsigned k = 0; k < 6u; ++k) {
        xform_14480_seed(42u, ns[k], 32u, 0);
        configure(1, 0);
        const unsigned runs = ns[k] >= 256u ? 10000u : 40000u;
        copy_state(&a);
        for (unsigned i = 0; i < 512u; ++i) { memcpy(a.gpr, state.gpr, sizeof a.gpr); a.pc = 0x14480u; target(&a); }
        QueryPerformanceCounter(&t0);
        for (unsigned i = 0; i < runs; ++i) { memcpy(a.gpr, state.gpr, sizeof a.gpr); a.pc = 0x14480u; target(&a); }
        QueryPerformanceCounter(&t1);
        printf("pc=14480 native=%d N=%3u calls=%u ns=%.2f\n", use, ns[k], runs,
            (t1.QuadPart - t0.QuadPart) * 1e9 / ((double)hz.QuadPart * runs));
    }
}

static const uint8_t k_16260[144] = {
    0xFF,0xFF,0xFF,0xE5, 0xFF,0xFF,0xFF,0xEA, 0xFF,0xFF,0xFF,0xEF, 0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x1A, 0x00,0x00,0x00,0x0F, 0x00,0x00,0x00,0x14, 0x00,0x00,0x00,0x00,
    0xF8,0x00,0x00,0x00, 0x7E,0x00,0x00,0x00, 0x7E,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,
    0x10,0x11,0x12,0x13, 0x14,0x15,0x16,0x17, 0x18,0x19,0x1A,0x1B, 0x1C,0x1D,0x1E,0x1F,
    0x00,0x01,0x02,0x03, 0x14,0x15,0x16,0x17, 0x18,0x19,0x1A,0x1B, 0x0C,0x0D,0x0E,0x0F,
    0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x08,0x09,0x0A,0x0B, 0x1C,0x1D,0x1E,0x1F,
    0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x08,0x09,0x0A,0x0B, 0x0C,0x0D,0x0E,0x0F,
    0x00,0x01,0x02,0x03, 0x00,0x01,0x02,0x03, 0x10,0x11,0x12,0x13, 0x10,0x11,0x12,0x13,
    0x00,0x00,0x00,0x00, 0x01,0x01,0x01,0x01, 0x02,0x02,0x02,0x02, 0x03,0x03,0x03,0x03,
};
static void blend_0c250_seed(unsigned id, unsigned n, unsigned stride, unsigned align, int kind)
{
    state.pc = 0x0C250u; state.host_depth = id & 1u; state.steps = 1;
    state.status = SPU_STATUS_RUNNING; state.int_enable = (id & 2u) ? 1 : 0;
    state.event_status = 0; state.event_mask = 0xFFu; state.irq_frame = NULL;
    memset(state.resident_code_pages, 0, sizeof state.resident_code_pages);
    for (unsigned r = 0; r < 128u; ++r)
        for (unsigned k = 0; k < 4u; ++k) state.gpr[r]._u32[k] = rnd();
    state.gpr[0]._u32[0] = 0x08ED0u;
    memcpy(state.ls + 0x16260u, k_16260, sizeof k_16260);
    if (kind == 4 && (id & 1u)) state.ls[0x16260u] ^= 1u;

    const uint32_t tbl_base = (kind == 3 && (id & 1u)) ? 0x1D004u : 0x1D000u;
    const uint32_t pack_base = (kind == 3 && !(id & 1u)) ? 0x1E002u : (0x1E000u + ((id & 3u) * 4u));
    const uint32_t vtx_base = (kind == 4 && !(id & 1u)) ? 0x1E000u : (0x24000u + align);
    state.gpr[3]._u32[0] = vtx_base;
    state.gpr[4]._u32[0] = (kind == 2) ? ((id & 1u) ? 16u : 24u) : stride;
    state.gpr[5]._u32[0] = n;
    state.gpr[6]._u32[0] = pack_base;
    state.gpr[7]._u32[0] = tbl_base;
    state.gpr[8]._u32[0] = (id & 4u) ? 0u : (1u + (rnd() & 0xFEu));

    for (unsigned p = tbl_base; p < tbl_base + 160u; ++p) state.ls[p & 0x3FFFFu] = (uint8_t)rnd();
    for (unsigned i = 0; i < n + 4u; ++i) {
        uint32_t w = rnd();
        uint32_t be = SPU_BSWAP32(w);
        memcpy(state.ls + ((pack_base + i * 4u) & 0x3FFFFu), &be, 4);
    }
    const uint32_t eff_stride = state.gpr[4]._u32[0];
    for (unsigned i = 0; i < n + 2u; ++i) {
        const uint32_t vp = (vtx_base + i * eff_stride) & 0x3FFFFu;
        for (unsigned b_i = 0; b_i < 32u && vp + b_i < SPU_LS_SIZE; ++b_i)
            state.ls[vp + b_i] = (uint8_t)rnd();
        uint32_t vx = rnd();
        if (kind == 1 && (i % 3u == 0u)) vx = edge[vx % (sizeof edge / sizeof *edge)];
        else vx = (vx & 0x807fffffu) | ((120u + (vx % 12u)) << 23);
        uint32_t be = SPU_BSWAP32(vx);
        if (vp + 4u <= SPU_LS_SIZE) memcpy(state.ls + vp, &be, 4);
    }
    if (kind == 5) {
        const uint32_t pg = (vtx_base & 0x3FFF0u) >> SPU_CODE_PAGE_SHIFT;
        state.resident_code_pages[pg >> 6] = UINT64_C(1) << (pg & 63);
    }
    if (kind == 6) { state.int_enable = 1; state.event_status = 1; state.event_mask = 1; }
}
static void blend_0c250_cases(int full)
{
    const unsigned total = full ? 5000u : 256u;
    static const unsigned strides[] = { 32u, 48u, 64u, 96u };
    unsigned acc = 0, fb = 0;
    for (unsigned id = 0; id < total; ++id) {
        trial = id;
        const unsigned n = (id % 35u) + 1u;
        const unsigned stride = strides[(id / 35u) % 4u];
        const unsigned align = id & 15u;
        const int kind = (id < (total * 3u) / 5u) ? 0
                       : (id < (total * 4u) / 5u) ? 1
                       : (int)(2u + (id % 6u));
        blend_0c250_seed(id, n, stride, align, kind);
        const int watch = (kind == 7) ? 1 : 0;

        copy_state(&a); trace_ctx = &a; configure(1, watch); g_spu_trampoline_fn = NULL;
        jobmod_9039b3cc346b_e0030_spu_func_0000C250(&a);
        void (*const tramp_a)(spu_context*) = g_spu_trampoline_fn;
        const uint64_t h_a = trace_hash; const unsigned tc_a = trace_calls;
        const unsigned csr_a = _mm_getcsr() & ~63u;

        copy_state(&b); trace_ctx = &b; configure(1, watch); g_spu_trampoline_fn = NULL;
        const int taken = gt6_native_smoothmesh_0C250(&b);
        if (taken) ++acc; else ++fb;
        copy_state(&b); trace_ctx = &b; configure(1, watch); g_spu_trampoline_fn = NULL;
        installed_0C250(&b);

        if (kind == 6) {
            VERIFY(tramp_a == jobmod_9039b3cc346b_e0030_spu_func_0000C438 && g_spu_trampoline_fn == installed_0C438);
        } else {
            VERIFY(tramp_a == g_spu_trampoline_fn);
        }
        VERIFY(h_a == trace_hash && tc_a == trace_calls && csr_a == (_mm_getcsr() & ~63u));
        VERIFY(a.pc == b.pc && !memcmp(a.gpr, b.gpr, sizeof a.gpr));
        if (memcmp(a.ls, b.ls, SPU_LS_SIZE)) {
            for (unsigned p = 0; p < SPU_LS_SIZE; p += 4u) {
                if (memcmp(a.ls + p, b.ls + p, 4u)) {
                    uint32_t va, vb; memcpy(&va, a.ls + p, 4); memcpy(&vb, b.ls + p, 4);
                    fprintf(stderr, "LS_DIFF trial=%u n=%u stride=%u align=%u kind=%d vtx=%05x addr=%05x a=%08x b=%08x\n",
                            id, n, stride, align, kind, state.gpr[3]._u32[0], p,
                            (unsigned)SPU_BSWAP32(va), (unsigned)SPU_BSWAP32(vb));
                    break;
                }
            }
            exit(1);
        }
        a.ls = b.ls = NULL; VERIFY(!memcmp(&a, &b, sizeof a));
        a.ls = a.ls_store; b.ls = b.ls_store;
    }
    VERIFY(disabled ? !acc : (acc > 0u && fb > 0u));
    printf("pc=0c250 cases=%u accepted=%u fallback=%u mismatches=0\n", total, acc, fb);
}
static void blend_0c250_bench(int use)
{
    LARGE_INTEGER hz, t0, t1;
    QueryPerformanceFrequency(&hz);
    static const unsigned ns[] = { 8u, 32u, 64u, 128u, 256u, 512u };
    void (*volatile target)(spu_context*) = use ? installed_0C250 : jobmod_9039b3cc346b_e0030_spu_func_0000C250;
    for (unsigned k = 0; k < 6u; ++k) {
        blend_0c250_seed(42u, ns[k], 48u, 4u, 0);
        configure(1, 0);
        const unsigned runs = ns[k] >= 256u ? 10000u : 40000u;
        copy_state(&a);
        for (unsigned i = 0; i < 512u; ++i) { memcpy(a.gpr, state.gpr, sizeof a.gpr); a.pc = 0x0C250u; target(&a); }
        QueryPerformanceCounter(&t0);
        for (unsigned i = 0; i < runs; ++i) { memcpy(a.gpr, state.gpr, sizeof a.gpr); a.pc = 0x0C250u; target(&a); }
        QueryPerformanceCounter(&t1);
        printf("pc=0C250 native=%d N=%3u calls=%u ns=%.2f\n", use, ns[k], runs,
            (t1.QuadPart - t0.QuadPart) * 1e9 / ((double)hz.QuadPart * runs));
    }
}

static const uint8_t k_16500[96] = {
    0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x08, 0x80,0x80,0x80,0x09, 0x80,0x80,0x80,0x0A,
    0x80,0x80,0x80,0x04, 0x80,0x80,0x80,0x05, 0x80,0x80,0x80,0x06, 0x80,0x80,0x80,0x07,
    0x03,0x03,0x03,0x03, 0x07,0x07,0x07,0x07, 0x0B,0x0B,0x0B,0x0B, 0x0F,0x0F,0x0F,0x0F,
    0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x08,0x09,0x0A,0x0B, 0x0C,0x0D,0x0E,0x0F,
    0x10,0x11,0x12,0x13, 0x14,0x15,0x16,0x17, 0x18,0x19,0x1A,0x1B, 0x1C,0x1D,0x1E,0x1F,
    0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x01, 0x00,0x00,0x00,0x02, 0x00,0x00,0x00,0x03,
};
static void unpack_11b30_seed(unsigned id, unsigned n, unsigned out_stride, unsigned bit_stride, int kind)
{
    state.pc = 0x11B30u; state.host_depth = id & 1u; state.steps = 1;
    state.status = SPU_STATUS_RUNNING; state.int_enable = (id & 2u) ? 1 : 0;
    state.event_status = 0; state.event_mask = 0xFFu; state.irq_frame = NULL;
    memset(state.resident_code_pages, 0, sizeof state.resident_code_pages);
    for (unsigned r = 0; r < 128u; ++r)
        for (unsigned k = 0; k < 4u; ++k) state.gpr[r]._u32[k] = rnd();
    state.gpr[0]._u32[0] = (kind == 2) ? 0x06F30u : 0x06F28u;
    state.gpr[1]._u32[0] = (kind == 3 && (id % 3u == 0u)) ? 0x3F004u : 0x3F000u;
    memcpy(state.ls + 0x16500u, k_16500, sizeof k_16500);
    if (kind == 4 && (id & 1u)) state.ls[0x16500u + (id % 96u)] ^= 1u;

    const uint32_t desc_base = 0x1C000u + ((id & 3u) ? 0u : (rnd() & 12u));
    const uint32_t desc_lo = desc_base & 0x3FFF0u;
    const uint32_t in_base = 0x1E000u + (rnd() & 31u);
    const uint32_t bit_off = rnd() & 31u;
    uint32_t out_base = 0x26000u;
    if (kind == 3 && (id % 3u == 1u)) out_base = 0x26004u;
    if (kind == 4 && !(id & 1u)) out_base = (id & 2u) ? (in_base & 0x3FFF0u) : desc_lo;
    uint32_t eff_out_stride = (kind == 3 && (id % 3u == 2u)) ? 24u : out_stride;

    state.gpr[3]._u32[0] = out_base;
    state.gpr[4]._u32[0] = in_base;
    state.gpr[5]._u32[0] = bit_off;
    state.gpr[6]._u32[0] = n;
    state.gpr[7]._u32[0] = eff_out_stride;
    state.gpr[8]._u32[0] = desc_base;

    uint32_t bs_be = SPU_BSWAP32(bit_stride);
    memcpy(state.ls + desc_lo, &bs_be, 4);
    uint8_t ws[4], offs[3];
    for (int L = 0; L < 4; ++L) ws[L] = (uint8_t)(rnd() % 24u);
    for (int L = 0; L < 3; ++L) offs[L] = (uint8_t)(rnd() % 105u);
    if (id % 11u == 0u) { ws[0] = 0u; ws[1] = 23u; ws[2] = 10u; ws[3] = 16u; offs[0] = 0u; offs[1] = 52u; offs[2] = 104u; }
    if (kind == 5) {
        if (id & 1u) ws[id & 3u] = (uint8_t)(24u + (rnd() % 8u));
        else offs[id % 3u] = (uint8_t)(105u + (rnd() % 40u));
    }
    memcpy(state.ls + desc_lo + 4u, ws, 4);
    state.ls[desc_lo + 8u] = offs[0];
    state.ls[desc_lo + 9u] = offs[1];
    state.ls[desc_lo + 10u] = offs[2];
    state.ls[desc_lo + 11u] = (uint8_t)rnd();
    const uint32_t fsm_bits = (kind == 6) ? (1u << (id & 3u)) : (id & 15u);
    uint32_t fsm_be = SPU_BSWAP32((rnd() & ~15u) | fsm_bits);
    memcpy(state.ls + desc_lo + 12u, &fsm_be, 4);

    for (unsigned q = 0; q < 2u; ++q) {
        for (unsigned L = 0; L < 4u; ++L) {
            const int is_flt = (int)((fsm_bits >> (3u - L)) & 1u);
            uint32_t u = rnd();
            if (!is_flt && kind == 0) {
                /* Inject non-float NaN/Inf bits in unused non-float scale/bias lanes. */
                u = (L & 1u) ? 0xFFFFFFFFu : 0x7F800001u;
            } else if (kind == 1 && is_flt) {
                /* Force occasional FMA output overflow (> 0x7F7FFFFE) to exercise exact fallback. */
                u = (q == 0u) ? 0x7F000000u : 0x7E800000u;
            } else if (kind == 6 && is_flt && q == (id & 1u)) {
                u = (id & 2u) ? 0x7F800000u : 0x7F800001u;
            } else {
                u = (u & 0x807fffffu) | ((120u + (u % 12u)) << 23);
            }
            uint32_t be = SPU_BSWAP32(u);
            memcpy(state.ls + desc_lo + 16u + q * 16u + L * 4u, &be, 4);
        }
    }
    const uint32_t in_bytes = ((n + 16u) * (bit_stride + 8u)) / 8u + 64u;
    for (unsigned p = 0; p < in_bytes && in_base + p < SPU_LS_SIZE; ++p)
        state.ls[in_base + p] = (uint8_t)rnd();
    for (unsigned i = 0; i < n + 2u; ++i) {
        const uint32_t o0 = (out_base + i * eff_out_stride) & 0x3FFF0u;
        if (o0 + 16u <= SPU_LS_SIZE)
            for (unsigned k = 0; k < 16u; ++k) state.ls[o0 + k] = (uint8_t)rnd();
    }
    if (kind == 7 && n > 0u) {
        const uint32_t pg = (out_base & 0x3FFF0u) >> SPU_CODE_PAGE_SHIFT;
        state.resident_code_pages[pg >> 6] = UINT64_C(1) << (pg & 63);
    }
    if (kind == 8) { state.int_enable = 1; state.event_status = 1; state.event_mask = 1; }
}
static void unpack_11b30_cases(int full)
{
    const unsigned total = full ? 5000u : 256u;
    static const unsigned ns[] = { 0u,1u,2u,3u,4u,5u,6u,7u,8u,9u,10u,15u,16u,17u,23u,24u,25u,31u,32u,33u,64u,65u,129u };
    static const unsigned ostrides[] = { 16u, 32u, 48u, 64u, 96u };
    static const unsigned bstrides[] = { 0u, 16u, 20u, 29u, 32u, 37u, 48u, 64u, 96u, 128u };
    unsigned acc = 0, fb = 0;
    for (unsigned id = 0; id < total; ++id) {
        trial = id;
        const unsigned n = ns[id % (sizeof ns / sizeof *ns)];
        const unsigned out_stride = ostrides[(id / 23u) % 5u];
        const unsigned bit_stride = bstrides[(id / 115u) % 10u];
        const int kind = (id < (total * 3u) / 5u) ? 0
                       : (id < (total * 4u) / 5u) ? 1
                       : (int)(2u + (id % 8u));
        unpack_11b30_seed(id, n, out_stride, bit_stride, kind);
        const int watch = (kind == 9) ? 1 : 0;

        copy_state(&a); trace_ctx = &a; configure(1, watch); g_spu_trampoline_fn = NULL;
        unpack_11B30(&a);
        void (*const tramp_a)(spu_context*) = g_spu_trampoline_fn;
        const uint64_t h_a = trace_hash; const unsigned tc_a = trace_calls;
        const unsigned csr_a = _mm_getcsr() & ~63u;

        copy_state(&b); trace_ctx = &b; configure(1, watch); g_spu_trampoline_fn = NULL;
        const int taken = gt6_native_smoothmesh_11B30(&b);
        if (taken) {
            ++acc;
        } else {
            ++fb;
            b.ls = state.ls; VERIFY(!memcmp(&b, &state, sizeof b)); b.ls = b.ls_store;
        }
        copy_state(&b); trace_ctx = &b; configure(1, watch); g_spu_trampoline_fn = NULL;
        installed_unpack_11B30(&b);

        VERIFY(tramp_a == g_spu_trampoline_fn);
        VERIFY(h_a == trace_hash && tc_a == trace_calls && csr_a == (_mm_getcsr() & ~63u));
        VERIFY(a.pc == b.pc);
        if (memcmp(a.ls, b.ls, SPU_LS_SIZE)) {
            for (unsigned p = 0; p < SPU_LS_SIZE; p += 4u) {
                if (memcmp(a.ls + p, b.ls + p, 4u)) {
                    uint32_t va, vb; memcpy(&va, a.ls + p, 4); memcpy(&vb, b.ls + p, 4);
                    fprintf(stderr, "11B30_LS_DIFF trial=%u n=%u os=%u bs=%u kind=%d addr=%05x a=%08x b=%08x\n",
                            id, n, out_stride, bit_stride, kind, p,
                            (unsigned)SPU_BSWAP32(va), (unsigned)SPU_BSWAP32(vb));
                    break;
                }
            }
            exit(1);
        }
        if (taken) {
            VERIFY(!memcmp(&a.gpr[0], &b.gpr[0], 32u));
            VERIFY(!memcmp(&a.gpr[80], &b.gpr[80], 48u * 16u));
            memcpy(&b.gpr[2], &a.gpr[2], 78u * 16u);
        } else {
            VERIFY(!memcmp(a.gpr, b.gpr, sizeof a.gpr));
        }
        a.ls = b.ls = NULL; VERIFY(!memcmp(&a, &b, sizeof a));
        a.ls = a.ls_store; b.ls = b.ls_store;
    }
    VERIFY(disabled ? !acc : (acc > 0u && fb > 0u));
    printf("pc=11b30 cases=%u accepted=%u fallback=%u mismatches=0\n", total, acc, fb);
}
static void unpack_11b30_bench(int use)
{
    LARGE_INTEGER hz, t0, t1;
    QueryPerformanceFrequency(&hz);
    static const unsigned ns[] = { 4u, 8u, 16u, 64u, 128u, 256u };
    void (*volatile target)(spu_context*) = use ? installed_unpack_11B30 : unpack_11B30;
    for (unsigned k = 0; k < 6u; ++k) {
        unpack_11b30_seed(15u, ns[k], 48u, 64u, 0);
        configure(1, 0);
        const unsigned runs = ns[k] >= 128u ? 10000u : 40000u;
        copy_state(&a);
        for (unsigned i = 0; i < 512u; ++i) { memcpy(a.gpr, state.gpr, sizeof a.gpr); a.pc = 0x11B30u; target(&a); }
        QueryPerformanceCounter(&t0);
        for (unsigned i = 0; i < runs; ++i) { memcpy(a.gpr, state.gpr, sizeof a.gpr); a.pc = 0x11B30u; target(&a); }
        QueryPerformanceCounter(&t1);
        printf("pc=11B30 native=%d N=%3u calls=%u ns=%.2f\n", use, ns[k], runs,
            (t1.QuadPart - t0.QuadPart) * 1e9 / ((double)hz.QuadPart * runs));
    }
}

int main(int argc,char** argv)
{
    const unsigned ns[]={0,1,2,3,4,5,7,8,15,16,31,32,63,128};
    const unsigned ss[]={16,32,48,64,80,96,128};
    unsigned init=_mm_getcsr();
    state.ls=state.ls_store;
    for (unsigned i=0;i<SPU_LS_SIZE;++i)state.ls[i]=(unsigned char)rnd();
    if(argc==3 && !strcmp(argv[1],"--bench-pack")) {
        VERIFY(!strcmp(argv[2],"native")||!strcmp(argv[2],"lifted"));
        pack_bench(!strcmp(argv[2],"native")); _mm_setcsr(init); return 0;
    }
    if(argc==3 && !strcmp(argv[1],"--bench-be38")) {
        VERIFY(!strcmp(argv[2],"native")||!strcmp(argv[2],"lifted"));
        be38_bench(!strcmp(argv[2],"native")); _mm_setcsr(init); return 0;
    }
    if(argc==3 && !strcmp(argv[1],"--bench-14480")) {
        VERIFY(!strcmp(argv[2],"native")||!strcmp(argv[2],"lifted"));
        xform_14480_bench(!strcmp(argv[2],"native")); _mm_setcsr(init); return 0;
    }
    if(argc==3 && !strcmp(argv[1],"--bench-0c250")) {
        VERIFY(!strcmp(argv[2],"native")||!strcmp(argv[2],"lifted"));
        blend_0c250_bench(!strcmp(argv[2],"native")); _mm_setcsr(init); return 0;
    }
    if(argc==3 && !strcmp(argv[1],"--bench-11b30")) {
        VERIFY(!strcmp(argv[2],"native")||!strcmp(argv[2],"lifted"));
        unpack_11b30_bench(!strcmp(argv[2],"native")); _mm_setcsr(init); return 0;
    }
    if(argc==3 && !strcmp(argv[1],"--bench")) {
        VERIFY(!strcmp(argv[2],"native")||!strcmp(argv[2],"lifted"));
        stream_bench(!strcmp(argv[2],"native")); bench(!strcmp(argv[2],"native")); _mm_setcsr(init); return 0;
    }
    disabled=argc==2 && !strcmp(argv[1],"--off");
    inject=argc==2 && !strcmp(argv[1],"--fault");
    const unsigned count=argc==1?50176:1568;
    if(inject){stream_run(0,16,64,0,0);return 2;}
    if(argc==2 && !strcmp(argv[1],"--require")){
        stream_run(0,16,64,0,0);stream_run(1,16,64,0,0);return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--pack")) {
        pack_cases(1); _mm_setcsr(init); return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--be38")) {
        be38_cases(1); _mm_setcsr(init); return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--14480")) {
        xform_14480_cases(1); _mm_setcsr(init); return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--0c250")) {
        blend_0c250_cases(1); _mm_setcsr(init); return 0;
    }
    if(argc==2 && !strcmp(argv[1],"--11b30")) {
        unpack_11b30_cases(1); _mm_setcsr(init); return 0;
    }
    for(int q=0;q<2;++q)stream_cases(q,argc==1);
    for(int q=0;q<2;++q) {
        guards(q);
        for(trial=0;trial<count;++trial)verify(q,ns[trial%14],ss[(trial/14)%7],(trial/98)%16);
        if(!disabled){
            /* Exercise at least 50k actual native entries independently of the refusals. */
            const unsigned extra=argc==1?32000:0;
            for(;trial<count+extra;++trial) {
                static const unsigned modes[]={0,1,2,3,4,6,10,13};
                const unsigned n=1+rnd()%160, s=32+16*(rnd()%10);
                verify(q,n,s,modes[trial%8]);
            }
            VERIFY(argc!=1 || accepted[q]>=50000);
            verify(q,1,4096,0); verify(q,256,96,0);
            verify(q,15,112,2); verify(q,17,48,3);
        }
        VERIFY(disabled?!accepted[q]:accepted[q] && rejected[q]);
        printf("pc=%x cases=%u accepted=%u fallback=%u mismatches=0\n",q?0x11698:0x11590,
               accepted[q]+rejected[q],accepted[q],rejected[q]);
    }
    pack_cases(argc==1);
    be38_cases(argc==1);
    xform_14480_cases(argc==1);
    blend_0c250_cases(argc==1);
    unpack_11b30_cases(argc==1);
    _mm_setcsr(init);
    return 0;
}
