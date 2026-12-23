/* Compile alone with the Wave 2 native SmoothMesh flags. Reuse its test LS
 * fixtures and idle Wave 2 stubs while exercising the batch through public hooks. */
#ifndef GT6_BATCH187_LINK
#define GT6_BATCH187_LINK
#endif
#define main sm_wave2_fixture_main
#include "test_mesh_wave2_0186.c"
#undef main

enum { BATCH_ON = 1, BATCH_VERIFY = 2, BATCH_N = 199,
    BATCH_IN = 0x10000, BATCH_OUT = 0x20000, BATCH_MAT = 0x16000 };
static int batch_mode, batch_late, batch_corrupt;
static unsigned batch_issued, batch_taken, batch_finished, batch_tiles;
static uint32_t batch_n = BATCH_N;
static uint32_t batch_status;
static w2_compute batch_compute;
static uint32_t batch_sizes[4];
static uint8_t batch_inputs[4][SM_187_INPUT];
static uint8_t batch_old_out[BATCH_N * 16];

int gt6_batch187_mode(void) { return batch_mode; }
uint64_t gt6_batch187_issue(uint32_t pc, w2_compute fn, const void* const* inputs,
    const uint32_t* sizes, uint32_t n, uint32_t cost_us)
{
    CHECK(pc == 0x14480u && n == (batch_n + 63u) / 64u && cost_us > 0);
    CHECK(++batch_issued == 1u);
    batch_tiles = n;
    batch_compute = fn;
    for (uint32_t i = 0; i < n; ++i) {
        CHECK(sizes[i] <= sizeof(batch_inputs[i]));
        batch_sizes[i] = sizes[i];
        memcpy(batch_inputs[i], inputs[i], sizes[i]);
    }
    return 1;
}
uint32_t gt6_batch187_take(uint64_t id, uint32_t index, void* out, uint32_t cap)
{
    CHECK(id == 1 && index < batch_tiles && index == batch_taken);
    CHECK(memcmp(actual + BATCH_OUT, batch_old_out, sizeof(batch_old_out)) == 0);
    ++batch_taken;
    if (batch_late && index == 1u) return 0;
    const uint32_t bytes = batch_compute(batch_inputs[index], batch_sizes[index], out, cap);
    if (batch_corrupt && index == 2u) ((uint8_t*)out)[4] ^= 1u;
    return bytes;
}
void gt6_batch187_finish(uint64_t id, uint32_t status)
{
    CHECK(id == 1 && ++batch_finished == 1u);
    batch_status = status;
}

static const uint8_t unpack_table[96] = {
    0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x08, 0x80,0x80,0x80,0x09, 0x80,0x80,0x80,0x0A,
    0x80,0x80,0x80,0x04, 0x80,0x80,0x80,0x05, 0x80,0x80,0x80,0x06, 0x80,0x80,0x80,0x07,
    0x03,0x03,0x03,0x03, 0x07,0x07,0x07,0x07, 0x0B,0x0B,0x0B,0x0B, 0x0F,0x0F,0x0F,0x0F,
    0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x08,0x09,0x0A,0x0B, 0x0C,0x0D,0x0E,0x0F,
    0x10,0x11,0x12,0x13, 0x14,0x15,0x16,0x17, 0x18,0x19,0x1A,0x1B, 0x1C,0x1D,0x1E,0x1F,
    0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x01, 0x00,0x00,0x00,0x02, 0x00,0x00,0x00,0x03,
};

static int run_producer(spu_context* ctx)
{
    u128 saved[9];
    memcpy(saved, ctx->gpr, sizeof(saved));
    ctx->gpr[0] = spu_link(0x6F28u);
    ctx->gpr[1] = spu_pref_u32(0x3F000u);
    ctx->gpr[3] = spu_pref_u32(0x26000u);
    ctx->gpr[4] = spu_pref_u32(0x1E000u);
    ctx->gpr[5] = spu_pref_u32(0);
    ctx->gpr[6] = spu_pref_u32(8);
    ctx->gpr[7] = spu_pref_u32(16);
    ctx->gpr[8] = spu_pref_u32(0x1C000u);
    const int done = gt6_native_smoothmesh_11B30(ctx);
    memcpy(ctx->gpr, saved, sizeof(saved));
    return done;
}

static spu_context batch_ctx;
static void batch_reset(void)
{
    memset(&batch_ctx, 0, sizeof(batch_ctx));
    batch_ctx.ls = actual;
    batch_ctx.steps = 100;
    batch_ctx.gpr[0] = spu_link(0x9B7Cu);
    batch_ctx.gpr[3]._u32[0] = BATCH_OUT;
    batch_ctx.gpr[4]._u32[0] = BATCH_IN;
    batch_ctx.gpr[5]._u32[0] = 16;
    batch_ctx.gpr[6]._u32[0] = BATCH_MAT;
    batch_ctx.gpr[7] = spu_splat_u32(0x3f800000u);
    batch_ctx.gpr[8]._u32[0] = batch_n;
    memcpy(actual, base, sizeof(actual));
    _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
    spu__rz_mark(1);
}

enum { SAME, INPUT_EDIT, RETAINED_EDIT, SCALE_EDIT, OVERLAP, STOPPED, EXPIRED, GUARD_FAIL, NEW_IMAGE, MATRIX_EDIT, FINAL_TILE_EDIT };
static void batch_case(int run_mode, int change, int late, int corrupt,
    uint32_t finish, unsigned takes)
{
    batch_mode = run_mode;
    batch_issued = batch_taken = batch_finished = 0;
    batch_late = late;
    batch_corrupt = corrupt;
    batch_reset();
    CHECK(gt6_native_smoothmesh_14480(&batch_ctx));
    CHECK(batch_issued == 0);

    batch_reset();
    CHECK(run_producer(&batch_ctx));
    CHECK(batch_issued == 1);
    if (change == INPUT_EDIT) actual[BATCH_IN + 32u] ^= 1u;
    if (change == RETAINED_EDIT) actual[BATCH_OUT + 3u] ^= 1u;
    if (change == SCALE_EDIT) batch_ctx.gpr[7] = spu_splat_u32(0x40000000u);
    if (change == OVERLAP) batch_ctx.gpr[4] = batch_ctx.gpr[3];
    if (change == STOPPED) batch_mode = 0;
    if (change == NEW_IMAGE) ++batch_ctx.image_id;
    if (change == MATRIX_EDIT) actual[BATCH_MAT + 55u] ^= 1u;
    if (change == FINAL_TILE_EDIT) actual[BATCH_IN + (batch_n - 1u) * 16u] ^= 1u;
    if (change == EXPIRED)
        for (unsigned i = 0; i < 8; ++i) CHECK(run_producer(&batch_ctx));
    if (change == GUARD_FAIL) batch_ctx.steps = 0;

    memcpy(batch_old_out, actual + BATCH_OUT, sizeof(batch_old_out));
    memcpy(expected, actual, sizeof(actual));
    batch_ctx.ls = expected;
    const unsigned saved = _mm_getcsr();
    u128 matrix[4];
    const u128* g = batch_ctx.gpr;
    const int oracle = sm_xform_guard(&batch_ctx, g, 1, matrix);
    if (oracle)
        sm_14480_range(expected, expected, expected + 0x16A40u,
            g[4]._u32[0], g[3]._u32[0], g[5]._u32[0], g[8]._u32[0],
            matrix[0], matrix[1], matrix[2], matrix[3], g[7], 1);
    const unsigned oracle_fp = _mm_getcsr();
    batch_ctx.ls = actual;

    _mm_setcsr(saved);
    CHECK(gt6_native_smoothmesh_14480(&batch_ctx) == oracle);
    CHECK(memcmp(actual, expected, sizeof(actual)) == 0);
    CHECK(_mm_getcsr() == oracle_fp);
    CHECK(batch_finished == 1 && batch_status == finish && batch_taken == takes);
    ++cases;
}

int main(void)
{
    /* The fixture has no channel startup to settle the LS diagnostic gates. */
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    g_spu_ls_rdiag = 0;
    g_spu_ls_wdiag = 0;
#endif
    __atomic_store_n(&sm_mode, 1, __ATOMIC_RELAXED);
    memcpy(base + 0x16A40u, shuffles, sizeof(shuffles));
    memcpy(base + 0x16500u, unpack_table, sizeof(unpack_table));
    for (unsigned i = 0; i < 4; ++i) {
        u128 row = {0};
        row._u32[i] = 0x3f800000u;
        sm_save(base + BATCH_MAT + i * 16u, row);
    }
    for (unsigned i = 0; i < BATCH_N; ++i) {
        const uint32_t x = i % 5u == 0 ? 0x7f800000u : 0x3f800000u + i;
        sm_save(base + BATCH_IN + i * 16u, (u128){._u32 = {x, 0, 1, 0}});
        base[BATCH_OUT + i * 16u + 2u] = (uint8_t)i;
    }
    batch_case(BATCH_ON, SAME, 0, 0, 1, 4);
    batch_case(BATCH_VERIFY, SAME, 0, 0, 1, 4);
    batch_case(BATCH_VERIFY, SAME, 0, 1, 4, 4);
    batch_case(BATCH_ON, SAME, 1, 0, 3, 2);
    batch_case(BATCH_ON, INPUT_EDIT, 0, 0, 2, 0);
    batch_case(BATCH_ON, RETAINED_EDIT, 0, 0, 2, 0);
    batch_case(BATCH_ON, SCALE_EDIT, 0, 0, 2, 0);
    batch_case(BATCH_ON, OVERLAP, 0, 0, 0, 0);
    batch_case(BATCH_ON, STOPPED, 0, 0, 0, 0);
    batch_case(BATCH_ON, EXPIRED, 0, 0, 0, 0);
    batch_case(BATCH_ON, GUARD_FAIL, 0, 0, 0, 0);
    batch_case(BATCH_ON, NEW_IMAGE, 0, 0, 2, 0);
    batch_case(BATCH_ON, MATRIX_EDIT, 0, 0, 2, 0);
    batch_case(BATCH_ON, FINAL_TILE_EDIT, 0, 0, 2, 0);
    batch_n = 65;
    batch_case(BATCH_ON, SAME, 0, 0, 1, 2);
    batch_n = 129;
    batch_case(BATCH_ON, SAME, 0, 0, 1, 3);
    printf("SmoothMesh 0187 producer cases=%u\n", cases);
    return 0;
}
