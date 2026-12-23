/* Test on the actual unmodified operand sequences and command PCs. */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "spu_helpers.h"
#include "gt6_img224_0195.h"

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
typedef struct {
    uint32_t first, cmd;
    void (*old)(spu_context*);
    void (*now)(spu_context*);
} dispatch_site205;
typedef struct { uint32_t pc, ch; u128 value; } event205;
static unsigned diag_digest;
#ifndef SPU_NO_LS_DIAG
int g_spu_ls_watch_n = 1;
void spu_ls_watch_slow(uint32_t lsa, int wr, const uint8_t* p, uint32_t pc, uint32_t lr)
{
    (void)wr;
    diag_digest = diag_digest * 31u + lsa + *p + pc + lr;
}
#endif
static event205 seen[5];
static unsigned count, capture, stop, trigger;
static spu_context initial, a, b;
#define REQUIRE205(e) do { if (!(e)) { fprintf(stderr, "dispatch:%d %s\n",__LINE__,#e); exit(1); } } while (0)

/* The measuring build really inlines argument writes. The second build
 * interposes observers on all writes, including interrupts between them. */
__declspec(noinline) void (spu_wrch)(spu_context* ctx, uint32_t ch, u128 value)
{
    if (capture) {
        REQUIRE205(count < 5);
        event205* e = seen + count++;
        e->pc = ctx->pc;
        e->ch = ch;
        e->value = value;
        if (trigger == count) {
            if (stop == 1) ctx->steps = 0;
            if (stop == 2) g_spu_direct = 0;
            if (stop == 3) ctx->int_enable = ctx->event_status = ctx->event_mask = 1;
            if (stop == 4) g_spu_stack_reset_hint[((ctx->pc + 4) >> 2) & 1023] = 1;
        }
    }
    const uint32_t v = value._u32[0];
    switch (ch) {
    case MFC_LSA: ctx->mfc_lsa = v; break;
    case MFC_EAL: ctx->mfc_eal = v; break;
    case MFC_Size: ctx->mfc_size = v; break;
    case MFC_TagID: ctx->mfc_tag = v & 31u; break;
    case MFC_Cmd: ctx->ls[ctx->mfc_lsa & SPU_LS_MASK] ^= (uint8_t)v; break;
    default: abort();
    }
}

#include "dispatch205.inc"

static void seed205(const dispatch_site205* s, unsigned k)
{
    spu_context_init(&initial, 0);
    initial.pc = s->first;
    initial.steps = 1;
    unsigned x = (k + 1) * 0x9e3779b9u;
    for (unsigned i = 0; i < 128; ++i)
        for (unsigned lane = 0; lane < 4; ++lane) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            initial.gpr[i]._u32[lane] = x;
        }
    memset(initial.ls, (int)(x & 255u), SPU_LS_SIZE);
}

static void arm205(spu_context* c, unsigned kind)
{
    *c = initial;
    c->ls = c->ls_store;
    SPU__TRAMP(c) = NULL;
    memset(seen, 0, sizeof seen);
    count = diag_digest = 0;
    trigger = kind >= 16 && kind < 32 ? 1u + (kind-16u)/4u : 0;
    stop = 1u + (kind & 3u);
    g_spu_direct = kind == 12 ? 0 : 1;
    memset(g_spu_stack_reset_hint, 0, sizeof g_spu_stack_reset_hint);
    if (kind >= 1 && kind <= 10)
        g_spu_stack_reset_hint[((initial.pc >> 2) + kind) & 1023u] = 1;
    if (kind == 13) c->steps = 0;
    if (kind == 14) c->event_mask = c->event_status = c->int_enable = 1;
    if (kind == 15) c->event_mask = c->event_status = 1;
}

static int verify205(void)
{
    unsigned rows = 0, fallback = 0, commands = 0;
    capture = 1;
    for (unsigned i = 0; i < sizeof sites / sizeof sites[0]; ++i) {
        const dispatch_site205* s = sites + i;
        for (unsigned k = 0; k < 256; ++k) {
            seed205(s, k);
            arm205(&a, k % 32);
            s->old(&a);
            const unsigned n = count, watches = diag_digest;
            event205 ref[5];
            memcpy(ref, seen, sizeof ref);
            void (*resume)(spu_context*) = SPU__TRAMP(&a);
            arm205(&b, k % 32);
            s->now(&b);
            REQUIRE205(watches == diag_digest && resume == SPU__TRAMP(&b) && n == count && !memcmp(seen, ref, sizeof ref));
            if (resume) ++fallback;
            else {
                REQUIRE205(n && seen[n-1].pc == s->cmd && seen[n-1].ch == MFC_Cmd);
                ++commands;
            }
            a.ls = b.ls = NULL;
            REQUIRE205(!memcmp(&a, &b, sizeof a));
            ++rows;
        }
    }
    REQUIRE205(fallback && commands);
    printf("DISPATCH205 sites=%zu rows=%u fallback=%u commands=%u mode=%d diffs=0\n",
           sizeof sites/sizeof sites[0],rows,fallback,commands,gt6_dispatch205);
    return gt6_dispatch205 == 1 ? 0 : 3;
}
static int screen205(void)
{
    const unsigned calls = 32768;
    for (unsigned i = 0; i < sizeof sites / sizeof sites[0]; ++i) {
        const dispatch_site205* s = sites + i;
        seed205(s, i);
        for (unsigned pair = 0; pair < 4; ++pair) {
            ULONG64 data[2];
            for (unsigned visit = 0; visit < 2; ++visit) {
                unsigned arm = visit ^ (pair & 1u);
                gt6_dispatch205 = (int)arm;
                arm205(&a, 0);
                ULONG64 t, u;
                REQUIRE205(QueryThreadCycleTime(GetCurrentThread(), &t));
                for (unsigned k = 0; k < calls; ++k) {
                    a.pc = s->first;
                    s->now(&a);
                }
                REQUIRE205(QueryThreadCycleTime(GetCurrentThread(), &u));
                REQUIRE205(a.pc == s->cmd && !SPU__TRAMP(&a));
                if (!visit) b = a;
                else REQUIRE205(!memcmp(&a, &b, sizeof a));
                data[arm] = u - t;
            }
            printf("DISPATCH205 cmd=%05X pair=%u n=%u a=%llu b=%llu folded=%u\n",
                   s->cmd, pair, calls, data[0], data[1], (s->cmd-s->first)/4-1);
        }
    }
    return 0;
}
int main(int argc, char** argv)
{
    if (argc == 1) return verify205();
    if (argc == 2 && !strcmp(argv[1], "--bench-205")) return screen205();
    return 2;
}
