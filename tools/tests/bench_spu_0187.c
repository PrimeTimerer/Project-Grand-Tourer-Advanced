/* Compile like bench_mesh_wave2_0186.c and link the same host objects with the
 * 0187 bridge enabled. Define WAVE2_COUPLED_FIXTURE for the coupled harness. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <inttypes.h>
#include "../../src/gt6_spu_producer_0187.h"

static int bench187_mode(void);
static uint64_t bench187_issue(uint32_t pc, w2_compute fn, const void* const* inputs,
    const uint32_t* sizes, uint32_t n, uint32_t cost);
static void bench187_finish(uint64_t id, uint32_t status);
#ifndef GT6_WAVE2_LINK
#define GT6_WAVE2_LINK
#endif
#ifndef GT6_BATCH187_LINK
#define GT6_BATCH187_LINK
#endif
#define gt6_batch187_mode bench187_mode
#define gt6_batch187_issue bench187_issue
#define gt6_batch187_finish bench187_finish
#include "../../src/gt6_native_smoothmesh.c"
#undef gt6_batch187_mode
#undef gt6_batch187_issue
#undef gt6_batch187_finish

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
int g_spu_ls_watch_n;
uint8_t g_spu_stack_reset_hint[1024];
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}
#ifndef WAVE2_COUPLED_FIXTURE
void rsx_w2_register(const rsx_w2_host* host) { (void)host; }
#endif
void spu_wave2_register(w2_image_fn sink) { (void)sink; }
void gcm_wave2_put_register(w2_put_fn sink) { (void)sink; }
void gcm_wave2_register(w2_wait_fn sink) { (void)sink; }

typedef struct {
    uint32_t attempted, posted, accepted, late, unexpected, tiles;
} bench187_work;

static SPU_THREAD_LOCAL int bench_enabled;
static SPU_THREAD_LOCAL bench187_work bench_work;

static int bench187_mode(void)
{
    return bench_enabled ? gt6_batch187_mode() : 0;
}

static uint64_t bench187_issue(uint32_t pc, w2_compute fn, const void* const* inputs,
    const uint32_t* sizes, uint32_t n, uint32_t cost)
{
    ++bench_work.attempted;
    const uint64_t id = gt6_batch187_issue(pc, fn, inputs, sizes, n, cost);
    if (id) {
        ++bench_work.posted;
        bench_work.tiles += n;
    }
    return id;
}

static void bench187_finish(uint64_t id, uint32_t status)
{
    bench_work.accepted += status == 1;
    bench_work.late += status == 3;
    bench_work.unexpected += status != 1 && status != 3;
    gt6_batch187_finish(id, status);
}

enum { BENCH_VERTICES = 199, OVERLAP_N = 384, ITERATIONS = 192, PAIRS = 4,
    BENCH_INPUT = 0x10000, BENCH_OUTPUT = 0x20000, BENCH_MATRIX = 0x16000, OVERLAP_OUT = 0x24000 };
static uint8_t fixture[SPU_LS_SIZE], state[2][SPU_LS_SIZE];
static spu_context contexts[2];
static const uint8_t shuffles[] = {
    0x80,0x80,0x80,0x80, 0x00,0x01,0x10,0x11, 0x04,0x05,0x14,0x15, 0x08,0x09,0x18,0x19,
    0x02,0x03,0x12,0x13, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80,
    0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x0C,0x0D,0x0E,0x0F, 0x10,0x11,0x12,0x13,
};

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

static void make_fixture(void)
{
    /* The fixture has no channel startup to settle the LS diagnostic gates. */
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    g_spu_ls_rdiag = 0;
    g_spu_ls_wdiag = 0;
#endif
    __atomic_store_n(&sm_mode, 1, __ATOMIC_RELAXED);
    memcpy(fixture + 0x16A40u, shuffles, sizeof(shuffles));
    memcpy(fixture + 0x16500u, unpack_table, sizeof(unpack_table));
    for (unsigned i = 0; i < 4; ++i) {
        u128 row = {0};
        row._u32[i] = 0x3f800000u;
        sm_save(fixture + BENCH_MATRIX + i * 16u, row);
    }
    for (unsigned i = 0; i < OVERLAP_N; ++i) {
        const uint32_t x = i % 53u == 0 ? 0x7f800001u : 0x3f800000u + 31u * i;
        sm_save(fixture + BENCH_INPUT + i * 16u, (u128){._u32 = {x, 0x3e800000u, 1u, 0}});
        fixture[BENCH_OUTPUT + i * 16u + 2u] = (uint8_t)i;
    }
}

static void init_arm(unsigned arm)
{
    spu_context* ctx = &contexts[arm];
    memcpy(state[arm], fixture, sizeof(fixture));
    memset(ctx, 0, sizeof(*ctx));
    ctx->ls = state[arm];
    ctx->steps = 100;
    ctx->gpr[0] = spu_link(0x9B7Cu);
    ctx->gpr[3]._u32[0] = BENCH_OUTPUT;
    ctx->gpr[4]._u32[0] = BENCH_INPUT;
    ctx->gpr[5]._u32[0] = 16;
    ctx->gpr[6]._u32[0] = BENCH_MATRIX;
    ctx->gpr[7] = spu_splat_u32(0x3f800000u);
    ctx->gpr[8]._u32[0] = BENCH_VERTICES;
    bench_enabled = 0;
    sm_187_finish(0);
    sm_187.owner = NULL;
    memset(&bench_work, 0, sizeof(bench_work));
    bench_enabled = arm != 0;
    if (!gt6_native_smoothmesh_14480(ctx)) abort();
}

static int one_call(unsigned arm, uint32_t step)
{
    spu_context* ctx = &contexts[arm];
    uint8_t* ls = ctx->ls;
    sm_write_be32(ls + BENCH_INPUT + (step % BENCH_VERTICES) * 16u, 0x3f800000u + 19u * (step & 65535u));
    if (!run_producer(ctx)) return 0;
    /* Independent vertex transform with a disjoint destination. Both arms
     * perform the same arithmetic and retain its outputs and sticky flags. */
    sm_14480_range(ls, ls, ls + 0x16A40u, BENCH_INPUT, OVERLAP_OUT, 16, OVERLAP_N,
        sm_load(ls + BENCH_MATRIX), sm_load(ls + BENCH_MATRIX + 16), sm_load(ls + BENCH_MATRIX + 32),
        sm_load(ls + BENCH_MATRIX + 48), ctx->gpr[7], 0);
    return gt6_native_smoothmesh_14480(ctx);
}

static uint64_t digest_bytes(uint64_t hash, const void* data, size_t bytes)
{
    const uint8_t* p = data;
    for (size_t i = 0; i < bytes; ++i)
        hash = (hash ^ p[i]) * UINT64_C(1099511628211);
    return hash;
}

static uint64_t arm_digest(unsigned arm, unsigned fp)
{
    const spu_context* ctx = &contexts[arm];
    uint64_t hash = digest_bytes(UINT64_C(14695981039346656037),
        ctx->ls + BENCH_OUTPUT, BENCH_VERTICES * 16u);
    hash = digest_bytes(hash, ctx->ls + OVERLAP_OUT, OVERLAP_N * 16u);
    hash = digest_bytes(hash, ctx->gpr, sizeof(ctx->gpr));
    return digest_bytes(hash, &fp, sizeof(fp));
}

#ifdef WAVE2_COUPLED_FIXTURE
void fixture86_begin(void)
{
    make_fixture();
    gt6_wave2_start();
}

uint64_t fixture86_cpu(uint32_t frame, int enabled)
{
    const sm_w2_fp previous = sm_w2_fp_enter();
    const unsigned arm = enabled != 0;
    init_arm(arm);
    for (unsigned i = 0; i < 24; ++i)
        if (!one_call(arm, frame * 24u + i)) abort();
    const uint64_t digest = arm_digest(arm, _mm_getcsr());
    uint8_t status;
    sm_w2_fp_leave(previous, &status);
    return digest;
}

void fixture86_end(void)
{
    sm_187_finish(0);
    gt6_wave2_stop();
}
#else
typedef struct {
    uint64_t cycles, checksum;
    unsigned fp;
    bench187_work work;
} bench187_result;

static int run_arm(unsigned arm, ULONGLONG deadline, bench187_result* result)
{
    _mm_setcsr(SPU_MXCSR_RZFZ);
    spu__rz_mark(1);
    init_arm(arm);
    ULONG64 start, end;
    if (!QueryThreadCycleTime(GetCurrentThread(), &start)) return 0;
    for (unsigned i = 0; i < ITERATIONS; ++i) {
        if ((i & 15u) == 0 && GetTickCount64() >= deadline) return 0;
        if (!one_call(arm, i)) return 0;
    }
    if (!QueryThreadCycleTime(GetCurrentThread(), &end)) return 0;
    result->cycles = (uint64_t)(end - start);
    result->fp = _mm_getcsr();
    result->checksum = arm_digest(arm, result->fp);
    result->work = bench_work;
    return 1;
}

int main(void)
{
    if (_putenv_s("GT6_SPU_BATCH_0187", "1") || _putenv_s("GT6_VH_WORKERS", "2") ||
        _putenv_s("GT6_VH_SCHED", "1") || _putenv_s("GT6_VH_VSPU", "0") ||
        _putenv_s("GT6_VH_VERIFY", "0") || _putenv_s("GT6_VH_TRACE", "0")) return 2;

    const ULONGLONG deadline = GetTickCount64() + 8000u;
    make_fixture();
    gt6_wave2_start();
    int rc = gt6_batch187_mode() != 1 ? 2 : 0;
    unsigned accepted = 0;
    for (unsigned pair = 0; pair < PAIRS && !rc; ++pair) {
        bench187_result results[2];
        const unsigned first = pair & 1u;
        if (!run_arm(first, deadline, &results[first]) ||
            !run_arm(first ^ 1u, deadline, &results[first ^ 1u])) {
            fprintf(stderr, "spu0187 stopped at deadline or execution failure\n");
            rc = 2;
            break;
        }
        const bench187_result* a = &results[0];
        const bench187_result* b = &results[1];
        const bench187_work* w = &b->work;
        const int exact = a->checksum == b->checksum && a->fp == b->fp &&
            memcmp(state[0], state[1], sizeof(state[0])) == 0 &&
            memcmp(contexts[0].gpr, contexts[1].gpr, sizeof(contexts[0].gpr)) == 0;
        printf("spu0187 pair=%u order=%s inline_cycles=%" PRIu64 " batch_cycles=%" PRIu64
            " attempted=%u posted=%u adopted=%u late=%u tiles=%u inline_checksum=%016" PRIx64
            " batch_checksum=%016" PRIx64 " exact=%d\n", pair + 1u, first ? "BA" : "AB",
            a->cycles, b->cycles, w->attempted, w->posted, w->accepted, w->late, w->tiles,
            a->checksum, b->checksum, exact);
        accepted += w->accepted;
        if (!exact || a->work.attempted || w->unexpected || w->posted != w->accepted + w->late)
            rc = 1;
    }
    if (!rc && !accepted) rc = 2;
    printf("spu0187 summary adopted=%u status=%d\n", accepted, rc);
    sm_187_finish(0);
    gt6_wave2_stop();
    return rc;
}
#endif
