/* Generate img224_args_0195.inc for one lift with prepare_img224_0195.py. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "spu_helpers.h"
#include "gt6_img224_0195.h"

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];

typedef struct {
    uint32_t pc, channel;
    u128 value;
} event224;

static unsigned record224, observed224, fault224, fault_at224;
static event224 write224[5];
static spu_context seed224, a224, b224;
static uint32_t rng224 = 0x22407604u;

static uint32_t random224(void)
{
    rng224 ^= rng224 << 13;
    rng224 ^= rng224 >> 17;
    rng224 ^= rng224 << 5;
    return rng224;
}

/* Model the channel boundary. A command can mutate LS, while the selected
 * argument callbacks can change a gate before the following transfer. */
__declspec(noinline) void spu_wrch(spu_context* ctx, uint32_t channel, u128 value)
{
    const uint32_t v = value._u32[0];
    if (record224) {
        if (observed224 >= sizeof write224 / sizeof write224[0]) abort();
        event224* const event = &write224[observed224++];
        event->pc = ctx->pc;
        event->channel = channel;
        event->value = value;
        if (observed224 == fault_at224) {
            switch (fault224) {
            case 1: g_spu_direct = 0; break;
            case 2: ctx->steps = 0; break;
            case 3: ctx->int_enable = ctx->event_status = ctx->event_mask = 1; break;
            case 4: g_spu_stack_reset_hint[((ctx->pc + 4u) >> 2) & 1023u] = 1; break;
            }
        }
    }
    switch (channel) {
    case MFC_LSA: ctx->mfc_lsa = v; break;
    case MFC_EAL: ctx->mfc_eal = v; break;
    case MFC_Size: ctx->mfc_size = v; break;
    case MFC_TagID: ctx->mfc_tag = v; break;
    case MFC_Cmd:
        ctx->ls[ctx->mfc_lsa & SPU_LS_MASK] ^= (uint8_t)v;
        break;
    default: abort();
    }
}

#include "img224_args_0195.inc"

static void init224(unsigned row)
{
    memset(&seed224, 0, sizeof seed224);
    seed224.pc = DMA_TEST_FIRST;
    seed224.steps = 1;
    for (unsigned reg = 0; reg < 128u; ++reg)
        for (unsigned lane = 0; lane < 4u; ++lane)
            seed224.gpr[reg]._u32[lane] = random224();
    for (unsigned off = 0; off < SPU_LS_SIZE; off += 4u) {
        const uint32_t value = random224();
        memcpy(seed224.ls_store + off, &value, sizeof value);
    }
    seed224.gpr[DMA_TEST_CMD_REG]._u32[0] = (row & 1u) ? 0x22u : 0x40u;
}

static void copied224(spu_context* ctx)
{
    memcpy(ctx, &seed224, sizeof *ctx);
    ctx->ls = ctx->ls_store;
    SPU__TRAMP(ctx) = NULL;
}

static void arm224(spu_context* ctx, unsigned kind)
{
    copied224(ctx);
    memset(g_spu_stack_reset_hint, 0, sizeof g_spu_stack_reset_hint);
    g_spu_direct = 1;
    observed224 = fault224 = fault_at224 = 0;
    memset(write224, 0, sizeof write224);
    if (kind >= 1u && kind <= 8u)
        g_spu_stack_reset_hint[((DMA_TEST_FIRST + 4u * kind) >> 2) & 1023u] = 1;
    else if (kind >= 9u && kind <= 24u) {
        fault224 = 1u + ((kind - 9u) & 3u);
        fault_at224 = 1u + ((kind - 9u) >> 2);
    } else if (kind == 25u) {
        g_spu_direct = 0;
    } else if (kind == 26u) {
        ctx->steps = 0;
    } else if (kind == 27u) {
        ctx->int_enable = ctx->event_status = ctx->event_mask = 1;
    } else if (kind == 28u) {
        ctx->event_status = ctx->event_mask = 1;
    }
}

static int differential224(void)
{
    unsigned total = 0, fallbacks = 0;
    enum { cases = 1024 };
    record224 = 1;
    for (unsigned row = 0; row < cases; ++row) {
        init224(row);
        const unsigned kind = row % 29u;
        arm224(&a224, kind);
        DMA_TEST_ORIGINAL(&a224);
        const unsigned count = observed224;
        void (*const trampoline)(spu_context*) = SPU__TRAMP(&a224);
        event224 reference[5];
        memcpy(reference, write224, sizeof reference);

        arm224(&b224, kind);
        dma_candidate_0195(&b224);
        if (observed224 != count || trampoline != SPU__TRAMP(&b224) ||
            memcmp(reference, write224, sizeof reference)) {
            fprintf(stderr, "IMG%u_ARGS_0195 row=%u transition or channel mismatch\n", DMA_TEST_IMAGE, row);
            return 1;
        }
        a224.ls = b224.ls = NULL;
        if (memcmp(&a224, &b224, sizeof a224)) {
            fprintf(stderr, "IMG%u_ARGS_0195 row=%u context or LS mismatch\n", DMA_TEST_IMAGE, row);
            return 1;
        }
        if (!kind || kind == 28u) {
            const uint32_t expected[] = {MFC_LSA, MFC_EAL, MFC_Size, MFC_TagID, MFC_Cmd};
            if (count != sizeof expected / sizeof expected[0]) return 1;
            for (unsigned i = 0; i < count; ++i)
                if (reference[i].pc != DMA_TEST_CMD - 16u + i * 4u || reference[i].channel != expected[i])
                    return 1;
        }
        total += count;
        fallbacks += trampoline != NULL;
    }
    printf("IMG%u_ARGS_0195 VECTORS=%u WRCH=%u FALLBACKS=%u MODE=%d DIFFS=0\n",
           DMA_TEST_IMAGE, (unsigned)cases, total, fallbacks, DMA_TEST_MODE);
    return 0;
}

static int screen224(void)
{
    const unsigned calls = 30000u;
    const ULONGLONG deadline = GetTickCount64() + 10000u;
    init224(1);
    record224 = 0;
    for (unsigned pair = 0; pair < 4u; ++pair) {
        for (unsigned side = 0; side < 2u; ++side) {
            const int enabled = (int)((pair + side) & 1u);
            DMA_TEST_MODE = enabled;
            arm224(&a224, 0);
            ULONG64 begin, end;
            if (!QueryThreadCycleTime(GetCurrentThread(), &begin)) return 2;
            for (unsigned call = 0; call < calls; ++call) {
                a224.pc = DMA_TEST_FIRST;
                dma_candidate_0195(&a224);
                if (!(call & 2047u) && GetTickCount64() > deadline) return 3;
            }
            if (!QueryThreadCycleTime(GetCurrentThread(), &end)) return 2;
            if (a224.pc != DMA_TEST_CMD || SPU__TRAMP(&a224)) return 1;
            if (!side) memcpy(&b224, &a224, sizeof b224);
            else if (memcmp(&a224, &b224, sizeof a224)) return 1;
            printf("IMG%u_SCREEN0195 PAIR=%u ARM=%c CYCLES=%llu CALLS=%u FOLDED_TRANSFERS=%u\n",
                   DMA_TEST_IMAGE, pair, 'A' + enabled, end - begin, calls,
                   enabled ? DMA_TEST_FOLDS * calls : 0u);
        }
    }
    return 0;
}

int main(int argc, char** argv)
{
    if (argc == 2 && !strcmp(argv[1], "--screen")) return screen224();
    return argc == 1 ? differential224() : 2;
}
