/* Compile alone with the native SmoothMesh Wave 2 flags for deterministic
 * scheduler tests. Define UPPER188_REAL to reuse the source-state fixture. */
#include "../../src/gt6_upper_0188.h"
#include "spu_helpers.h"
#include <string.h>

enum {
    UPPER188_IN = 0x21860, UPPER188_OUT = 0x26000, UPPER188_MAT = 0x21760,
    UPPER188_STACK = 0x3D000, UPPER188_STRIDE = 32
};

static inline void upper188_seed(spu_context* ctx, uint8_t* ls, uint32_t n)
{
    static const uint8_t shuffles[48] = {
        0x80,0x80,0x80,0x80, 0,1,0x10,0x11, 4,5,0x14,0x15, 8,9,0x18,0x19,
        2,3,0x12,0x13, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80,
        0,1,2,3, 4,5,6,7, 0x0C,0x0D,0x0E,0x0F, 0x10,0x11,0x12,0x13,
    };
    memset(ctx, 0, sizeof(*ctx));
    memset(ls, 0xA5, SPU_LS_SIZE);
    ctx->ls = ls;
    ctx->pc = 0x9A38u;
    ctx->steps = 100;
    ctx->host_depth = 2;
    ctx->image_id = 249;
    ctx->gpr[1] = spu_pref_u32(UPPER188_STACK);
    ctx->gpr[80] = spu_pref_u32(2u);
    ctx->gpr[82] = spu_pref_u32(1u);
    ctx->gpr[83] = spu_pref_u32(n);
    ctx->gpr[92] = spu_pref_u32(UPPER188_STRIDE);
    ctx->gpr[93] = spu_pref_u32(UPPER188_OUT - 32u);
    ctx->gpr[126] = spu_pref_u32(0x100u);
    memcpy(ls + 0x16A40u, shuffles, sizeof(shuffles));
    memset(ls + UPPER188_MAT, 0, 64u);
    const uint32_t one = SPU_BSWAP32(0x3F800000u);
    for (uint32_t i = 0; i < 4u; ++i) {
        memcpy(ls + UPPER188_MAT + 20u * i, &one, 4u);
        memcpy(ls + UPPER188_STACK + 0x1E0u + 4u * i, &one, 4u);
    }
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t x = SPU_BSWAP32(0x3E800001u + (i << 15));
        const uint32_t y = SPU_BSWAP32(0xBF800002u + (i << 14));
        uint8_t* in = ls + UPPER188_IN + i * UPPER188_STRIDE;
        memcpy(in, &x, 4u);
        memcpy(in + 4u, &y, 4u);
        memcpy(in + 8u, &one, 4u);
        ls[UPPER188_OUT + 16u * i + 2u] = (uint8_t)i;
    }
    spu__rz_mark(1);
    _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
}

static inline void upper188_enter_leaf(spu_context* ctx)
{
    ctx->pc = 0x14480u;
    ++ctx->host_depth;
    ctx->gpr[0] = spu_link(0x9B7Cu);
    ctx->gpr[3] = spu_pref_u32(UPPER188_OUT);
    ctx->gpr[4] = spu_splat_u32(0x21720u);
    ctx->gpr[4]._u32[0] = UPPER188_IN;
    ctx->gpr[5] = ctx->gpr[92];
    ctx->gpr[6] = spu_splat_u32(0x21660u);
    ctx->gpr[6]._u32[0] = UPPER188_MAT;
    ctx->gpr[7] = spu_splat_u32(0x3F800000u);
    ctx->gpr[8] = ctx->gpr[83];
}

#ifndef UPPER188_REAL
#ifndef GT6_WAVE2_LINK
#define GT6_WAVE2_LINK
#endif
#ifndef GT6_BATCH187_LINK
#define GT6_BATCH187_LINK
#endif
#ifndef GT6_UPPER188_LINK
#define GT6_UPPER188_LINK
#endif
#include "../../src/gt6_native_smoothmesh.c"

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
int g_spu_ls_watch_n;
uint8_t g_spu_stack_reset_hint[1024];
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}

static unsigned cases, posted, collected, retired, finish_status;
static int upper_mode, late, corrupt, w2_on;
static uint32_t saved_tiles, saved_sizes[SM_187_TILES];
static uint8_t saved_inputs[SM_187_TILES][SM_187_INPUT];
static w2_compute saved_compute;
static spu_context owner, foreign;
static uint8_t actual[SPU_LS_SIZE], expected[SPU_LS_SIZE], other[SPU_LS_SIZE];

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "upper188 case=%u line=%d %s\n", cases, __LINE__, #x); exit(1); \
} } while (0)

uint32_t gt6_wave2_flags(void) { return w2_on ? W2_VSPU : 0u; }
int gt6_wave2_eligible(uint32_t pc, uint32_t n) { (void)pc; (void)n; return 1; }
void gt6_wave2_count(uint32_t pc, uint32_t n) { (void)pc; (void)n; }
int gt6_wave2_sample(uint32_t pc) { (void)pc; return 0; }
int gt6_wave2_observe(uint32_t pc, const void* p, uint32_t n)
{ (void)pc; (void)p; (void)n; return 0; }
uint64_t gt6_wave2_issue(uint32_t pc, w2_compute fn, const void* p, uint32_t n, uint32_t cost)
{ (void)pc; (void)fn; (void)p; (void)n; (void)cost; CHECK(0); return 0; }
uint32_t gt6_wave2_take(uint64_t id, void* p, uint32_t n)
{ (void)id; (void)p; (void)n; CHECK(0); return 0; }
void gt6_wave2_compare(uint32_t pc, int equal) { (void)pc; (void)equal; }

static unsigned suppressed;
void gt6_upper188_skipped(void) { ++suppressed; }
int gt6_upper188_mode(void) { return upper_mode; }
int gt6_batch187_mode(void) { return 0; }
uint64_t gt6_batch187_issue(uint32_t pc, w2_compute fn, const void* const* inputs,
    const uint32_t* sizes, uint32_t tiles, uint32_t cost)
{
    CHECK(++posted == 1u && pc == 0x14480u && cost > 0u);
    CHECK(tiles >= 2u && tiles <= SM_187_TILES);
    saved_tiles = tiles;
    saved_compute = fn;
    for (uint32_t i = 0; i < tiles; ++i) {
        CHECK(sizes[i] <= sizeof(saved_inputs[i]));
        saved_sizes[i] = sizes[i];
        memcpy(saved_inputs[i], inputs[i], sizes[i]);
    }
    return 1u;
}
uint32_t gt6_batch187_take(uint64_t id, uint32_t index, void* out, uint32_t cap)
{ (void)id; (void)index; (void)out; (void)cap; CHECK(0); return 0; }
void gt6_batch187_finish(uint64_t id, uint32_t status)
{
    CHECK(id == 1u && ++retired == 1u);
    finish_status = status;
}
int gt6_upper188_collect(uint64_t id, void* out, uint32_t pitch,
    const uint32_t* exact, uint32_t tiles)
{
    CHECK(id == 1u && ++collected == 1u && tiles == saved_tiles);
    if (late) return 0;
    for (uint32_t i = 0; i < tiles; ++i) {
        uint8_t* dst = (uint8_t*)out + i * pitch;
        CHECK(saved_compute(saved_inputs[i], saved_sizes[i], dst, pitch) == exact[i]);
        if (corrupt && i == tiles - 1u) dst[4] ^= 1u;
    }
    return 1;
}

enum { READY, LATE, INPUT, OUTPUT, MATRIX, SCALE, CODE, FOREIGN, BAD_SHADOW };
static void run_case(uint32_t n, int mode, int change, unsigned status, unsigned takes)
{
    ++cases;
    sm_upper.failures = sm_upper.skip = 0;
    posted = collected = retired = finish_status = 0;
    upper_mode = mode;
    late = change == LATE;
    corrupt = change == BAD_SHADOW;
    w2_on = 0;
    upper188_seed(&owner, actual, n);
    memcpy(expected, actual, sizeof(expected));
    gt6_native_smoothmesh_upper_0188(&owner);
    CHECK(posted == (unsigned)(mode != 0) && memcmp(actual, expected, sizeof(actual)) == 0);
    if (change == FOREIGN) {
        upper188_seed(&foreign, other, n);
        gt6_native_smoothmesh_upper_0188(&foreign);
        upper188_enter_leaf(&foreign);
        CHECK(gt6_native_smoothmesh_14480(&foreign));
        CHECK(!collected && !retired);
    }
    upper188_enter_leaf(&owner);
    if (change == INPUT) actual[UPPER188_IN + (n - 1u) * UPPER188_STRIDE + 15u] ^= 1u;
    if (change == OUTPUT) actual[UPPER188_OUT + (n - 1u) * 16u + 15u] ^= 1u;
    if (change == MATRIX) actual[UPPER188_MAT + 63u] ^= 1u;
    if (change == SCALE) owner.gpr[7] = spu_splat_u32(0x40000000u);
    if (change == CODE) owner.resident_code_pages[(UPPER188_OUT >> SPU_CODE_PAGE_SHIFT) >> 6] =
        UINT64_C(1) << ((UPPER188_OUT >> SPU_CODE_PAGE_SHIFT) & 63u);
    memcpy(expected, actual, sizeof(expected));
    const uint32_t before = _mm_getcsr();
    if (change != CODE) {
        u128 matrix[4];
        CHECK(sm_xform_guard(&owner, owner.gpr, 1, matrix));
        sm_14480_range(expected, expected, expected + 0x16A40u, UPPER188_IN,
            UPPER188_OUT, UPPER188_STRIDE, n, matrix[0], matrix[1], matrix[2],
            matrix[3], owner.gpr[7], 0);
    }
    const uint32_t fp = _mm_getcsr();
    _mm_setcsr(before);
    w2_on = mode != 0;
    CHECK(gt6_native_smoothmesh_14480(&owner) == (change != CODE));
    CHECK(collected == takes && retired == (unsigned)(mode != 0) && finish_status == status);
    CHECK(memcmp(actual, expected, sizeof(actual)) == 0 && _mm_getcsr() == fp);
}

int main(void)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 1;
    run_case(65, 0, READY, 0, 0);
    run_case(65, 1, READY, 1, 1);
    run_case(128, 2, READY, 1, 1);
    run_case(129, 1, LATE, 3, 1);
    run_case(199, 1, INPUT, 2, 1);
    run_case(199, 1, OUTPUT, 2, 1);
    run_case(199, 1, MATRIX, 2, 1);
    run_case(199, 1, SCALE, 2, 0);
    run_case(199, 1, CODE, 2, 0);
    run_case(199, 1, FOREIGN, 1, 1);
    run_case(256, 2, BAD_SHADOW, 4, 1);
    /* One nested context must not steal the owner. Two consecutive
     * replacements cannot permanently strand the abandoned TLS ticket. */
    sm_upper.failures = sm_upper.skip = 0;
    posted = collected = retired = finish_status = 0;
    upper_mode = 1;
    upper188_seed(&owner, actual, 128);
    gt6_native_smoothmesh_upper_0188(&owner);
    CHECK(posted && sm_upper.owner == &owner);
    upper188_seed(&foreign, other, 128);
    gt6_native_smoothmesh_upper_0188(&foreign);
    CHECK(!retired && sm_upper.owner == &owner);
    posted = 0;
    gt6_native_smoothmesh_upper_0188(&foreign);
    CHECK(retired && posted && sm_upper.owner == &foreign && !finish_status);
    retired = 0;
    sm_upper_finish(0);
    sm_upper.failures = sm_upper.skip = 0;
    sm_upper_limit = 1;
    for (unsigned i = 0; i < 4; ++i) sm_upper_outcome(3);
    posted = 0;
    for (unsigned i = 0; i < 63; ++i) gt6_native_smoothmesh_upper_0188(&foreign);
    CHECK(suppressed == 63 && !posted && !sm_upper.id);
    gt6_native_smoothmesh_upper_0188(&foreign);
    CHECK(posted && sm_upper.id);
    retired = 0;
    sm_upper_finish(1);
    CHECK(!sm_upper.failures && !sm_upper.skip && retired);
    puts("UPPER188 BACKOFF=63/64 RESUME=PASS");
    printf("upper188 cases=%u mismatches=0\n", cases);
    return 0;
}
#endif
