/* Standalone staged-vs-raw img224 channel-boundary differential. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
/* Keep every channel observable through the mock callback. */
#ifdef SPU_WRCH_INLINE
#undef SPU_WRCH_INLINE
#endif
#include "spu_helpers.h"
#include "gt6_img224_0195.h"

#ifndef SPU_DIRECT_TAILCALLS
#error Compile this fixture with SPU_DIRECT_TAILCALLS.
#endif
#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];

enum { COMMAND200 = 0x7624, CONTINUE200 = 0x7634, CHANNELS200 = 4 };
enum { NO_FAULT200, IRQ200, RESET200, STEPS200, DIRECT200 };
typedef void (*tag_fn200)(spu_context*);
typedef struct { uint32_t pc, channel; u128 value; } tag_event200;

static tag_event200 trace200[CHANNELS200];
static unsigned trace_n200, fault200, fault_at200, recording200;
static unsigned entries200[CHANNELS200 + 1];
static SPU_THREAD_LOCAL int gt6_img224_tag_0200_mode = -1;

#include "../../src/gt6_img224_scope_0200.h"

static void tag_entry200(uint32_t pc)
{
#ifdef GT6_TAG_SCREEN200
    (void)pc;
#else
    ++entries200[(pc - COMMAND200) / 4u];
#endif
}

static void gate200(spu_context* ctx, unsigned kind, uint32_t next)
{
    switch (kind) {
    case IRQ200: ctx->int_enable = ctx->event_status = ctx->event_mask = 1; break;
    case RESET200: g_spu_stack_reset_hint[(next >> 2) & 1023u] = 1; break;
    case STEPS200: ctx->steps = 0; break;
    case DIRECT200: g_spu_direct = 0; break;
    }
}

static void record200(spu_context* ctx, uint32_t channel, u128 value)
{
    if (!recording200) return;
    if (trace_n200 >= CHANNELS200) abort();
    tag_event200* const event = &trace200[trace_n200++];
    event->pc = ctx->pc;
    event->channel = channel;
    event->value = value;
    if (trace_n200 == fault_at200) gate200(ctx, fault200, ctx->pc + 4u);
}

__declspec(noinline) void spu_wrch(spu_context* ctx, uint32_t channel, u128 value)
{
    record200(ctx, channel, value);
    switch (channel) {
    case MFC_Cmd:
        ctx->ls[0] ^= (uint8_t)value._u32[0];
        break;
    case MFC_WrTagMask:
        ctx->mfc_tag_mask = value._u32[0];
        break;
    case MFC_WrTagUpdate:
        ctx->mfc_tag_status = ctx->mfc_tag_mask ^ value._u32[0];
        break;
    default: abort();
    }
}

__declspec(noinline) u128 spu_rdch(spu_context* ctx, uint32_t channel)
{
    if (channel != MFC_RdTagStat) abort();
    const u128 value = spu_splat_u32(ctx->mfc_tag_status);
    record200(ctx, channel, value);
    return value;
}

#include "tag200.inc"

static const tag_fn200 blocks200[][CHANNELS200 + 1] = {
    {tag_raw200_7624, tag_raw200_7628, tag_raw200_762c, tag_raw200_7630, tag_raw200_7634},
    {tag_staged200_7624, tag_staged200_7628, tag_staged200_762c, tag_staged200_7630, tag_staged200_7634}
};

static spu_context seed200, ctx200;

static void init200(unsigned row)
{
    memset(&seed200, 0, sizeof seed200);
    seed200.steps = 1;
    seed200.host_depth = 1;
    seed200.pc = COMMAND200;
    seed200.gpr[0]._u32[0] = 0x9000;
    for (unsigned i = 0; i < 4; ++i) {
        seed200.gpr[2]._u32[i] = row * 13u + i;
        seed200.gpr[3]._u32[i] = row * 17u + i;
        seed200.gpr[7]._u32[i] = row * 19u + i;
        seed200.gpr[8]._u32[i] = row * 23u + i;
    }
    seed200.gpr[7]._u32[0] = row & 1u ? 0x22u : 0x40u;
}

static void arm200(unsigned mode)
{
    memcpy(&ctx200, &seed200, sizeof ctx200);
    ctx200.ls = ctx200.ls_store;
    SPU__TRAMP(&ctx200) = NULL;
    g_spu_direct = 1;
    gt6_img224_tag_0200_mode = (int)mode;
    trace_n200 = fault200 = fault_at200 = 0;
    memset(trace200, 0, sizeof trace200);
    memset(entries200, 0, sizeof entries200);
    memset(g_spu_stack_reset_hint, 0, sizeof g_spu_stack_reset_hint);
}

typedef struct {
    tag_event200 trace[CHANNELS200];
    u128 gpr3;
    uint32_t first_pc, final_pc, first_count, final_count, trampoline;
    uint32_t first_steps, first_event_status, first_irq, first_direct;
    uint32_t tag_mask, tag_status, int_enable, completed, folded_entries;
    uint8_t memory;
} tag_result200;

static void run200(tag_result200* out, unsigned staged, unsigned mode,
                   unsigned fault, unsigned after, unsigned reset_target)
{
    arm200(mode);
    fault200 = fault;
    fault_at200 = after;
    if (!after) gate200(&ctx200, fault, reset_target);
    blocks200[staged][0](&ctx200);
    out->first_pc = ctx200.pc;
    out->first_count = trace_n200;
    out->first_steps = ctx200.steps;
    out->first_event_status = ctx200.event_status;
    out->first_irq = ctx200.int_enable;
    out->first_direct = (uint32_t)g_spu_direct;
    tag_fn200 resume = SPU__TRAMP(&ctx200);
    if (resume) {
        out->trampoline = UINT32_MAX;
        for (unsigned i = 1; i <= CHANNELS200; ++i)
            if (resume == blocks200[staged][i]) out->trampoline = COMMAND200 + i * 4u;
        if (out->trampoline != ctx200.pc) abort();
        /* Simulate service of the pending boundary, then drain its continuation. */
        ctx200.event_status = 0;
        ctx200.steps = 1;
        g_spu_direct = 1;
        fault_at200 = 0;
        memset(g_spu_stack_reset_hint, 0, sizeof g_spu_stack_reset_hint);
        SPU__TRAMP(&ctx200) = NULL;
        resume(&ctx200);
        if (SPU__TRAMP(&ctx200)) abort();
    }
    memcpy(out->trace, trace200, sizeof trace200);
    out->gpr3 = ctx200.gpr[3];
    out->final_pc = ctx200.pc;
    out->final_count = trace_n200;
    out->tag_mask = ctx200.mfc_tag_mask;
    out->tag_status = ctx200.mfc_tag_status;
    out->int_enable = ctx200.int_enable;
    out->memory = ctx200.ls[0];
    out->completed = entries200[CHANNELS200];
    out->folded_entries = entries200[1] + entries200[2] + entries200[3];
}

static int compare200(tag_result200* raw, tag_result200* actual, unsigned row, unsigned mode)
{
    const unsigned raw_work = raw->folded_entries;
    const unsigned staged_work = actual->folded_entries;
    if (raw_work != 3u || staged_work > raw_work || (!mode && staged_work != raw_work) ||
        (mode && row == 0 && staged_work)) return 0;
    actual->folded_entries = raw_work;
    if (raw->final_count != CHANNELS200 || raw->completed != 1 || raw->final_pc != 0x9000u ||
        raw->memory != (uint8_t)seed200.gpr[7]._u32[0] || !raw->int_enable) return 0;
    const uint32_t expected[] = {MFC_Cmd, MFC_WrTagMask, MFC_WrTagUpdate, MFC_RdTagStat};
    const u128 values[] = {seed200.gpr[7], seed200.gpr[8], seed200.gpr[2],
        spu_splat_u32(seed200.gpr[8]._u32[0] ^ seed200.gpr[2]._u32[0])};
    for (unsigned i = 0; i < CHANNELS200; ++i)
        if (raw->trace[i].pc != COMMAND200 + i * 4u || raw->trace[i].channel != expected[i] ||
            memcmp(&raw->trace[i].value, &values[i], sizeof(u128))) return 0;
    return memcmp(raw, actual, sizeof *raw) == 0;
}

static int differential200(void)
{
    unsigned skipped = 0, faults = 0;
    recording200 = 1;
    for (unsigned row = 0; row < 24u; ++row) {
        init200(row);
        unsigned fault = NO_FAULT200, after = 0, expected_count = CHANNELS200;
        uint32_t reset_target = 0;
        if (row && row < 17u) {
            fault = 1u + ((row - 1u) & 3u);
            after = 1u + (row - 1u) / 4u;
            expected_count = after;
        } else if (row >= 17u && row <= 20u) {
            fault = RESET200;
            expected_count = row - 16u;
            reset_target = COMMAND200 + 4u * expected_count;
        } else if (row > 20u) {
            const unsigned initial_fault[] = {IRQ200, STEPS200, DIRECT200};
            fault = initial_fault[row - 21u];
            expected_count = 1;
        }
        tag_result200 raw;
        memset(&raw, 0, sizeof raw);
        run200(&raw, 0, 0, fault, after, reset_target);
        if (raw.first_count != expected_count ||
            raw.trampoline != (fault ? COMMAND200 + 4u * expected_count : 0u)) return 1;
        faults += raw.trampoline != 0;
        for (unsigned mode = 0; mode < 2u; ++mode) {
            tag_result200 actual;
            memset(&actual, 0, sizeof actual);
            run200(&actual, 1, mode, fault, after, reset_target);
            if (!compare200(&raw, &actual, row, mode)) {
                fprintf(stderr, "TAG_0200 mismatch row=%u mode=%u\n", row, mode);
                return 1;
            }
            if (mode) skipped += 3u - (entries200[1] + entries200[2] + entries200[3]);
        }
    }
    if (faults != 23u || !skipped) return 1;
    printf("TAG_0200 VECTORS=48 FALLBACKS=%u SKIPPED_ENTRIES=%u DIFFS=0\n", faults, skipped);
    return 0;
}

static int bench200(void)
{
    enum { CALLS = 300000 };
    recording200 = 0;
    init200(0);
    for (unsigned pair = 0; pair < 4u; ++pair)
        for (unsigned side = 0; side < 2u; ++side) {
            const unsigned mode = (pair + side) & 1u;
            arm200(mode);
            ULONG64 begin, end;
            if (!QueryThreadCycleTime(GetCurrentThread(), &begin)) return 2;
            for (unsigned i = 0; i < CALLS; ++i) {
                ctx200.pc = COMMAND200;
                tag_staged200_7624(&ctx200);
            }
            if (!QueryThreadCycleTime(GetCurrentThread(), &end)) return 2;
#ifdef GT6_TAG_SCREEN200
            /* Entry-count stores would artificially favor the folded path.
             * Work below is derived from the separate PC differential. */
            const unsigned entries = mode ? 0 : 3u * CALLS;
            if (SPU__TRAMP(&ctx200) || ctx200.pc != 0x9000u ||
                ctx200.gpr[3]._u32[0] != (ctx200.gpr[8]._u32[0] ^ ctx200.gpr[2]._u32[0])) return 1;
#else
            const unsigned entries = entries200[1] + entries200[2] + entries200[3];
            if (SPU__TRAMP(&ctx200) || entries != (mode ? 0 : 3 * CALLS) ||
                entries200[CHANNELS200] != CALLS || ctx200.pc != 0x9000u) return 1;
#endif
            printf("TAG_0200 PAIR=%u MODE=%u QTC=%llu CALLS=%u INTERIOR_ENTRIES=%u\n",
                pair, mode, (unsigned long long)(end - begin), (unsigned)CALLS, entries);
        }
    return 0;
}

int main(int argc, char** argv)
{
    if (argc == 1) return differential200();
    if (argc == 2 && !strcmp(argv[1], "--bench")) return bench200();
    return 2;
}
