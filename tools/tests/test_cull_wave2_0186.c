#define main test_native_cull_0168
#include "test_native_cull.c"
#undef main

int gt6_native_cull_0185(spu_context* ctx);

static int switch_off(const char* name)
{
    const char* value = getenv(name);
    return value && strcmp(value, "0") == 0;
}

static void check_case(int compare_0185)
{
    configure(1);
    copy_ctx(&a, &base);
    trace_ctx = &a;
    if (compare_0185) CHECK(gt6_native_cull_0185(&a) == 1);
    else orig_13D20(&a);
    const unsigned fp = _mm_getcsr();
    configure(1);
    copy_ctx(&b, &base);
    trace_ctx = &b;
    CHECK(gt6_native_cull_13d20(&b) == 1);
    CHECK(fp == _mm_getcsr());
    CHECK(!memcmp(a.gpr, b.gpr, sizeof a.gpr));
    CHECK(!memcmp(a.ls, b.ls, SPU_LS_SIZE));
    if (!compare_0185) b.pc = b.gpr[0]._u32[0];
    a.ls = b.ls = NULL;
    CHECK(!memcmp(&a, &b, sizeof a));
}

#ifdef GT6_CULL_TEST_COUNTS
extern uint64_t gt6_cull_test_shuffles[2];
#else
static ULONG64 cycle_batch(int (*fn)(spu_context*), unsigned reps)
{
    configure(1);
    copy_ctx(&a, &base);
    trace_ctx = &a;
    CHECK(fn(&a) == 1);
    const u128 r3 = base.gpr[3], r4 = base.gpr[4], r7 = base.gpr[7], r8 = base.gpr[8];
    ULONG64 start, stop;
    unsigned accepted = 0;
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &start));
    for (unsigned i = 0; i < reps; ++i) {
        a.gpr[3] = r3;
        a.gpr[4] = r4;
        a.gpr[7] = r7;
        a.gpr[8] = r8;
        accepted += (unsigned)fn(&a);
    }
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &stop));
    CHECK(accepted == reps);
    return stop - start;
}
#endif

int main(int argc, char** argv)
{
    if (argc < 2 || argc > 3) return 2;
    FILE* fixture = fopen(argv[1], "rb");
    if (!fixture) return 2;
    module_size = fread(module, 1, sizeof module, fixture);
    fclose(fixture);
    if (module_size != 77264u) return 2;
    g_gt6_pdi_leaves2 = 0;
    force_w = 11;
    if (argc == 3) {
#ifdef GT6_CULL_TEST_COUNTS
        if (strcmp(argv[2], "--counts")) return 2;
        const int rollback85 = switch_off("GT6_CULL_FAST_0185");
        const unsigned prefix = rollback85 ? 48u : 47u;
        unsigned eligible = 0;
        for (unsigned phase = 0; phase < 128; ++phase) {
            make_case(0, 48);
            base.gpr[7]._u32[0] = (base.gpr[7]._u32[0] & ~127u) | phase;
            const uint32_t bit0 = (base.gpr[4]._u32[0] << 3) + base.gpr[7]._u32[0];
            const uint32_t step = base.gpr[6]._u8[12 ^ 3];
            for (unsigned g = 0; g < prefix; ++g)
                eligible += ((bit0 + g * step) & 127u) <= 110u;
            configure(1);
            copy_ctx(&a, &base);
            trace_ctx = &a;
            CHECK(gt6_native_cull_13d20(&a) == 1);
        }
        const int old = rollback85 || switch_off("GT6_CULL_FAST_0186");
        CHECK(gt6_cull_test_shuffles[0] == (old ? 6u * eligible : 0u));
        CHECK(gt6_cull_test_shuffles[1] == (old ? 0u : 3u * eligible));
        printf("eligible=%u generic_decode_shuffles=%llu width11_decode_shuffles=%llu\n",
               eligible, (unsigned long long)gt6_cull_test_shuffles[0],
               (unsigned long long)gt6_cull_test_shuffles[1]);
#else
        if (strcmp(argv[2], "--bench")) return 2;
        const unsigned reps = 20000;
        for (unsigned pair = 0; pair < 4; ++pair) {
            make_case(0, 48);
            ULONG64 old, current;
            if (pair & 1u) {
                current = cycle_batch(gt6_native_cull_13d20, reps);
                old = cycle_batch(gt6_native_cull_0185, reps);
            } else {
                old = cycle_batch(gt6_native_cull_0185, reps);
                current = cycle_batch(gt6_native_cull_13d20, reps);
            }
            printf("pair=%u order=%s calls=%u groups/call=48 cycles_0185=%llu cycles_0186=%llu\n",
                   pair + 1u, (pair & 1u) ? "BA" : "AB", reps,
                   (unsigned long long)old, (unsigned long long)current);
        }
#endif
        return 0;
    }

    const int rollback85 = switch_off("GT6_CULL_FAST_0185");
    const int rollback86 = switch_off("GT6_CULL_FAST_0186");
    for (unsigned kind = 0; kind < 3; ++kind) {
        for (unsigned phase = 0; phase < 128; ++phase) {
            for (unsigned align = 0; align < 16; ++align) {
                make_case(kind, 1u + (phase + align) % 16u);
                base.gpr[7]._u32[0] = (base.gpr[7]._u32[0] & ~127u) | phase;
                base.gpr[3]._u32[0] = (base.gpr[3]._u32[0] & ~15u) | align;
                ++cases;
                check_case(rollback85 || rollback86);
            }
        }
    }
    static const unsigned spans[][2] = {
        {0x162E0, 16}, {0x165A0, 32}, {0x169E0, 48}, {0x165E0, 512}
    };
    make_case(0, 2);
    for (unsigned s = 0; s < sizeof spans / sizeof spans[0]; ++s) {
        for (unsigned i = 0; i < spans[s][1]; ++i) {
            const unsigned at = spans[s][0] + i;
            base.ls[at] ^= 1;
            expect_refused("mutated LS constant or table byte");
            base.ls[at] ^= 1;
        }
    }
    printf("vectors=%llu reference=%s GPRS=128 LS_BYTES=262144 BIT_DIFFS=0 refused=%llu\n",
           cases, rollback85 || rollback86 ? "0185" : "lifted", refused);
    return 0;
}
