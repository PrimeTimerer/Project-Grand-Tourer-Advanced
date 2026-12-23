/* Generate img249_producer_0192.inc using prepare_producer_0192.py.
 * Compile with the shipped SPU's x86 AVX2/FMA and RZ flags. */
#include <windows.h>
#include <stdio.h>
#include "gt6_img249_producer_0192.h"

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
int g_spu_ls_watch_n;
uint8_t g_spu_stack_reset_hint[1024];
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

static unsigned producer_admitted;
#include "img249_producer_0192.inc"

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "producer line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)
static spu_context seed, a, b;
static uint32_t prng = 0x192f50u;

static uint32_t producer_random(void)
{
    prng ^= prng << 13;
    prng ^= prng >> 17;
    prng ^= prng << 5;
    return prng;
}

static void producer_seed(uint32_t count, unsigned kind)
{
    static const uint32_t edge[] = {
        0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u,
        0x00800000u, 0x80800000u, 0x007fffffu, 0x7f7fffffu,
        0x7f800000u, 0xff800000u, 0x7fc00000u, 0x3f800000u
    };
    const uint32_t base = kind == 3u ? 0x3fff0u : 0x20000u;
    memset(&seed, 0, sizeof(seed));
    seed.ls = seed.ls_store;
    seed.pc = 0x12F50u;
    seed.host_depth = producer_random() & 1u;
    seed.steps = 1;
    seed.image_id = 249;
    for (unsigned r = 0; r < 128u; ++r) {
        for (unsigned lane = 0; lane < 4u; ++lane) {
            const uint32_t v = producer_random();
            seed.gpr[r]._u32[lane] = kind == 1u ?
                edge[v % (sizeof edge / sizeof *edge)] :
                (v & 0x807fffffu) | ((120u + (v % 10u)) << 23);
        }
    }
    for (unsigned i = 0; i < count + 3u; ++i) {
        u128 value;
        for (unsigned lane = 0; lane < 4u; ++lane) {
            const uint32_t v = producer_random();
            value._u32[lane] = kind == 1u ? edge[v % (sizeof edge / sizeof *edge)] :
                (v & 0x807fffffu) | ((120u + (v % 10u)) << 23);
        }
        spu_ls_write128(&seed, base + i * 16u, value);
    }
    seed.gpr[0]._u32[0] = 0x9A38u;
    seed.gpr[2]._u32[0] = base;
    seed.gpr[4]._u32[0] = count;
    seed.gpr[14] = spu_splat_u32(0x00010203);
    seed.gpr[15] = spu_splat_u32(0x04050607);
    seed.gpr[16] = spu_splat_u32(0x08090a0b);
    seed.gpr[18]._u32[0] = base + 32u;
    if (kind == 2u) seed.gpr[14]._u32[1] ^= 1u;
    if (kind == 4u) seed.gpr[18]._u32[0] += 16u;
    if (kind == 5u) {
        const unsigned page = base >> SPU_CODE_PAGE_SHIFT;
        seed.resident_code_pages[page >> 6] = UINT64_C(1) << (page & 63u);
    }
    if (kind == 6u) seed.irq_frame = &seed;
}

static void producer_copy(spu_context* dst)
{
    memcpy(dst, &seed, sizeof seed);
    dst->ls = dst->ls_store;
}

static void producer_cases(void)
{
    const char* e = getenv("GT6_PRODUCER_0192");
    const int enabled = !(e && !strcmp(e, "0"));
    for (unsigned i = 0; i < 1400u; ++i) {
        const unsigned kind = i % 7u;
        const uint32_t count = i < 840u ? 1u + i / 7u : 4u;
        producer_seed(count, kind);
        producer_copy(&a);
        producer_copy(&b);
        _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
        SPU__TRAMP(&a) = NULL;
        producer_lifted(&a);
        const unsigned fp = _mm_getcsr();
        void (*const trampoline)(spu_context*) = SPU__TRAMP(&a);
        _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
        SPU__TRAMP(&b) = NULL;
        const unsigned prev = producer_admitted;
        producer_staged(&b);
        CHECK(producer_admitted == prev + (unsigned)(enabled && kind < 2u && count == 4u));
        CHECK(fp == _mm_getcsr() && trampoline == SPU__TRAMP(&b));
        a.ls = b.ls = NULL;
        CHECK(!memcmp(&a, &b, sizeof a));
    }
    printf("pc=12F50 cases=1400 admitted=%u mismatches=0\n", producer_admitted);
}

static void producer_cycles(void)
{
    static const unsigned lengths[] = {4, 16, 64, 199};
    for (unsigned i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
        const unsigned count = lengths[i], runs = 8192;
        const size_t ls_bytes = (count + 3u) * 16u;
        producer_seed(count, 0);
        producer_copy(&a);
        const unsigned prev = producer_admitted;
        ULONG64 start, end;
        _mm_setcsr(SPU_MXCSR_RZFZ);
        CHECK(QueryThreadCycleTime(GetCurrentThread(), &start));
        for (unsigned j = 0; j < runs; ++j) {
            memcpy(a.gpr, seed.gpr, sizeof a.gpr);
            memcpy(a.ls + 0x20000u, seed.ls + 0x20000u, ls_bytes);
            producer_staged(&a);
        }
        CHECK(QueryThreadCycleTime(GetCurrentThread(), &end));
        printf("pc=12F50 n=%u calls=%u admitted=%u scalar_fma_equiv=%u cycles/call=%.2f\n",
               count, runs, producer_admitted - prev, count * 3u, (double)(end - start) / runs);
    }
}

int main(int argc, char** argv)
{
    const unsigned mxcsr = _mm_getcsr();
    spu__rz_mark(1);
    if (argc == 2 && !strcmp(argv[1], "--cycles")) producer_cycles();
    else { CHECK(argc == 1); producer_cases(); }
    _mm_setcsr(mxcsr);
    return 0;
}
