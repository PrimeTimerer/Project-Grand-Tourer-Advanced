#include <windows.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "spu_context.h"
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
static uint32_t rng = 0xfac11bb5u;
static volatile uint32_t sink;

static uint32_t lane(void)
{
    static const uint32_t edges[] = {
        0, 1, UINT32_MAX, 0x80000000u, 0x007fffffu, 0x00800000u, 0x7f7fffffu,
        0x7fffffffu, 0xff7fffffu, 0x7f800000u, 0xff800000u, 0x3f800000u, 0xbf800000u
    };
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return (rng & 3u) ? rng : edges[(rng >> 2) % (sizeof edges / sizeof edges[0])];
}

static void seed(const struct entry* entry, unsigned sample)
{
    for (unsigned r = 0; r < 128; ++r)
        for (unsigned w = 0; w < 4; ++w)
            initial.gpr[r]._u32[w] = lane();
    initial.pc = entry->pc;
    initial.steps = sample & 1u;
    initial.int_enable = (sample >> 1) & 1u;
    initial.event_status = initial.event_mask = (sample >> 2) & 1u;
    initial.gpr[1]._u32[0] = sample % 8u ? lane() : 0x3fffdu;
    if (entry->pc == 0x25a00u)
        initial.gpr[56]._u32[0] = initial.gpr[55]._u32[0] + 1u + sample % 4u;
    memset(initial.resident_code_pages, sample % 8u ? 0 : 0xff, sizeof initial.resident_code_pages);
    for (unsigned q = 0; q < 32; ++q) {
        uint32_t address = initial.gpr[q]._u32[0] & (SPU_LS_MASK & ~15u);
        for (unsigned word = 0; word < 16; word += 4)
            spu_ls_write32(&initial, address + word, lane());
    }
}

static void setup(spu_context* ctx, uint8_t* external)
{
    memcpy(ctx, &initial, sizeof *ctx);
    ctx->ls = external ? external : ctx->ls_store;
    if (external)
        memcpy(external, initial.ls_store, SPU_LS_SIZE);
    SPU__TRAMP(ctx) = NULL;
}

static void enabled(int value)
{
    __atomic_store_n(&g_gt6_spu_img236_fast, value, __ATOMIC_RELAXED);
}

static int differential(void)
{
    for (size_t i = 0; i < sizeof entries / sizeof entries[0]; ++i) {
        const struct entry* entry = &entries[i];
        for (unsigned vector = 0; vector < 50000; ++vector) {
            seed(entry, vector);
            const int external = vector % 16u == 0;
            setup(&baseline, external ? external_a : NULL);
            setup(&candidate, external ? external_b : NULL);
            enabled(0);
            entry->run(&baseline);
            enabled(1);
            entry->run(&candidate);
            if (memcmp(baseline.gpr, candidate.gpr, sizeof baseline.gpr) ||
                memcmp(baseline.ls, candidate.ls, SPU_LS_SIZE) || baseline.pc != candidate.pc ||
                SPU__TRAMP(&baseline) != SPU__TRAMP(&candidate) ||
                baseline.dcache_residency != candidate.dcache_residency) {
                fprintf(stderr, "%s vector=%u BIT_DIFFS>0\n", entry->name, vector);
                return 1;
            }
        }
        printf("IMG236 PC=%s VECTORS=50000 GPRS=128 LS_BYTES=262144 BIT_DIFFS=0\n", entry->name);
        fflush(stdout);
    }
    return 0;
}

static int benchmark(void)
{
    static const int order[] = {0, 1, 1, 0, 0, 1, 1, 0};
    const unsigned calls = 180000;
    const ULONGLONG start_ms = GetTickCount64();
    for (size_t i = 0; i < sizeof entries / sizeof entries[0]; ++i) {
        const struct entry* entry = &entries[i];
        seed(entry, 5);
        initial.gpr[52]._u32[0] = 0x32000;
        initial.gpr[53]._u32[0] = 0x34000;
        initial.steps = 1;
        initial.int_enable = initial.event_status = 0;
        for (size_t pass = 0; pass < sizeof order / sizeof order[0]; ++pass) {
            setup(&candidate, NULL);
            enabled(order[pass]);
            ULONG64 start, end;
            if (!QueryThreadCycleTime(GetCurrentThread(), &start))
                return 2;
            for (unsigned n = 0; n < calls; ++n) {
                if (entry->pc == 0x25a00u) {
                    candidate.gpr[52] = initial.gpr[52];
                    candidate.gpr[53] = initial.gpr[53];
                    candidate.gpr[55] = initial.gpr[55];
                    candidate.gpr[56] = initial.gpr[56];
                }
                entry->run(&candidate);
                if (!(n & 4095u) && GetTickCount64() - start_ms >= 54000u)
                    return 3;
            }
            if (!QueryThreadCycleTime(GetCurrentThread(), &end))
                return 2;
            sink ^= candidate.pc ^ candidate.gpr[3]._u32[0];
            printf("IMG236 PC=%s PASS=%zu FAST=%d CALLS=%u ITERATIONS=%u CYCLES=%" PRIu64 "\n",
                   entry->name, pass, order[pass], calls, calls * (entry->pc == 0x25a00u ? 2u : 1u),
                   (uint64_t)(end - start));
            fflush(stdout);
        }
    }
    return 0;
}

int main(int argc, char** argv)
{
    initial.ls = initial.ls_store;
    for (unsigned address = 0; address < SPU_LS_SIZE; address += 4)
        spu_ls_write32(&initial, address, lane());
    _mm_setcsr((_mm_getcsr() & ~_MM_ROUND_MASK) | _MM_ROUND_TOWARD_ZERO);
    if (argc == 2 && strcmp(argv[1], "--bench") == 0)
        return benchmark();
    return argc == 1 ? differential() : 2;
}
