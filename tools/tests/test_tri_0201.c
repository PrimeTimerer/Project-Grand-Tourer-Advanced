/* Run extracted raw and staged triangle bodies against identical LS state.
 * No game, scheduling or runtime DLLs. Timing requires an explicit argument. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt6_img224_tri_0201.h"

#ifndef TRI_MIX201
#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
int g_spu_ls_watch_n;
uint8_t g_spu_stack_reset_hint[1024];
#endif
static unsigned entries, exits, smc;
static void exit201(spu_context* ctx)
{
    if (ctx->pc != 0x6978) abort();
    ++exits;
}
#ifndef TRI_MIX201
void spu_overlay_note_ls_write(spu_context* ctx, uint32_t addr, uint32_t size)
{
    (void)ctx;
    smc = smc * 33u + addr + size;
}
void spu_ls_watch_slow(uint32_t addr, int write, const uint8_t* bytes, uint32_t pc, uint32_t lr)
{
    (void)addr; (void)write; (void)bytes; (void)pc; (void)lr;
}
#endif
#ifdef TRI_QTC201
#define TRI_ENTER201() ((void)0)
#else
#define TRI_ENTER201() (++entries)
#endif
#include "tri201.inc"
typedef void (*Block201)(spu_context*);
static spu_context ctx[2];
static uint8_t ls[2][SPU_LS_SIZE];
static unsigned rnd = 0x40587u;
static uint32_t random201(void)
{
    rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5;
    return rnd;
}
static void init201(unsigned n, unsigned kind, unsigned sub, unsigned guard)
{
    spu_context* c = ctx;
    memset(c, 0, sizeof *c);
    c->ls = ls[0];
    c->pc = 0x68a0u;
    c->int_enable = 1;
    c->event_mask = 1;
    c->steps = 9000;
    c->image_id = 0x15b62b86;
    memset(g_spu_stack_reset_hint, 0, sizeof g_spu_stack_reset_hint);
    g_spu_direct = 1;
    for (unsigned k = 0; k < 128; ++k)
        for (unsigned l = 0; l < 4; ++l) c->gpr[k]._u32[l] = random201();
    const uint32_t src = 0x2020u + (sub & 7u)*2u + (guard == 1u);
    const uint32_t dst = (guard == 2u ? SPU_LS_SIZE - 8u :
                          guard == 3u ? src + 2u :
                          guard == 4u ? 0x10000u : 0x2a000u) + (sub >> 3)*2u + (guard == 5u);
    const uint32_t flags = guard == 6u ? SPU_LS_SIZE - 64u : 0x10000u;
    const uint32_t count = (sub * 11u) & 31u;
    c->gpr[9]._u32[0] = src;
    c->gpr[17]._u32[0] = guard == 7u ? 0x1ffu : 65535u;
    c->gpr[18]._u32[0] = 9u;
    c->gpr[21]._u32[0] = 9u + 3u * n;
    c->gpr[85]._u32[0] = flags;
    c->gpr[87]._u32[0] = dst - 2u*count;
    c->gpr[91]._u32[0] = count;
    if (guard == 8) c->resident_code_pages[(dst >> SPU_CODE_PAGE_SHIFT) >> 6] =
        UINT64_C(1) << ((dst >> SPU_CODE_PAGE_SHIFT) & 63u);
    if (guard == 9) c->irq_frame = c;
    if (guard == 10) c->steps = 0;
    if (guard == 11) c->event_status = 1;
    if (guard == 12) g_spu_stack_reset_hint[(0x6970 >> 2) & 1023] = 1;
    if (guard == 13) g_spu_stack_reset_hint[(0x68a0 >> 2) & 1023] = 1;
    if (guard == 14) g_spu_direct = 0;
    memset(ls[0], 0x6b, SPU_LS_SIZE);
    for (uint32_t i = 0; i < 65536; i += 4u) {
        const uint32_t word = random201();
        memcpy(ls[0]+((flags+i) & SPU_LS_MASK), &word, 4);
    }
    for (unsigned i = 0; i < n; ++i) {
        const int keep = kind == 0 || (kind == 2 && i + 1u != n) ||
            (kind == 3 && !i) || (kind == 4 && (i & 1u));
        for (unsigned j = 0; j < 3; ++j) {
            const uint32_t key = kind == 5 ? (random201() & 65535u) : 3u * i + j;
            const uint32_t off = src + 6u*i + 2u*j;
            ls[0][off] = (uint8_t)(key >> 8);
            ls[0][off+1] = (uint8_t)key;
            if (kind != 5) ls[0][(flags + key) & SPU_LS_MASK] =
                keep ? (uint8_t)(1u << j) : (uint8_t)(128u | (1u << j));
        }
    }
    ctx[1] = ctx[0];
    ctx[1].ls = ls[1];
    memcpy(ls[1], ls[0], SPU_LS_SIZE);
}
#ifndef TRI_QTC201
static unsigned tramp201(Block201 fn)
{
    if (!fn) return 0u;
    if (fn == raw_6970 || fn == fast_6970) return 1u;
    if (fn == raw_68A0 || fn == fast_68A0) return 2u;
    if (fn == exit201) return 3u;
    abort();
}
static int check201(unsigned n, unsigned kind, unsigned sub, unsigned guard, unsigned* saved)
{
    init201(n, kind, sub, guard);
    unsigned vectors[2][4];
    for (unsigned i = 0; i < 2u; ++i) {
        SPU__TRAMP(ctx+i) = NULL;
        entries = exits = smc = 0;
        (i ? fast_68A0 : raw_68A0)(ctx+i);
        vectors[i][0] = entries;
        vectors[i][1] = exits;
        vectors[i][2] = smc;
        vectors[i][3] = tramp201(SPU__TRAMP(ctx+i));
        SPU__TRAMP(ctx+i) = NULL;
    }
    const unsigned delta = vectors[0][0] - vectors[1][0];
    if (delta && (guard == 1 || guard == 5 || (guard >= 7 && guard <= 14))) return 0;
    *saved += delta;
    if (memcmp(vectors[0]+1, vectors[1]+1, 3u*sizeof(unsigned)) ||
        memcmp(ls[0], ls[1], SPU_LS_SIZE) || ctx[0].pc != ctx[1].pc ||
        memcmp(ctx[0].gpr, ctx[1].gpr, sizeof ctx[0].gpr)) {
        for (unsigned k = 0; k < 128; ++k) if (memcmp(&ctx[0].gpr[k], &ctx[1].gpr[k], 16))
            fprintf(stderr, " reg=%u", k);
        return 0;
    }
    return 1;
}
#else
static uint64_t time201(unsigned arm, uint64_t* hash)
{
    ULONG64 a, b;
    Block201 fn = arm ? fast_68A0 : raw_68A0;
    spu_context* c = ctx + arm;
    if (!QueryThreadCycleTime(GetCurrentThread(), &a)) abort();
    uint64_t h = 0;
    for (unsigned i = 0; i < 12000u; ++i) {
        c->pc = 0x68a0u;
        c->gpr[9]._u32[0] = 0x2020u;
        c->gpr[18]._u32[0] = 0u;
        c->gpr[91]._u32[0] = 0u;
        c->gpr[21]._u32[0] = 3u * (3u + i % 28u);
        fn(c);
        h = h*33u + c->gpr[91]._u32[0] + c->gpr[70]._u32[1];
    }
    if (!QueryThreadCycleTime(GetCurrentThread(), &b)) abort();
    *hash = h;
    return b-a;
}
#endif

int main(int argc, char** argv)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
#ifdef TRI_QTC201
    (void)entries;
    if (argc != 2 || strcmp(argv[1], "--bench") || !gt6_tri201_enabled()) return 2;
    for (unsigned pair = 0; pair < 4u; ++pair) {
        init201(32, 4, 0, 0);
        uint64_t h[2], cycles[2];
        for (unsigned i = 0; i < 2u; ++i) {
            const unsigned arm = i ^ (pair & 1u);
            cycles[arm] = time201(arm, &h[arm]);
        }
        if (!h[0] || h[0] != h[1] || memcmp(ls[0], ls[1], SPU_LS_SIZE) ||
            memcmp(ctx[0].gpr, ctx[1].gpr, sizeof ctx[0].gpr)) return 1;
        printf("TRI_QTC201 PAIR=%u A=%llu B=%llu EXACT=1 CALLS=12000\n", pair,
               (unsigned long long)cycles[0], (unsigned long long)cycles[1]);
    }
#else
    (void)argv;
    if (argc != 1) return 2;
    unsigned count = 0, saved = 0;
    for (unsigned g = 0; g <= 14; ++g)
        for (unsigned j = 0; j < 6; ++j)
            for (unsigned i = 0; i < (g ? 8u : 64u); ++i) {
                const unsigned n = i < 2 ? i+1u : i == 62 ? 512u : i == 63 ? 513u : 3u + i % 28u;
                if (!check201(n, j, i, g, &saved)) {
                    fprintf(stderr, " n=%u kind=%u sub=%u guard=%u\n", n, j, i, g);
                    return 1;
                }
                ++count;
            }
    printf("TRI201 CASES=%u ENTRIES_SAVED=%u LS_DIFFS=0 GPR_DIFFS=0 PC_DIFFS=0\n", count, saved);
    if (!saved) return 3;
#endif
    return 0;
}
