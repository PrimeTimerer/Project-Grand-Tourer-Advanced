/* Compile like bench_spu_0187.c and link the 0188 Wave 2 bridge and pool. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <inttypes.h>
#ifndef GT6_WAVE2_LINK
#define GT6_WAVE2_LINK
#endif
#ifndef GT6_BATCH187_LINK
#define GT6_BATCH187_LINK
#endif
#ifndef GT6_UPPER188_LINK
#define GT6_UPPER188_LINK
#endif
#define UPPER188_REAL
#include "test_upper_0188.c"
#include "../../src/gt6_native_smoothmesh.c"

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
int g_spu_ls_watch_n;
uint8_t g_spu_stack_reset_hint[1024];
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}
void rsx_w2_register(const rsx_w2_host* sink) { (void)sink; }
void spu_wave2_register(w2_image_fn sink) { (void)sink; }
void gcm_wave2_put_register(w2_put_fn sink) { (void)sink; }
void gcm_wave2_register(w2_wait_fn sink) { (void)sink; }

enum {
    VERTICES = 199, INDEPENDENT_VERTICES = 384, ITERATIONS = 192, PAIRS = 4,
    INDEPENDENT_INPUT = 0x10000, INDEPENDENT_OUTPUT = 0x12000
};
static spu_context states[2];
static uint8_t scratch[2][SPU_LS_SIZE];

typedef struct {
    uint64_t cycles, hash;
    uint32_t fp;
} upper188_result;

static uint64_t hash_bytes(uint64_t hash, const void* data, size_t n)
{
    const uint8_t* bytes = data;
    for (size_t i = 0; i < n; ++i) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash;
}

static int run_arm(unsigned arm, upper188_result* result)
{
    spu_context* ctx = &states[arm];
    uint8_t* ls = scratch[arm];
    upper188_seed(ctx, ls, VERTICES);
    uint8_t* in = ls + INDEPENDENT_INPUT;
    for (uint32_t i = 0; i < INDEPENDENT_VERTICES; ++i) {
        const uint32_t word = SPU_BSWAP32(0x3E800000u + 13u * i);
        for (uint32_t j = 0; j < 16u; j += 4u)
            memcpy(in + i * 16u + j, &word, 4u);
    }
    const u128 matrix[4] = {
        sm_load(ls + UPPER188_MAT), sm_load(ls + UPPER188_MAT + 16u),
        sm_load(ls + UPPER188_MAT + 32u), sm_load(ls + UPPER188_MAT + 48u),
    };
    const u128 scale = spu_splat_u32(0x3F800000u);
    ULONG64 start, end;
    if (!QueryThreadCycleTime(GetCurrentThread(), &start)) return 0;
    for (uint32_t i = 0; i < ITERATIONS; ++i) {
        ctx->pc = 0x9A38u;
        ctx->host_depth = 2u;
        sm_write_be32(ls + UPPER188_IN + (i % VERTICES) * UPPER188_STRIDE,
            0x3E800000u + 53u * i);
        if (arm) gt6_native_smoothmesh_upper_0188(ctx);
        /* Synthetic overlap only. Both arms transform the same independent
         * 384 vertices with disjoint input/output ranges and keep the result. */
        sm_14480_range(ls, ls, ls + 0x16A40u, INDEPENDENT_INPUT, INDEPENDENT_OUTPUT,
            16u, INDEPENDENT_VERTICES, matrix[0], matrix[1], matrix[2], matrix[3], scale, 0);
        upper188_enter_leaf(ctx);
        if (!gt6_native_smoothmesh_14480(ctx)) return 0;
    }
    if (!QueryThreadCycleTime(GetCurrentThread(), &end)) return 0;
    result->cycles = (uint64_t)(end - start);
    result->fp = _mm_getcsr();
    uint64_t hash = hash_bytes(UINT64_C(14695981039346656037), ls, SPU_LS_SIZE);
    hash = hash_bytes(hash, ctx->gpr, sizeof(ctx->gpr));
    result->hash = hash_bytes(hash, &result->fp, sizeof(result->fp));
    fprintf(stderr, "upper188 arm=%c calls=%u\n", arm ? 'B' : 'A', (unsigned)ITERATIONS);
    gt6_wave2_report(1u, 0, 0);
    return 1;
}

int main(void)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 1;
    /* Reproduce the original unthrottled candidate independently. */
    if (_putenv_s("GT6_UPPER_BACKOFF_0188", "0") || _putenv_s("GT6_CLIP_PACK_0188", "1") ||
        _putenv_s("GT6_UPPER_SPU_0188", "1") || _putenv_s("GT6_SPU_BATCH_0187", "0") ||
        _putenv_s("GT6_VH_WORKERS", "2") || _putenv_s("GT6_VH_SCHED", "1") ||
        _putenv_s("GT6_VH_VSPU", "0") || _putenv_s("GT6_VH_VERIFY", "0") ||
        _putenv_s("GT6_VH_TRACE", "1")) return 2;
    gt6_wave2_start();
    int rc = gt6_upper188_mode() != 1 ? 2 : 0;
    for (unsigned pair = 0; pair < PAIRS && !rc; ++pair) {
        upper188_result results[2];
        const unsigned first = pair & 1u;
        if (!run_arm(first, &results[first]) || !run_arm(first ^ 1u, &results[first ^ 1u])) {
            rc = 2;
            break;
        }
        const int exact = results[0].hash == results[1].hash && results[0].fp == results[1].fp &&
            memcmp(scratch[0], scratch[1], sizeof(scratch[0])) == 0 &&
            memcmp(states[0].gpr, states[1].gpr, sizeof(states[0].gpr)) == 0;
        printf("upper188 pair=%u order=%s a_cycles=%" PRIu64 " b_cycles=%" PRIu64
            " a_hash=%016" PRIx64 " b_hash=%016" PRIx64 " exact=%d\n",
            pair + 1u, first ? "BA" : "AB", results[0].cycles, results[1].cycles,
            results[0].hash, results[1].hash, exact);
        if (!exact) rc = 1;
    }
    gt6_wave2_stop();
    return rc;
}
