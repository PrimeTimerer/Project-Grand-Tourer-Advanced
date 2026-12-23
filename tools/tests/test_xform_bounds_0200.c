/* Same native AVX2/FMA translation unit as test_xform_pair_0197.c. */
#define main xform_pair_0197_main
#include "test_xform_pair_0197.c"
#undef main

enum { BELOW0200, AT_X0200, AT_MATRIX0200, AT_SCALE0200, CASES0200 };

static u128 seed_bounds0200(uint32_t n, uint32_t stride, unsigned mode)
{
    u128 scale = seed197(n, stride, 0, FLAGS197);
    for (unsigned lane = 0; lane < 16u; ++lane)
        sm_write_be32(initial197 + UPPER188_MAT + lane * 4u,
                      0x4e7fffffu | ((lane & 1u) << 31));
    for (unsigned lane = 0; lane < 4u; ++lane)
        scale._u32[lane] = 0x4e7fffffu | ((lane & 1u) << 31);
    for (uint32_t i = 0; i < n; ++i) {
        uint8_t* const in = initial197 + ((PAIR_IN197 + i * stride) & ~15u);
        for (unsigned lane = 0; lane < 3u; ++lane)
            sm_write_be32(in + lane * 4u, 0x4e7fffffu | (((i + lane) & 1u) << 31));
        sm_write_be32(in + 12, 0x7f800001u); /* W is not an input operand. */
    }
    if (mode == AT_X0200)
        sm_write_be32(initial197 + ((PAIR_IN197 + 5u * stride) & ~15u), 0xce800000u);
    if (mode == AT_MATRIX0200) sm_write_be32(initial197 + UPPER188_MAT + 8u, 0x4e800000u);
    if (mode == AT_SCALE0200) scale._u32[3] = 0xce800000u;
    return scale;
}

static int differential0200(int enabled)
{
    uint32_t cases = 0;
    for (uint32_t stride = 16; stride <= 65; stride += 7)
    for (unsigned style = 0; style < STYLES197 + CASES0200; ++style)
    for (unsigned flags = 0; flags < 4; ++flags) {
        const uint32_t n = 65u + flags;
        const u128 scale = style < STYLES197
            ? seed197(n, stride, 0, style) : seed_bounds0200(n, stride, style - STYLES197);
        unsigned fp[2];
        uint64_t falls[2];
        sm_pairs197_mode = 1;
        sm_clip188 = (flags & 1u) != 0;
        sm_zero191 = (flags & 2u) != 0;
        for (unsigned arm = 0; arm < 2; ++arm) {
            sm_bounds0200_mode = arm ? enabled : 0;
            memcpy(ls197[arm], initial197, sizeof(initial197));
            _mm_setcsr(SPU_MXCSR_RZFZ | (cases & 0x3fu));
            __atomic_store_n(&sm_14480_exact, 0, __ATOMIC_RELAXED);
            range197(ls197[arm], n, stride, 0, scale, 2);
            fp[arm] = _mm_getcsr();
            falls[arm] = __atomic_load_n(&sm_14480_exact, __ATOMIC_RELAXED);
        }
        if (fp[0] != fp[1] || falls[0] != falls[1] ||
            memcmp(ls197[0], ls197[1], sizeof(initial197))) {
            fprintf(stderr, "XFORM_BOUNDS_0200 stride=%u style=%u flags=%u FP=%08X/%08X\n",
                    stride, style, flags, fp[0], fp[1]);
            return 1;
        }
        ++cases;
    }
    sm_bounds0200_mode = enabled;
    if (!guards197()) return 1; /* late exceptional group and unmasked trap guard */
    printf("XFORM_BOUNDS_0200 CASES=%u BOUNDS=%d LS_DIFFS=0 MXCSR_DIFFS=0\n", cases, enabled);
#ifdef GT6_TEST_BOUNDS200
    printf("SKIPPED_GROUPS=%u\n", sm_skipped_groups200);
    if (!!enabled != !!sm_skipped_groups200) return 1;
#endif
    return enabled ? 0 : 3;
}

static int bench0200(void)
{
    static const uint32_t counts[] = {24, 65, 116, 192, 256};
    static const uint32_t strides[] = {16, 16, 32, 48, 16};
    static uint8_t seeds[PROFILE197][SPU_LS_SIZE], work[2][PROFILE197][SPU_LS_SIZE];
    u128 scale[PROFILE197];
    const uint32_t rounds = 3000;
    sm_pairs197_mode = sm_clip188 = sm_zero191 = 1;
    for (unsigned k = 0; k < PROFILE197; ++k) {
        scale[k] = seed197(counts[k], strides[k], 0, FINITE197);
        memcpy(seeds[k], initial197, sizeof(initial197));
    }
    for (unsigned pair = 0; pair < 4u; ++pair) {
        uint64_t cycles[2], hash[2];
        unsigned fp[2];
        for (unsigned turn = 0; turn < 2u; ++turn) {
            const unsigned arm = turn ^ (pair & 1u);
            sm_bounds0200_mode = (int)arm;
            memcpy(work[arm], seeds, sizeof(seeds));
            _mm_setcsr(SPU_MXCSR_RZFZ);
            ULONG64 start, end;
            if (!QueryThreadCycleTime(GetCurrentThread(), &start)) return 2;
            for (uint32_t round = 0; round < rounds; ++round)
                for (unsigned k = 0; k < PROFILE197; ++k) {
                    sm_write_be32(work[arm][k] + PAIR_IN197 + (round % counts[k]) * strides[k],
                                  0x3e800000u + 53u * round);
                    range197(work[arm][k], counts[k], strides[k], 0, scale[k], 0);
                }
            if (!QueryThreadCycleTime(GetCurrentThread(), &end) || end <= start) return 2;
            cycles[arm] = end - start;
            fp[arm] = _mm_getcsr();
            hash[arm] = 0;
            for (unsigned k = 0; k < PROFILE197; ++k)
                hash[arm] = (hash[arm] ^ hash197(work[arm][k], fp[arm])) * UINT64_C(1099511628211);
        }
        const int equal = fp[0] == fp[1] && hash[0] == hash[1] &&
                          !memcmp(work[0], work[1], sizeof(work[0]));
        printf("XFORM_BOUNDS_SCREEN0200 PAIR=%u ORDER=%s A_CYCLES=%" PRIu64
               " B_CYCLES=%" PRIu64 " A_HASH=%016" PRIx64 " B_HASH=%016" PRIx64 " EXACT=%d\n",
               pair, pair & 1u ? "BA" : "AB", cycles[0], cycles[1], hash[0], hash[1], equal);
        if (!equal) return 1;
    }
    return 0;
}

int main(int argc, char** argv)
{
    const unsigned old_fp = _mm_getcsr();
    spu__rz_mark(1);
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    const int enabled = sm_bounds0200_enabled();
    const int result = argc == 1 ? differential0200(enabled) :
        argc == 2 && !strcmp(argv[1], "--bench") ? bench0200() : 2;
    _mm_setcsr(old_fp);
    return result;
}
