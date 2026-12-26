/* Standalone unit test & micro-benchmark for gt6_carkeep_0222.h.
 * Compile C11:
 *   clang-cl /nologo /TC /std:c11 /O2 /W4 /WX test_carkeep_0222.c /I .
 * Compile C++17 header check:
 *   clang-cl /nologo /TP /std:c++17 /O2 /W4 /WX test_carkeep_0222.c /I .
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gt6_carkeep_0222.h"

#define CHECK_CK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static int test_promotion_policy(void)
{
    gt6_ck_cache_t ck;
    CHECK_CK(gt6_ck_init(&ck, 0x50000000u, 256u * 1024u * 1024u, 4096u, GT6_CK_MODE_ON));

    gt6_ck_key128_t k = gt6_ck_make_key(0x101u, 0x22u, 0x20001000u, 0x1111ULL, 0x2222ULL, 0u);
    int promote = 0;

    /* 1st sight: SEEN only, no promotion, no slab bytes used */
    const gt6_ck_entry_t* e = gt6_ck_lookup(&ck, k, 0u, &promote);
    CHECK_CK(e == NULL);
    CHECK_CK(promote == 0);
    CHECK_CK(ck.stats.bytes_used == 0u);
    CHECK_CK(ck.stats.misses == 1u);

    /* 2nd sight: requests promotion */
    e = gt6_ck_lookup(&ck, k, 0u, &promote);
    CHECK_CK(e == NULL);
    CHECK_CK(promote == 1);
    CHECK_CK(ck.stats.misses == 2u);

    e = gt6_ck_promote(&ck, k, 0u, 4096u, 1024u, 512u, 0x3u);
    CHECK_CK(e != NULL);
    CHECK_CK(e->state == GT6_CK_ENTRY_KEPT);
    CHECK_CK((e->facing_flags & GT6_CK_RSX_KEPT_FACING) != 0u);
    CHECK_CK(ck.stats.promotions == 1u);
    CHECK_CK(ck.stats.bytes_used > 0u);

    /* 3rd sight: HIT */
    e = gt6_ck_lookup(&ck, k, 0u, &promote);
    CHECK_CK(e != NULL);
    CHECK_CK(promote == 0);
    CHECK_CK(ck.stats.hits == 1u);

    gt6_ck_destroy(&ck);
    return 0;
}

static int test_16car_full_lod_hit_rate(void)
{
    gt6_ck_cache_t ck;
    CHECK_CK(gt6_ck_init(&ck, 0x50000000u, 256u * 1024u * 1024u, 4096u, GT6_CK_MODE_ON));

    const uint32_t cars = 16u;
    const uint32_t batches = 90u;
    const uint32_t frames = 120u;
    uint64_t total_lookups = 0u;
    ULONG64 c0 = 0, c1 = 0;

    QueryThreadCycleTime(GetCurrentThread(), &c0);
    for (uint32_t f = 0; f < frames; ++f) {
        for (uint32_t car = 0; car < cars; ++car) {
            uint64_t pose_hash = gt6_ck_mix64((uint64_t)car * 0x10001ULL + 7ULL);
            for (uint32_t b = 0; b < batches; ++b) {
                /* GT6_SMOOTH_LOD=full clamps y <= 1.0f -> bucket 0 */
                uint8_t bucket = gt6_ck_lod_bucket(0.75f);
                gt6_ck_key128_t k = gt6_ck_make_key(
                    0x9039u, b & 15u, 0x30000000u + car * 0x100000u + b * 0x400u,
                    gt6_ck_mix64((uint64_t)car * 997ULL + b), pose_hash, bucket);
                int promote = 0;
                const gt6_ck_entry_t* e = gt6_ck_lookup(&ck, k, bucket, &promote);
                total_lookups++;
                if (!e && promote) {
                    (void)gt6_ck_promote(&ck, k, bucket, 8192u, 2048u, 1024u, 0x1u);
                }
            }
        }
    }
    QueryThreadCycleTime(GetCurrentThread(), &c1);

    const double hit_rate = (double)ck.stats.hits * 100.0 / (double)total_lookups;
    const double cycles_per_lookup = (double)(c1 - c0) / (double)total_lookups;
    printf("16car_full_lod: lookups=%llu hits=%llu rate=%.2f%% evictions=%llu bytes=%.2fMB cycles/lookup=%.1f\n",
           (unsigned long long)total_lookups,
           (unsigned long long)ck.stats.hits,
           hit_rate,
           (unsigned long long)ck.stats.evictions,
           (double)ck.stats.bytes_used / (1024.0 * 1024.0),
           cycles_per_lookup);

    CHECK_CK(hit_rate > 98.0);
    CHECK_CK(ck.stats.evictions == 0u);
    CHECK_CK(ck.stats.promotions == (uint64_t)(cars * batches));
    gt6_ck_destroy(&ck);
    return 0;
}

static int test_lod_quantizer(void)
{
    CHECK_CK(gt6_ck_lod_bucket(-2.0f) == 0u);
    CHECK_CK(gt6_ck_lod_bucket(0.0f) == 0u);
    CHECK_CK(gt6_ck_lod_bucket(0.5f) == 0u);
    CHECK_CK(gt6_ck_lod_bucket(1.0f) == 0u);
    CHECK_CK(gt6_ck_lod_bucket(1.05f) == 1u);
    CHECK_CK(gt6_ck_lod_bucket(1.99f) == 1u);
    CHECK_CK(gt6_ck_lod_bucket(2.0f) == 2u);
    CHECK_CK(gt6_ck_lod_bucket(3.9f) == 2u);
    CHECK_CK(gt6_ck_lod_bucket(10.0f) == 4u);
    CHECK_CK(gt6_ck_lod_bucket(25.0f) == 5u);
    CHECK_CK(gt6_ck_lod_bucket(100000.0f) == 15u);
    return 0;
}

static int test_frustum_and_kept_ea(void)
{
    CHECK_CK(gt6_ck_classify_bbox(5.0f, 10.0f, 1.0f, 100.0f, 0u) == GT6_CK_DRAW_KEPT);
    CHECK_CK(gt6_ck_classify_bbox(0.5f, 2.0f, 1.0f, 100.0f, 0u) == GT6_CK_FALLBACK_SPU);
    CHECK_CK(gt6_ck_classify_bbox(0.1f, 0.9f, 1.0f, 100.0f, 0u) == GT6_CK_SKIP);
    CHECK_CK(gt6_ck_classify_bbox(101.0f, 120.0f, 1.0f, 100.0f, 0u) == GT6_CK_SKIP);
    CHECK_CK(gt6_ck_classify_bbox(5.0f, 10.0f, 1.0f, 100.0f, 4u) == GT6_CK_SKIP);

    gt6_ck_cache_t ck;
    CHECK_CK(gt6_ck_init(&ck, 0x50000000u, 0x10000000u, 256u, GT6_CK_MODE_ON));
    CHECK_CK(gt6_ck_is_kept_ea(&ck, 0x4FFFFFFFu, 4u) == 0);
    CHECK_CK(gt6_ck_is_kept_ea(&ck, 0x50000000u, 16u) == 1);
    CHECK_CK(gt6_ck_is_kept_ea(&ck, 0x5FFFFFF0u, 16u) == 1);
    CHECK_CK(gt6_ck_is_kept_ea(&ck, 0x5FFFFFF0u, 17u) == 0);
    CHECK_CK(gt6_ck_is_kept_ea(&ck, 0xFFFFFFFFu, 16u) == 0);
    CHECK_CK(gt6_ck_is_kept_ea(&ck, 0x50000000u, 0u) == 0);
    gt6_ck_destroy(&ck);
    return 0;
}

static int test_parity_mode_and_eviction(void)
{
    gt6_ck_cache_t ck;
    /* Tiny 32 KB slab to force wraparound/eviction */
    CHECK_CK(gt6_ck_init(&ck, 0x50000000u, 32768u, 128u, GT6_CK_MODE_PARITY));

    uint8_t a[64], b[64];
    memset(a, 0x5A, sizeof a);
    memset(b, 0x5A, sizeof b);
    CHECK_CK(gt6_ck_parity_compare(&ck, a, b, sizeof a) == 1);
    b[31] ^= 0x01;
    CHECK_CK(gt6_ck_parity_compare(&ck, a, b, sizeof a) == 0);
    CHECK_CK(ck.stats.parity_checks == 2u);
    CHECK_CK(ck.stats.parity_mismatches == 1u);

    for (uint32_t i = 0; i < 8u; ++i) {
        gt6_ck_key128_t k = gt6_ck_make_key(1u, i, 0x1000u + i, i, i, 0u);
        CHECK_CK(gt6_ck_promote(&ck, k, 0u, 8192u, 4096u, 128u, 0u) != NULL);
    }
    CHECK_CK(ck.stats.evictions >= 2u);
    CHECK_CK(ck.epoch >= 3u);

    gt6_ck_note_skip(&ck);
    gt6_ck_note_fallback_near(&ck);
    CHECK_CK(ck.stats.skips_frustum == 1u);
    CHECK_CK(ck.stats.fallbacks_near == 1u);

    gt6_ck_destroy(&ck);
    return 0;
}

int main(void)
{
    int rc = 0;
    rc |= test_promotion_policy();
    rc |= test_16car_full_lod_hit_rate();
    rc |= test_lod_quantizer();
    rc |= test_frustum_and_kept_ea();
    rc |= test_parity_mode_and_eviction();
    if (rc == 0) {
#ifdef __cplusplus
        printf("PASS test_carkeep_0222 [C++17] (5/5 groups)\n");
#else
        printf("PASS test_carkeep_0222 [C11] (5/5 groups)\n");
#endif
    }
    return rc;
}
