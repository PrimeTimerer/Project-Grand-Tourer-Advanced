/* Reuse the original fixture builder, callbacks and refusal checks. */
#define main test_native_cull_0168
#include "test_native_cull.c"
#undef main

int gt6_native_cull_0184(spu_context* ctx);
static int rollback85;
static void compare_0185(void)
{
    configure(1);
    copy_ctx(&a, &base);
    trace_ctx = &a;
    if (rollback85) CHECK(gt6_native_cull_0184(&a) == 1);
    else orig_13D20(&a);
    const unsigned fp = _mm_getcsr();
    configure(1);
    copy_ctx(&b, &base);
    trace_ctx = &b;
    CHECK(gt6_native_cull_13d20(&b) == 1);
    CHECK(fp == _mm_getcsr());
    CHECK(!memcmp(a.gpr, b.gpr, sizeof a.gpr));
    CHECK(!memcmp(a.ls, b.ls, SPU_LS_SIZE));
    if (!rollback85) b.pc = b.gpr[0]._u32[0];
    a.ls = b.ls = NULL;
    CHECK(!memcmp(&a, &b, sizeof a));
}

static uint64_t cycle_batch(int (*fn)(spu_context*), unsigned reps)
{
    configure(1);
    copy_ctx(&a, &base);
    trace_ctx = &a;
    CHECK(fn(&a) == 1);
    const uint32_t output = base.gpr[3]._u32[0];
    const u128 r4 = base.gpr[4], r7 = base.gpr[7], r8 = base.gpr[8];
    ULONG64 start, stop;
    unsigned accepted = 0;
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &start));
    for (unsigned i = 0; i < reps; ++i) {
        a.gpr[3]._u32[0] = output;
        a.gpr[4] = r4;
        a.gpr[7] = r7; a.gpr[8] = r8;
        accepted += (unsigned)fn(&a);
    }
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &stop));
    CHECK(accepted == reps);
    return stop - start;
}

int main(int argc, char** argv)
{
    if (argc < 2 || argc > 3 || (argc == 3 && strcmp(argv[2], "--bench")))
        return 2;
    if (argc == 3) {
        FILE* m = fopen(argv[1], "rb");
        if (!m) return 2;
        module_size = fread(module, 1, sizeof module, m);
        fclose(m);
        if (module_size != 77264u) return 2;
        force_w = 11;
        for (unsigned kind = 0; kind < 2; ++kind) {
            make_case(kind, 48);
            const unsigned reps = 20000;
            const uint64_t a0 = cycle_batch(gt6_native_cull_0184, reps);
            const uint64_t b0 = cycle_batch(gt6_native_cull_13d20, reps);
            const uint64_t b1 = cycle_batch(gt6_native_cull_13d20, reps);
            const uint64_t a1 = cycle_batch(gt6_native_cull_0184, reps);
            printf("kind=%u calls/batch=%u groups/batch=%u validated_bytes/batch=%u "
                   "record_loads/batch=%u ABBA_cycles=%llu,%llu,%llu,%llu\n",
                   kind, reps, reps * 48u, reps * 608u, reps * 48u * 12u,
                   (unsigned long long)a0, (unsigned long long)b0,
                   (unsigned long long)b1, (unsigned long long)a1);
        }
        return 0;
    }

    if (test_native_cull_0168(argc, argv)) return 1;
    const char* toggle = getenv("GT6_CULL_FAST_0185");
    rollback85 = toggle && *toggle == '0';
    g_gt6_pdi_leaves2 = 0;
    for (unsigned i = 0; i < 100000; ++i) {
        force_w = 1u + (i / 3u) % 13u;
        make_case(i % 3u, 1u + i % 11u);
        if (force_w == 13u) base.gpr[3]._u32[0] += 0x4000u;
        compare_0185();
    }

    static const unsigned spans[][2] = {
        {0x162E0, 16}, {0x165A0, 32}, {0x169E0, 48}, {0x165E0, 512}
    };
    force_w = 11;
    make_case(0, 1);
    for (unsigned s = 0; s < sizeof spans / sizeof spans[0]; ++s) {
        for (unsigned i = 0; i < spans[s][1]; ++i) {
            const unsigned at = spans[s][0] + i;
            base.ls[at] ^= 1;
            expect_refused("mutated LS constant or table byte");
            base.ls[at] ^= 1;
        }
    }
    printf("R1 vectors=100000 reference=%s GPRS=128 LS_BYTES=262144 BIT_DIFFS=0 "
           "mutated_bytes_rejected=608\n", rollback85 ? "0184" : "lifted");
    return 0;
}
