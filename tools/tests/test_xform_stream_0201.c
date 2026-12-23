/* Same flags as test_xform_bounds_0200.c. Define GT6_BENCH_STREAM201 for
 * an uninstrumented build and pass --bench explicitly for the QTC screen. */
#ifndef GT6_BENCH_STREAM201
#define GT6_TEST_STREAM201
#endif
#define main xform_pair_0197_main
#include "test_xform_pair_0197.c"
#undef main

enum { LIMIT201 = STYLES197, MATRIX201, SCALE201, LATE201, LAST201, STYLES201 };

static u128 seed201(uint32_t n, uint32_t stride, uint32_t offset, unsigned style)
{
    u128 scale = seed197(n, stride, offset, style < STYLES197 ? style : FLAGS197);
    if (style == MATRIX201) sm_write_be32(initial197 + UPPER188_MAT + 8u, 0xce800000u);
    if (style == SCALE201) scale._u32[3] = 0xce800000u;
    if (style == LIMIT201 || style == LATE201 || style == LAST201) {
        const uint32_t i = style == LIMIT201 ? 5u : style == LATE201 ? 13u : n ? n - 1u : 0u;
        if (i < n) {
            uint8_t* const v = initial197 + ((PAIR_IN197 + offset + i * stride) & ~15u);
            sm_write_be32(v + 4u, style == LIMIT201 ? 0xce800000u : 0xff800001u);
        }
    }
    return scale;
}

static int case201(unsigned trial, uint32_t n, uint32_t stride, uint32_t offset,
                   unsigned style, unsigned flags, int enabled)
{
    const u128 scale = seed201(n, stride, offset, style);
    unsigned fp[2];
    uint64_t slow[2];
    sm_pairs197_mode = (flags & 1u) != 0;
    sm_zero191 = (flags & 2u) != 0;
    sm_clip188 = (flags & 4u) != 0;
    sm_bounds0200_mode = (flags & 8u) != 0;
#ifdef GT6_TEST_STREAM201
    const unsigned old_groups = sm_stream_groups201, old_rejects = sm_stream_rejects201;
#endif
    for (unsigned arm = 0; arm < 2u; ++arm) {
        sm_stream0201_mode = arm ? enabled : 0;
        memcpy(ls197[arm], initial197, sizeof(initial197));
        _mm_setcsr(SPU_MXCSR_RZFZ | (trial & 0x3fu));
        __atomic_store_n(&sm_14480_exact, 0, __ATOMIC_RELAXED);
        range197(ls197[arm], n, stride, offset, scale, 2);
        fp[arm] = _mm_getcsr();
        slow[arm] = __atomic_load_n(&sm_14480_exact, __ATOMIC_RELAXED);
    }
#ifdef GT6_TEST_STREAM201
    const unsigned groups = sm_stream_groups201 - old_groups;
    const unsigned rejected = sm_stream_rejects201 - old_rejects;
    int guard_ok = 1;
    if (!enabled || (flags & 11u) != 11u || (stride & 15u) || stride > 64u || offset || n < 8u ||
        style == MATRIX201 || style == SCALE201 || style == OVERFLOW197) {
        guard_ok = !groups && !rejected;
    } else if (style == FINITE197 || style == FLAGS197 || style == ZERO197) {
        guard_ok = groups == n / 8u && !rejected;
    } else if (n >= 16u && style == LATE201) {
        guard_ok = groups == 1u && rejected == 1u;
    }
    if (!guard_ok) {
        fprintf(stderr, "STREAM_GUARD_0201 case=%u n=%u stride=%u offset=%u style=%u flags=%u "
            "groups=%u rejects=%u\n", trial, n, stride, offset, style, flags, groups, rejected);
        return 1;
    }
#endif
    const uint32_t end = UPPER188_OUT + n * 16u;
    if (fp[0] == fp[1] && slow[0] == slow[1] &&
        !memcmp(ls197[0], ls197[1], sizeof(initial197)) &&
        !memcmp(ls197[1], initial197, UPPER188_OUT) &&
        !memcmp(ls197[1] + end, initial197 + end, SPU_LS_SIZE - end)) return 0;
    fprintf(stderr, "XFORM_STREAM_0201 case=%u n=%u stride=%u offset=%u style=%u flags=%u "
        "MXCSR=%08x/%08x exact=%" PRIu64 "/%" PRIu64 "\n",
        trial, n, stride, offset, style, flags, fp[0], fp[1], slow[0], slow[1]);
    return 1;
}

static int differential201(int enabled)
{
    static const uint32_t counts[] = {7, 8, 9, 15, 16, 17, 24, 65, 192, 255, 256};
    static const uint32_t strides[] = {7, 16, 17, 32, 48, 64, 80};
    unsigned trials = 0;
    for (uint32_t n = 0; n <= 256u; ++n)
        if (case201(trials++, n, 16u, 0u, FLAGS197, 15u, enabled)) return 1;
    for (unsigned c = 0; c < sizeof counts / sizeof counts[0]; ++c)
        for (unsigned s = 0; s < sizeof strides / sizeof strides[0]; ++s)
            for (unsigned style = 0; style < STYLES201; ++style) {
                const unsigned flag = 1u << ((c + s + style) & 3u);
                if (case201(trials++, counts[c], strides[s], 0u, style, 15u, enabled) ||
                    case201(trials++, counts[c], strides[s], 0u, style, 15u ^ flag, enabled) ||
                    case201(trials++, counts[c], strides[s], 3u, style, 15u, enabled)) return 1;
            }
    sm_stream0201_mode = enabled;
    if (!guards197()) return 1;
    printf("XFORM_STREAM_0201 CASES=%u ENABLED=%d LS_DIFFS=0 MXCSR_DIFFS=0\n", trials, enabled);
#ifdef GT6_TEST_STREAM201
    printf("STREAM_GROUPS=%u REJECTED_GROUPS=%u\n", sm_stream_groups201, sm_stream_rejects201);
    if (!!enabled != !!sm_stream_groups201 || !!enabled != !!sm_stream_rejects201) return 1;
#endif
    return enabled ? 0 : 3;
}

static int bench201(void)
{
    static const uint32_t counts[] = {24, 65, 116, 192, 256};
    static const uint32_t pitches[] = {16, 48, 64, 32, 16};
    static uint8_t seed[PROFILE197][SPU_LS_SIZE], work[2][PROFILE197][SPU_LS_SIZE];
    u128 scales[PROFILE197];
    const uint32_t rounds = 3000u;
    sm_pairs197_mode = sm_clip188 = sm_zero191 = sm_bounds0200_mode = 1;
    for (unsigned k = 0; k < PROFILE197; ++k) {
        scales[k] = seed201(counts[k], pitches[k], 0u, FINITE197);
        memcpy(seed[k], initial197, sizeof(initial197));
    }
    for (unsigned pair = 0; pair < 4u; ++pair) {
        uint64_t cycles[2], hash[2];
        unsigned fp[2];
        for (unsigned turn = 0; turn < 2u; ++turn) {
            const unsigned arm = turn ^ (pair & 1u);
            sm_stream0201_mode = (int)arm;
            memcpy(work[arm], seed, sizeof(seed));
            _mm_setcsr(SPU_MXCSR_RZFZ);
            ULONG64 begin, end;
            if (!QueryThreadCycleTime(GetCurrentThread(), &begin)) return 2;
            for (uint32_t round = 0; round < rounds; ++round)
                for (unsigned k = 0; k < PROFILE197; ++k) {
                    sm_write_be32(work[arm][k] + PAIR_IN197 + (round % counts[k]) * pitches[k],
                        0x3e800000u + 53u * round);
                    range197(work[arm][k], counts[k], pitches[k], 0u, scales[k], 0);
                }
            if (!QueryThreadCycleTime(GetCurrentThread(), &end) || end <= begin) return 2;
            cycles[arm] = end - begin;
            fp[arm] = _mm_getcsr();
            hash[arm] = 0;
            for (unsigned k = 0; k < PROFILE197; ++k)
                hash[arm] = (hash[arm] ^ hash197(work[arm][k], fp[arm])) * UINT64_C(1099511628211);
        }
        const int same = fp[0] == fp[1] && hash[0] == hash[1] && !memcmp(work[0], work[1], sizeof(work[0]));
        printf("XFORM_STREAM_SCREEN0201 PAIR=%u ORDER=%s A_CYCLES=%" PRIu64 " B_CYCLES=%" PRIu64
            " A_HASH=%016" PRIx64 " B_HASH=%016" PRIx64 " EXACT=%d\n",
            pair, pair & 1u ? "BA" : "AB", cycles[0], cycles[1], hash[0], hash[1], same);
        if (!same) return 1;
    }
    return 0;
}

int main(int argc, char** argv)
{
    const unsigned old = _mm_getcsr();
    spu__rz_mark(1);
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    const int result = argc == 1 ? differential201(sm_stream0201_enabled()) :
        argc == 2 && !strcmp(argv[1], "--bench") ? bench201() : 2;
    _mm_setcsr(old);
    return result;
}
