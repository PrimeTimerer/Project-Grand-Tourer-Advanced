/* Standalone BE38 lift differential fixture. */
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
static volatile unsigned continuation0be38;
static void jobmod_9039b3cc346b_e0030_spu_func_0000C158(spu_context* ctx)
{
    (void)ctx;
    ++continuation0be38;
}
#include "be38_0192.inc"

int gt6_native_smoothmesh_0BE38(spu_context*);
static spu_context state, a, b;
static unsigned trial, rng=0x91233u;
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

static unsigned be38_0192_work(unsigned n)
{
    unsigned groups = 5;
    u128 r31 = spu_rotqbii(state.gpr[31], 4);
    for (unsigned i = 1; i < n; ++i) {
        groups += (unsigned)__builtin_popcount(r31._u32[0] & 15u) + 1u;
        r31 = spu_rotqbii(r31, 4);
    }
    return 6u * groups;
}

static void be38_0192_cases(void)
{
    unsigned accepted_count = 0;
    unsigned rejected_count = 0;
    static const unsigned ns[] = {1, 2, 3, 4, 5, 8, 16, 17, 31, 32, 33, 63, 64};
    for (unsigned i = 0; i < 780; ++i) {
        trial = i;
        const unsigned n = ns[i % (sizeof(ns) / sizeof(ns[0]))];
        const unsigned kind = (i / 13u) % 2u;
        be38_seed(i, n, (int)kind);
        if (i % 3u == 0u) memset(&state.gpr[31], 0, sizeof(u128));
        if (i % 3u == 1u) memset(&state.gpr[31], 0xff, sizeof(u128));

        copy_state(&a);
        trace_ctx = &a;
        configure(1, 0);
        continuation0be38 = 0;
        g_spu_trampoline_fn = NULL;
        jobmod_9039b3cc346b_e0030_spu_func_0000BE38(&a);
        const unsigned count = continuation0be38;
        const unsigned fp = _mm_getcsr();
        void (*const trampoline)(spu_context*) = g_spu_trampoline_fn;

        copy_state(&b);
        trace_ctx = &b;
        configure(1, 0);
        const int taken = gt6_native_smoothmesh_0BE38(&b);
        accepted_count += taken != 0;
        rejected_count += taken == 0;
        if (!taken) {
            VERIFY(!memcmp(state.ls, b.ls, SPU_LS_SIZE));
            b.ls = state.ls;
            VERIFY(!memcmp(&state, &b, sizeof state));
        }

        copy_state(&b);
        trace_ctx = &b;
        configure(1, 0);
        continuation0be38 = 0;
        g_spu_trampoline_fn = NULL;
        installed_0BE38(&b);
        VERIFY(count == continuation0be38);
        VERIFY(fp == _mm_getcsr());
        VERIFY(trampoline == g_spu_trampoline_fn);
        VERIFY(!memcmp(a.ls, b.ls, SPU_LS_SIZE));
        a.ls = b.ls = NULL;
        VERIFY(!memcmp(&a, &b, sizeof a));
    }
    VERIFY(accepted_count && rejected_count);
    printf("pc=0BE38 accepted=%u fallback=%u mismatches=0\n", accepted_count, rejected_count);
}

static void be38_0192_cycles(void)
{
    static const unsigned ns[] = {1, 4, 16, 32, 64};
    const unsigned runs = 8192;
    for (unsigned i = 0; i < sizeof(ns) / sizeof(ns[0]); ++i) {
        for (unsigned mask = 0; mask < 3u; ++mask) {
            rng = 0x91233u;
            be38_seed(42, ns[i], 0);
            if (mask == 0u) memset(&state.gpr[31], 0, sizeof(u128));
            if (mask == 2u) memset(&state.gpr[31], 0xff, sizeof(u128));
            const unsigned fmas = be38_0192_work(ns[i]);
            configure(1, 0);
            copy_state(&a);
            for (unsigned j = 0; j < 256u; ++j) {
                memcpy(a.gpr, state.gpr, sizeof a.gpr);
                VERIFY(gt6_native_smoothmesh_0BE38(&a));
            }

            ULONG64 start, end;
            unsigned hits = 0;
            VERIFY(QueryThreadCycleTime(GetCurrentThread(), &start));
            for (unsigned j = 0; j < runs; ++j) {
                memcpy(a.gpr, state.gpr, sizeof a.gpr);
                hits += (unsigned)gt6_native_smoothmesh_0BE38(&a);
            }
            VERIFY(QueryThreadCycleTime(GetCurrentThread(), &end));
            VERIFY(hits == runs);
            printf("pc=0BE38 n=%u mask=%u calls=%u fma=%u cycles/call=%.2f\n",
                   ns[i], mask, hits, fmas, (double)(end - start) / runs);
        }
    }
}

int main(int argc, char** argv)
{
    const unsigned init = _mm_getcsr();
    state.ls = state.ls_store;
    for (unsigned i = 0; i < SPU_LS_SIZE; ++i) state.ls[i] = (unsigned char)rnd();
    if (argc == 2 && !strcmp(argv[1], "--cycles")) be38_0192_cycles();
    else {
        VERIFY(argc == 1);
        be38_0192_cases();
    }
    _mm_setcsr(init);
    return 0;
}
