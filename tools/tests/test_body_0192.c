/* Generate img249_body_0192.inc with prepare_body_0192.py and compile
 * with the existing lifted AVX2/FMA flags. */
#include <windows.h>
#include <stdio.h>
#include "gt6_img249_body_0192.h"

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

static unsigned body_admitted, body_continuations;
static void body_finish_13378(spu_context* ctx) { (void)ctx; ++body_continuations; }
static void body_finish_13940(spu_context* ctx) { (void)ctx; ++body_continuations; }
#include "img249_body_0192.inc"

static spu_context seed, a, b;
static uint32_t rng = 0x19213790u;
#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "img249 body line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static uint32_t body_random(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static u128 body_finite(void)
{
    u128 result;
    for (unsigned i = 0; i < 4u; ++i) {
        const uint32_t val = body_random();
        result._u32[i] = (val & 0x807FFFFFu) | ((120u + (val % 8u)) << 23);
    }
    return result;
}

static u128 body_control(unsigned type)
{
    u128 result;
    for (unsigned i = 0; i < 4u; ++i) {
        const uint32_t val = body_random();
        result._u32[i] = type == 0u ? val & 0x1f1f1f1fu : val;
    }
    return result;
}

static void body_masks(void)
{
    for (unsigned selector = 0; selector < 256u; ++selector) {
        const u128 x = body_control(1), y = body_control(1);
        u128 control;
        for (unsigned i = 0; i < 16u; ++i) control._u8[i] = (uint8_t)(selector + 23u * i);
        const u128 expected = spu_shufb(x, y, control);
        const u128 actual = gt6_img249_body_shufb192(x, y, gt6_img249_body_prepare192(control));
        CHECK(!memcmp(&expected, &actual, sizeof actual));
    }
}

enum { BODY_FIRST, BODY_SECOND };
typedef void (*body_fn)(spu_context*);
static body_fn const original[] = {body_lifted_13220, body_lifted_13790};
static body_fn const staged[] = {body_staged_13220, body_staged_13790};

static void body_seed(unsigned branch, unsigned count, unsigned kind)
{
    memset(&seed, 0, sizeof seed);
    seed.ls = seed.ls_store;
    seed.pc = branch == BODY_FIRST ? 0x13220u : 0x13790u;
    seed.steps = kind != 3u;
    seed.host_depth = 1;
    seed.image_id = 249;
    for (unsigned i = 0; i < 128u; ++i) seed.gpr[i] = body_finite();
    for (unsigned i = 0; i < 0x10000u; i += 16u) {
        const u128 value = body_finite();
        spu_ls_write128(&seed, 0x20000u + i, value);
    }
    seed.gpr[4]._u32[0] = 32u;
    if (branch == BODY_FIRST) {
        seed.gpr[6]._u32[0] = 0x20000u;
        seed.gpr[55]._u32[0] = count;
        seed.gpr[63] = body_control(kind);
        seed.gpr[70] = body_control(kind);
        seed.gpr[64]._u32[0] = 96u;
        seed.gpr[65]._u32[0] = 64u;
        seed.gpr[66]._u32[0] = 128u;
        seed.gpr[68]._u32[0] = 0x22000u;
    } else {
        seed.gpr[2]._u32[0] = 0x20000u;
        seed.gpr[37]._u32[0] = 0x22000u;
        seed.gpr[38]._u32[0] = count;
        seed.gpr[39] = body_control(kind);
        seed.gpr[55] = body_control(kind);
        seed.gpr[47]._u32[0] = 112u;
        seed.gpr[51]._u32[0] = 96u;
        seed.gpr[52]._u32[0] = 80u;
        seed.gpr[53]._u32[0] = 48u;
        seed.gpr[54]._u32[0] = 64u;
        seed.gpr[56]._u32[0] = 128u;
    }
    if (kind == 2u) {
        const unsigned pg = 0x20000u >> SPU_CODE_PAGE_SHIFT;
        seed.resident_code_pages[pg >> 6] = UINT64_C(1) << (pg & 63u);
    }
    if (kind == 4u) g_spu_ls_watch_n = 1;
}

static void body_copy(spu_context* ctx)
{
    memcpy(ctx, &seed, sizeof seed);
    ctx->ls = ctx->ls_store;
    SPU__TRAMP(ctx) = NULL;
}

static void body_cases(void)
{
    const char* e = getenv("GT6_BODY_0192");
    const int enabled = !(e && !strcmp(e, "0"));
    body_masks();
    for (unsigned branch = BODY_FIRST; branch <= BODY_SECOND; ++branch) {
        for (unsigned i = 0; i < 160u; ++i) {
            const unsigned kind = i % 5u;
            body_seed(branch, 1u + i / 5u, kind);
            _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
            body_copy(&a);
            body_continuations = 0;
            original[branch](&a);
            void (*const trampoline)(spu_context*) = SPU__TRAMP(&a);
            const unsigned continuations = body_continuations, fp = _mm_getcsr();

            _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
            body_copy(&b);
            const unsigned previous = body_admitted;
            body_continuations = 0;
            staged[branch](&b);
            CHECK(body_admitted == previous + (unsigned)(enabled && kind < 3u &&
                (branch == BODY_SECOND || seed.gpr[55]._u32[0] >= 16u)));
            CHECK(continuations == body_continuations && fp == _mm_getcsr());
            CHECK(trampoline == SPU__TRAMP(&b));
            a.ls = b.ls = NULL;
            CHECK(!memcmp(&a, &b, sizeof a));
            g_spu_ls_watch_n = 0;
        }
    }
    printf("img249 body cases=320 selectors=256 admitted=%u mismatches=0\n", body_admitted);
}

static void body_cycles(void)
{
    const unsigned runs = 4096;
    static const unsigned lengths[] = {4, 16, 50};
    for (unsigned branch = BODY_FIRST; branch <= BODY_SECOND; ++branch) {
        for (unsigned i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
            const unsigned count = lengths[i];
            rng = 0x19213790u;
            body_seed(branch, count, 0);
            body_copy(&a);
            ULONG64 start, end;
            const unsigned prev = body_admitted;
            _mm_setcsr(SPU_MXCSR_RZFZ);
            CHECK(QueryThreadCycleTime(GetCurrentThread(), &start));
            for (unsigned j = 0; j < runs; ++j) {
                memcpy(a.gpr, seed.gpr, sizeof a.gpr);
                a.pc = seed.pc;
                staged[branch](&a);
            }
            CHECK(QueryThreadCycleTime(GetCurrentThread(), &end));
            printf("pc=%05X groups=%u calls=%u admitted=%u shufb/call=%u cycles/call=%.2f\n",
                   seed.pc, count, runs, body_admitted - prev,
                   count * (branch == BODY_FIRST ? 16u : 32u), (double)(end - start) / runs);
        }
    }
}

int main(int argc, char** argv)
{
    const unsigned initial_csr = _mm_getcsr();
    spu__rz_mark(1);
    if (argc == 2 && !strcmp(argv[1], "--cycles")) body_cycles();
    else { CHECK(argc == 1); body_cases(); }
    _mm_setcsr(initial_csr);
    return 0;
}
