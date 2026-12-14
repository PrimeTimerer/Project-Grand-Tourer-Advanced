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
#include "smoothmesh_cases.inc"

int gt6_native_smoothmesh_11590(spu_context*);
int gt6_native_smoothmesh_11698(spu_context*);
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
int main(int argc,char** argv)
{
    const unsigned ns[]={0,1,2,3,4,5,7,8,15,16,31,32,63,128};
    const unsigned ss[]={16,32,48,64,80,96,128};
    unsigned init=_mm_getcsr();
    state.ls=state.ls_store;
    for (unsigned i=0;i<SPU_LS_SIZE;++i)state.ls[i]=(unsigned char)rnd();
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
    _mm_setcsr(init);
    return 0;
}
