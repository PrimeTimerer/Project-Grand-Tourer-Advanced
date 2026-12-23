/* Compile with the lifted SPU flags and the extracted, spliced 6688 body. */
#include <windows.h>
#include <stdio.h>
#include "gt6_img249_fill_0190.h"

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
int g_spu_ls_watch_n;
uint8_t g_spu_stack_reset_hint[1024];
static unsigned finishes;
static spu_context a, b;

void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}
void spu_overlay_note_ls_write(spu_context* ctx, uint32_t address, uint32_t size)
{
    ctx->dcache_residency += address + size;
}
void spu_ls_watch_slow(uint32_t addr, int write, const uint8_t* bytes, uint32_t pc, uint32_t lr)
{
    (void)addr; (void)write; (void)bytes; (void)pc; (void)lr;
}

static void finish_fill190(spu_context* ctx) { (void)ctx; ++finishes; }
#include "img249_fill_0190.inc"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "fill line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static void reset_fill190(spu_context* ctx, uint32_t address, uint32_t count, uint32_t seed)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->ls = ctx->ls_store;
    ctx->pc = 0x6688u;
    ctx->steps = 1;
    for (unsigned i = 0; i < SPU_LS_SIZE; ++i)
        ctx->ls[i] = (uint8_t)(i * 37u + (i >> 4u) + seed);
    for (unsigned r = 0; r < 128; ++r)
        for (unsigned lane = 0; lane < 4u; ++lane)
            ctx->gpr[r]._u32[lane] = seed + r * 29u + lane * 0x10000001u;
    ctx->gpr[4]._u32[0] = address;
    ctx->gpr[5]._u32[0] = count;
    ctx->gpr[6]._u32[0] = seed;
    SPU__TRAMP(ctx) = NULL;
}

static void call_fill190(spu_context* ctx, int enable)
{
    gt6_img249_fill_mode = enable;
    finishes = 0;
    run_fill190(ctx);
    if (SPU__TRAMP(ctx)) SPU__TRAMP(ctx)(ctx);
    CHECK(finishes == 1);
}

static void screen_fill190(int enable)
{
    enum { COUNT = 257, RUNS = 4096 };
    ULONG64 start, end;
    reset_fill190(&a, 0x1000u, COUNT, 0xfffe7200u);
    const u128 g4 = a.gpr[4], g5 = a.gpr[5], g6 = a.gpr[6];
    gt6_img249_fill_mode = enable;
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &start));
    for (unsigned i = 0; i < RUNS; ++i) {
        a.gpr[4] = g4;
        a.gpr[5] = g5;
        a.gpr[6] = g6;
        run_fill190(&a);
    }
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &end));
    printf("fill enabled=%d calls=%u words=%u prefix_vectors=%u cycles=%llu\n",
        enable, (unsigned)RUNS, (unsigned)(COUNT * RUNS),
        enable ? (unsigned)((COUNT - 1u) * RUNS / 4u) : 0u,
        (unsigned long long)(end - start));
}

int main(int argc, char** argv)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    if (argc == 2 && strcmp(argv[1], "--screen") == 0) {
        for (unsigned i = 0; i < 4u; ++i) {
            screen_fill190(0);
            screen_fill190(1);
            screen_fill190(1);
            screen_fill190(0);
        }
        return 0;
    }

    unsigned cases190 = 0;
    for (unsigned n = 1; n <= 129u; ++n)
        for (unsigned variant = 0; variant < 8u; ++variant) {
            const uint32_t address = variant < 4u ? 0xff0u + variant * 4u :
                SPU_LS_SIZE - 4u * n + (variant - 4u) * 4u;
            reset_fill190(&a, address, n, UINT32_MAX - 19u * n);
            reset_fill190(&b, address, n, UINT32_MAX - 19u * n);
            call_fill190(&a, 0);
            call_fill190(&b, 1);
            CHECK(memcmp(a.ls, b.ls, SPU_LS_SIZE) == 0);
            CHECK(memcmp(a.gpr, b.gpr, sizeof(a.gpr)) == 0);
            CHECK(a.pc == b.pc && SPU__TRAMP(&a) == SPU__TRAMP(&b));
            CHECK(a.dcache_residency == b.dcache_residency);
            ++cases190;
        }
    reset_fill190(&b, 0x1001u, 12u, 0);
    CHECK(gt6_img249_fill_prefix(&b) == 0u);
    reset_fill190(&b, 0x1000u, 12u, 0);
    g_spu_ls_rdiag = 1;
    CHECK(gt6_img249_fill_prefix(&b) == 0u);
    g_spu_ls_rdiag = 0;
    g_spu_ls_wdiag = 1;
    CHECK(gt6_img249_fill_prefix(&b) == 0u);
    g_spu_ls_wdiag = 0;
    b.resident_code_pages[0] = UINT64_C(1) << (0x1000u >> SPU_CODE_PAGE_SHIFT);
    CHECK(gt6_img249_fill_prefix(&b) == 0u);
    b.resident_code_pages[0] = 0;
    CHECK(gt6_img249_fill_prefix(&b) == 11u);
    printf("fill cases=%u ls_diff=0 gpr_diff=0 refusal_checks=4\n", cases190);
    return 0;
}
