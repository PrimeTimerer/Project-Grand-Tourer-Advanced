#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gt6_img236_0190.h"
#include "spu_helpers.h"

volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
int g_spu_ls_watch_n;

void spu_overlay_note_ls_write(spu_context* ctx, uint32_t address, uint32_t size)
{
    ctx->dcache_residency = ctx->dcache_residency * 31u + address + size;
}

void spu_ls_watch_slow(uint32_t address, int write, const uint8_t* bytes, uint32_t pc, uint32_t lr)
{
    (void)address; (void)write; (void)bytes; (void)pc; (void)lr;
}

struct entry {
    const char* name;
    void (*run)(spu_context*);
    uint32_t pc;
};

#include "img236_0185.inc"

static spu_context initial, baseline, candidate;
static uint8_t external_a[SPU_LS_SIZE], external_b[SPU_LS_SIZE];
static uint32_t rng = 0xa19042efu;
static volatile uint32_t screen_sink;

static uint32_t next_word(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void arm(int enabled)
{
    __atomic_store_n(&g_gt6_spu_img236_fast, 1, __ATOMIC_RELAXED);
    __atomic_store_n(&g_gt6_img236_copy_0190, enabled, __ATOMIC_RELAXED);
}

static void setup(spu_context* ctx, uint8_t* external)
{
    memcpy(ctx, &initial, sizeof *ctx);
    ctx->ls = external ? external : ctx->ls_store;
    if (external) memcpy(external, initial.ls_store, SPU_LS_SIZE);
    SPU__TRAMP(ctx) = NULL;
}

static void mark_code(uint32_t address)
{
    const uint32_t page = address >> SPU_CODE_PAGE_SHIFT;
    initial.resident_code_pages[page >> 6] |= UINT64_C(1) << (page & 63u);
}

static uint32_t seed(unsigned vector)
{
    for (unsigned reg = 0; reg < 128u; ++reg)
        for (unsigned lane = 0; lane < 4u; ++lane)
            initial.gpr[reg]._u32[lane] = next_word();
    memset(initial.resident_code_pages, 0, sizeof initial.resident_code_pages);
    initial.pc = entries[0].pc;
    initial.steps = vector & 1u;
    initial.int_enable = (vector >> 1) & 1u;
    initial.event_mask = initial.event_status = (vector >> 2) & 1u;
    initial.dcache_residency = next_word();
    uint32_t d = 0x7ff0u + (vector & 12u);
    uint32_t s = 0x17ff0u + ((vector >> 2) & 12u);
    uint32_t count = 2u + next_word() % 62u;
    uint32_t expected = count - 1u;
    g_spu_ls_watch_n = 0;
    switch (vector & 15u) {
    case 0: d = s + 4u; expected = 0; break;
    case 1: s = d + 128u; expected = 0; break;
    case 2: d = SPU_LS_SIZE - 128u; expected = 0; break;
    case 3: s = SPU_LS_SIZE - 128u; expected = 0; break;
    case 4: mark_code(d + 16u); expected = 0; break;
    case 5: mark_code(s + 16u); expected = 0; break;
    case 6: ++d; expected = 0; break;
    case 7: ++s; expected = 0; break;
    case 8: g_spu_ls_watch_n = 1; expected = 0; break;
    case 9: count = 1; expected = 0; break;
    case 10: d = SPU_LS_SIZE - count * 132u; break;
    case 11: s = SPU_LS_SIZE - count * 128u; break;
    case 12: mark_code(0x25a00u); break;
    case 13: initial.gpr[55]._u32[0] = UINT32_MAX - count / 2u; break;
    default:
        d = next_word() & 0x0fffcu;
        s = 0x20000u + (next_word() & 0x0fffcu);
        break;
    }
    initial.gpr[52]._u32[0] = d;
    initial.gpr[53]._u32[0] = s;
    initial.gpr[56]._u32[0] = initial.gpr[55]._u32[0] + count;
    return expected;
}

static int differential(void)
{
    uint32_t admitted = 0, iterations = 0;
    const unsigned vectors = 8192u;
    for (unsigned vector = 0; vector < vectors; ++vector) {
        const uint32_t expected = seed(vector);
        const int external = (vector & 16u) != 0;
        setup(&candidate, external ? external_b : NULL);
        arm(1);
        u128* r = candidate.gpr;
        const uint32_t skipped = gt6_img236_prefix190(&candidate, r + 52, r + 53, r + 55, r[56], r[57]);
        if (skipped != expected) {
            fprintf(stderr, "IMG236_0190 vector=%u PREFIX=%u EXPECTED=%u\n", vector, skipped, expected);
            return 1;
        }
        admitted += skipped != 0;
        iterations += skipped;
        setup(&baseline, external ? external_a : NULL);
        setup(&candidate, external ? external_b : NULL);
        arm(0);
        entries[0].run(&baseline);
        arm(1);
        entries[0].run(&candidate);
        if (memcmp(baseline.gpr, candidate.gpr, sizeof baseline.gpr) ||
            memcmp(baseline.ls, candidate.ls, SPU_LS_SIZE) ||
            baseline.dcache_residency != candidate.dcache_residency ||
            baseline.pc != candidate.pc || baseline.steps != candidate.steps ||
            baseline.int_enable != candidate.int_enable || baseline.event_status != candidate.event_status ||
            SPU__TRAMP(&baseline) != SPU__TRAMP(&candidate)) {
            fprintf(stderr, "IMG236_0190 vector=%u PREFIX=%u BIT_DIFFS>0\n", vector, skipped);
            return 1;
        }
    }
    printf("IMG236_0190 PC=%s VECTORS=%u ADMITTED=%u PREFIX_ITER=%u GPRS=128 LS_BYTES=%u BIT_DIFFS=0\n",
        entries[0].name, vectors, admitted, iterations, SPU_LS_SIZE);
    return 0;
}

static uint32_t digest(const spu_context* ctx)
{
    uint32_t hash = ctx->pc;
    for (uint32_t i = 0; i < SPU_LS_SIZE; ++i)
        hash = (hash ^ ctx->ls[i]) * 16777619u;
    for (unsigned reg = 0; reg < 128u; ++reg)
        for (unsigned lane = 0; lane < 4u; ++lane)
            hash = (hash ^ ctx->gpr[reg]._u32[lane]) * 16777619u;
    return hash;
}

static int screen(void)
{
    const uint32_t calls = 30000u, iterations = 8u;
    const ULONGLONG deadline = GetTickCount64() + 10000u;
    (void)seed(12);
    const uint32_t dest = 0x32004u, source = 0x3400cu;
    for (unsigned pair = 0; pair < 4u; ++pair) {
        uint32_t reference = 0;
        for (unsigned side = 0; side < 2u; ++side) {
            const int fast = (int)((pair + side) & 1u);
            setup(&candidate, NULL);
            arm(fast);
            ULONG64 begin, end;
            if (!QueryThreadCycleTime(GetCurrentThread(), &begin)) return 2;
            for (uint32_t i = 0; i < calls; ++i) {
                candidate.gpr[52]._u32[0] = dest + ((i & 3u) << 2);
                candidate.gpr[53]._u32[0] = source + ((i & 3u) << 2);
                candidate.gpr[55] = initial.gpr[55];
                candidate.gpr[56] = initial.gpr[56];
                candidate.gpr[56]._u32[0] = candidate.gpr[55]._u32[0] + iterations;
                candidate.gpr[57] = initial.gpr[57];
                entries[0].run(&candidate);
                if (!(i & 4095u) && GetTickCount64() > deadline) return 3;
            }
            if (!QueryThreadCycleTime(GetCurrentThread(), &end)) return 2;
            const uint32_t hash = digest(&candidate);
            screen_sink ^= hash;
            if (side && hash != reference) return 1;
            reference = hash;
            const uint32_t prefix = fast ? calls * (iterations - 1u) : 0;
            printf("IMG236_SCREEN0190 PAIR=%u ARM=%c C=%llu CALLS=%u LIFTED_ITER=%u COPY_ITER=%u COPY_BYTES=%u HASH=%08x\n",
                pair, 'A' + fast, end - begin, calls, calls * iterations - prefix, prefix,
                prefix * 132u, hash);
        }
    }
    return 0;
}

int main(int argc, char** argv)
{
    initial.ls = initial.ls_store;
    for (uint32_t address = 0; address < SPU_LS_SIZE; address += 4u)
        spu_ls_write32(&initial, address, next_word());
    _mm_setcsr((_mm_getcsr() & ~_MM_ROUND_MASK) | _MM_ROUND_TOWARD_ZERO);
    if (argc == 2 && strcmp(argv[1], "--screen") == 0) return screen();
    return argc == 1 ? differential() : 2;
}
