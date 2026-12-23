/* Real lifted 61D8 loop bodies and Wave 2 pool. Generate prefix200.inc
 * before compiling. The zero-remainder continuations are fixture exits. */
#define GT6_JOB189_LINK 1
#define main split_pool_unused_bench188
#include "bench_upper_0188.c"
#undef main
#include "../../src/gt6_img249_0194.h"

void spu_overlay_note_ls_write(spu_context* ctx, uint32_t address, uint32_t size)
{
    ctx->dcache_residency += address + size;
}
void spu_ls_watch_slow(uint32_t addr, int write, const uint8_t* bytes, uint32_t pc, uint32_t lr)
{
    (void)addr; (void)write; (void)bytes; (void)pc; (void)lr;
}

static unsigned continuations0200;
static void finish_split_13378(spu_context* ctx)
{
    if (ctx->gpr[50]._u32[0]) abort();
    ++continuations0200;
}
static void finish_split_13940(spu_context* ctx)
{
    if (ctx->gpr[32]._u32[0]) abort();
    ++continuations0200;
}
#include "prefix200.inc"

enum { SOURCE0200 = 0x18000 };
typedef void (*split_loop0200)(spu_context*);
static split_loop0200 const raw0200[] = {raw_split_13220, raw_split_13790};
static split_loop0200 const staged0200[] = {staged_split_13220, staged_split_13790};
static uint32_t split_rng0200;

static u128 finite_split0200(void)
{
    u128 value;
    for (unsigned lane = 0; lane < 4u; ++lane) {
        split_rng0200 ^= split_rng0200 << 13;
        split_rng0200 ^= split_rng0200 >> 17;
        split_rng0200 ^= split_rng0200 << 5;
        value._u32[lane] = (split_rng0200 & 0x807fffffu) |
                           ((120u + (split_rng0200 & 7u)) << 23);
    }
    return value;
}

static void seed_split0200(spu_context* ctx, uint8_t* ls, unsigned pair, uint32_t n)
{
    upper188_seed(ctx, ls, n);
    split_rng0200 = 0x13220199u + n + pair;
    for (unsigned r = 2u; r < 80u; ++r) ctx->gpr[r] = finite_split0200();
    for (uint32_t i = 0; i < n * UPPER188_STRIDE + 128u; i += 16u)
        spu_ls_write128(ctx, SOURCE0200 + i, finite_split0200());
    ctx->gpr[4] = spu_pref_u32(0);
    ctx->gpr[16] = spu_pref_u32(1);
}

static void enter_split0200(spu_context* ctx, unsigned pair, uint32_t n)
{
    const uint32_t stride = UPPER188_STRIDE;
    ctx->pc = pair ? 0x13790u : 0x13220u;
    ++ctx->host_depth;
    ctx->gpr[0] = spu_link(0x9A38u);
    ctx->gpr[4] = spu_pref_u32(stride);
    ctx->gpr[pair ? 38 : 55] = spu_pref_u32(n >> 2);
    ctx->gpr[pair ? 32 : 50] = spu_pref_u32(0);
    ctx->gpr[pair ? 2 : 6] = spu_pref_u32(UPPER188_IN);
    ctx->gpr[pair ? 37 : 68] = spu_pref_u32(SOURCE0200);
    ctx->gpr[pair ? 55 : 63] = spu__x8_st(_mm_setr_epi32(0x08090a0b, 0x18191a1b, 0x0c0d0e0f, 0x1c1d1e1f));
    ctx->gpr[pair ? 39 : 70] = spu__x8_st(_mm_setr_epi32(0x00010203, 0x10111213, 0x04050607, 0x14151617));
    ctx->gpr[pair ? 56 : 66] = spu_pref_u32(4u * stride);
    ctx->gpr[pair ? 54 : 65] = spu_pref_u32(2u * stride);
    ctx->gpr[pair ? 51 : 64] = spu_pref_u32(3u * stride);
    if (pair) {
        ctx->gpr[47] = spu_pref_u32(3u * stride + 16u);
        ctx->gpr[52] = spu_pref_u32(2u * stride + 16u);
        ctx->gpr[53] = spu_pref_u32(stride + 16u);
    }
}

static int split_equal0200(const unsigned fp[2])
{
    return fp[0] == fp[1] && !memcmp(scratch[0], scratch[1], sizeof(scratch[0])) &&
           !memcmp(states[0].gpr, states[1].gpr, sizeof(states[0].gpr));
}

static int pair_split0200(unsigned pair, uint32_t n)
{
    unsigned fp[2];
    static uint8_t after_ls[SPU_LS_SIZE];
    static u128 after_regs[128];
    unsigned after_fp = 0;
    for (unsigned arm = 0; arm < 2u; ++arm) {
        spu_context* ctx = &states[arm];
        seed_split0200(ctx, scratch[arm], pair, n);
        sm_upper.skip = sm_upper.failures = 0;
        if (arm) {
            ctx->pc = 0x4030u;
            gt6_job189_enter(ctx);
            ctx->pc = 0x99D0u;
            gt6_job189_select(ctx);
        }
        enter_split0200(ctx, pair, n);
        continuations0200 = 0;
        (arm ? staged0200[pair] : raw0200[pair])(ctx);
        if (continuations0200 != 1u) return 0;
        --ctx->host_depth;
        ctx->pc = 0x9a38;
        /* Capture the intermediate rewrite only during an independent
         * non-booked replay. Do no verification work on the critical path. */
        if (!arm) {
            memcpy(after_ls, scratch[0], sizeof(after_ls));
            memcpy(after_regs, ctx->gpr, sizeof(after_regs));
            after_fp = _mm_getcsr();
        } else gt6_native_smoothmesh_upper_0188(ctx);
        upper188_enter_leaf(ctx);
        if (!gt6_native_smoothmesh_14480(ctx)) return 0;
        fp[arm] = _mm_getcsr();
        if (arm) gt6_job189_leave(ctx);
    }
    if (!split_equal0200(fp) || sm_upper.id || sm_book189.id) return 0;
    seed_split0200(&states[1], scratch[1], pair, n);
    enter_split0200(&states[1], pair, n);
    staged0200[pair](&states[1]);
    return _mm_getcsr() == after_fp && !memcmp(scratch[1], after_ls, sizeof(after_ls)) &&
        !memcmp(states[1].gpr, after_regs, sizeof(after_regs));
}

int main(void)
{
    const char* mode = getenv("GT6_JOB_PREFIX_0200");
    if (!mode || (strcmp(mode, "1") && strcmp(mode, "2"))) return 2;
    const int want = mode[0] - '0';
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 3;
    if (_putenv_s("GT6_JOB_LEAD_0197", "0") || _putenv_s("GT6_JOB_PREP_0192", "0") ||
        _putenv_s("GT6_UPPER_BACKOFF_0188", "0") || _putenv_s("GT6_VH_WORKERS", "2") ||
        _putenv_s("GT6_VH_SCHED", "1") || _putenv_s("GT6_VH_VSPU", "0") ||
        _putenv_s("GT6_VH_VERIFY", "0") || _putenv_s("GT6_VH_TRACE", "1")) return 2;
    gt6_wave2_start();
    int rc = gt6_job189_mode() != want || gt6_upper188_mode() != want ? 2 : 0;
    unsigned count = 0;
    for (uint32_t n = 256u; n >= 192u && !rc; n -= 4u)
        for (unsigned pair = 0; pair < 2u && !rc; ++pair) {
            if (!pair_split0200(pair, n)) {
                fprintf(stderr, "split mismatch n=%u loop=%s\n", n, pair ? "13790" : "13220");
                rc = 1;
            }
            ++count;
        }
    const uint64_t first = __atomic_load_n(&sm_prefix200_stats[1], __ATOMIC_RELAXED);
    const uint64_t second = __atomic_load_n(&sm_prefix200_stats[2], __ATOMIC_RELAXED);
    printf("PREFIX200 SELECT=%llu COMMIT_OR_VERIFY=%llu STALE=%llu LATE=%llu BAD=%llu\n",
        sm_prefix200_stats[0], sm_prefix200_stats[4], sm_prefix200_stats[5],
        sm_prefix200_stats[6], sm_prefix200_stats[7]);
    if (sm_prefix200_stats[5] || sm_prefix200_stats[7]) rc = 1;
    gt6_wave2_stop();
    printf("SPLIT_POOL_0200 MODE=%d CASES=%u ADMITTED_13220=%" PRIu64
           " ADMITTED_13790=%" PRIu64 " EXACT=%d\n", want, count, first, second, !rc);
    return rc ? rc : first && second ? 0 : 3;
}
