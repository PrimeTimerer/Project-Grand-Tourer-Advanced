/* Compile alone with the native SmoothMesh AVX2/FMA and SPU flags.
 * Pass --screen for four short AB/BA owner-cycle pairs after equality tests. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <inttypes.h>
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

enum { CLIP_IN = 0x8000, CLIP_CASES = 126, CLIP_PAIRS = 4, CLIP_ITERATIONS = 256 };
static spu_context clip_fixture;
static uint8_t clip_source[SPU_LS_SIZE], clip_ls[2][SPU_LS_SIZE];
static uint32_t clip_rng = UINT32_C(0x671BD4AB);
static const uint32_t clip_edges[] = {
    0u, 0x80000000u, 1u, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu,
    0x00800000u, 0x80800000u, 0x3F800000u, 0xBF800000u,
    0x7F7FFFFEu, 0xFF7FFFFEu, 0x7F7FFFFFu, 0xFF7FFFFFu,
    0x7F800000u, 0xFF800000u, 0x7F800001u, 0xFF800001u,
    0x7FC00002u, 0xFFC00002u, 0xFFFFFFFFu, 0x7F000001u,
};

static uint32_t next_word(void)
{
    clip_rng ^= clip_rng << 13;
    clip_rng ^= clip_rng >> 17;
    clip_rng ^= clip_rng << 5;
    return clip_rng;
}

static uint32_t finite_word(void)
{
    const uint32_t r = next_word();
    return (r & 0x807FFFFFu) | ((116u + ((r >> 23) & 15u)) << 23);
}

static uint32_t edge_word(uint32_t index)
{
    return clip_edges[index % (sizeof(clip_edges) / sizeof(clip_edges[0]))];
}

static void seed_clip(uint32_t n, uint32_t stride, uint32_t trial)
{
    upper188_seed(&clip_fixture, clip_source, n);
    for (uint32_t i = 0; i < n; ++i) {
        uint8_t* in = clip_source + ((CLIP_IN + 3u + i * stride) & ~15u);
        uint8_t* out = clip_source + UPPER188_OUT + i * 16u;
        for (uint32_t lane = 0; lane < 4u; ++lane) {
            uint32_t bits = finite_word();
            if (lane == 3u || (trial % 3u == 1u && (i + lane) % 3u == 0u))
                bits = edge_word(i + lane + trial);
            if (trial % 3u == 2u && i % 11u == 0u && lane < 2u)
                bits = (lane ? 0xFF000000u : 0x7F000000u) | (i & 0x3FFu);
            sm_write_be32(in + lane * 4u, bits);
            sm_write_be32(out + lane * 4u, next_word());
        }
    }
    for (uint32_t lane = 0; lane < 16u; ++lane) {
        uint32_t bits = finite_word();
        if (trial % 3u == 2u && lane % 5u == 0u) bits = 0x7EFFFFFFu;
        sm_write_be32(clip_source + UPPER188_MAT + lane * 4u, bits);
    }
}

static void clip_range(uint8_t* ls, uint32_t n, uint32_t stride, u128 scale)
{
    sm_14480_range(ls, ls, ls + 0x16A40u, CLIP_IN + 3u, UPPER188_OUT, stride,
        n, sm_load(ls + UPPER188_MAT), sm_load(ls + UPPER188_MAT + 16u),
        sm_load(ls + UPPER188_MAT + 32u), sm_load(ls + UPPER188_MAT + 48u), scale, 0);
}

static int compare_clip(void)
{
    static const uint32_t counts[] = {1u, 2u, 3u, 11u, 65u, 128u, 199u, 256u, 257u};
    static const uint32_t strides[] = {16u, 23u, 32u, 48u, 63u, 73u, 128u};
    for (uint32_t trial = 0; trial < CLIP_CASES; ++trial) {
        const uint32_t n = counts[trial % (sizeof(counts) / sizeof(counts[0]))];
        const uint32_t stride = strides[(trial / 3u) % (sizeof(strides) / sizeof(strides[0]))];
        seed_clip(n, stride, trial);
        u128 scale;
        for (uint32_t lane = 0; lane < 4u; ++lane)
            scale._u32[lane] = trial % 7u == 0u ? edge_word(trial + lane + 2u) : finite_word();
        uint32_t fp[2];
        for (unsigned arm = 0; arm < 2u; ++arm) {
            memcpy(clip_ls[arm], clip_source, SPU_LS_SIZE);
            _mm_setcsr(SPU_MXCSR_RZFZ | (trial & 0x3Fu));
            sm_clip188 = arm != 0;
            clip_range(clip_ls[arm], n, stride, scale);
            fp[arm] = _mm_getcsr();
        }
        if (fp[0] != fp[1] || memcmp(clip_ls[0], clip_ls[1], SPU_LS_SIZE) != 0) {
            fprintf(stderr, "clip188 trial=%u n=%u stride=%u A_fp=%08X B_fp=%08X\n",
                trial, n, stride, fp[0], fp[1]);
            return 0;
        }
    }
    printf("clip188 cases=%u LS_mismatches=0 MXCSR_mismatches=0\n", (unsigned)CLIP_CASES);
    return 1;
}

static uint64_t clip_digest(const uint8_t* ls, uint32_t fp)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (uint32_t i = 0; i < SPU_LS_SIZE; ++i)
        hash = (hash ^ ls[i]) * UINT64_C(1099511628211);
    return (hash ^ fp) * UINT64_C(1099511628211);
}

static int screen_clip(void)
{
    static const uint32_t counts[] = {65u, 199u, 256u};
    const u128 scale = spu_splat_u32(0x3F800000u);
    for (unsigned pair = 0; pair < CLIP_PAIRS; ++pair) {
        uint64_t cycles[2][3], hashes[2][3];
        uint32_t fp[2][3];
        for (unsigned j = 0; j < sizeof(counts) / sizeof(counts[0]); ++j) {
            const uint32_t n = counts[j];
            seed_clip(n, UPPER188_STRIDE, 0);
            for (unsigned turn = 0; turn < 2u; ++turn) {
                const unsigned arm = turn ^ (pair & 1u);
                memcpy(clip_ls[arm], clip_source, SPU_LS_SIZE);
                _mm_setcsr(SPU_MXCSR_RZFZ);
                sm_clip188 = arm != 0;
                ULONG64 start, end;
                if (!QueryThreadCycleTime(GetCurrentThread(), &start)) return 0;
                for (uint32_t i = 0; i < CLIP_ITERATIONS; ++i) {
                    sm_write_be32(clip_ls[arm] + CLIP_IN + (i % n) * UPPER188_STRIDE,
                        0x3E800000u + 53u * i);
                    clip_range(clip_ls[arm], n, UPPER188_STRIDE, scale);
                }
                if (!QueryThreadCycleTime(GetCurrentThread(), &end)) return 0;
                cycles[arm][j] = (uint64_t)(end - start);
                fp[arm][j] = _mm_getcsr();
                hashes[arm][j] = clip_digest(clip_ls[arm], fp[arm][j]);
            }
            const int equal = fp[0][j] == fp[1][j] && hashes[0][j] == hashes[1][j] &&
                memcmp(clip_ls[0], clip_ls[1], SPU_LS_SIZE) == 0;
            printf("clip188 pair=%u order=%s n=%u A_cycles=%" PRIu64 " B_cycles=%" PRIu64
                " A_hash=%016" PRIx64 " B_hash=%016" PRIx64 " exact=%d\n",
                pair + 1u, pair & 1u ? "BA" : "AB", n, cycles[0][j], cycles[1][j],
                hashes[0][j], hashes[1][j], equal);
            if (!equal) return 0;
        }
    }
    return 1;
}

int main(int argc, char** argv)
{
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--screen"))) return 2;
    if (!compare_clip()) return 1;
    return argc == 2 && !screen_clip() ? 1 : 0;
}
