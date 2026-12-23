/* Generate img249_body_0192.inc with prepare_spuprod_0194.py.
 * Share the original fixture setup and retain all three lifted variants. */
#include "gt6_img249_0194.h"
#define main body192_fixture_main
#include "test_body_0192.c"
#undef main

static body_fn const unpack[] = {body_unpack_13220, body_unpack_13790};

static void producer_seed(unsigned branch, unsigned count, unsigned kind, unsigned bit)
{
    const u128 high = {._u32 = {0x08090a0b, 0x18191a1b, 0x0c0d0e0f, 0x1c1d1e1f}};
    const u128 low = {._u32 = {0x00010203, 0x10111213, 0x04050607, 0x14151617}};
    body_seed(branch, count, kind);
    const unsigned hi = branch == BODY_FIRST ? 63u : 55u;
    const unsigned lo = branch == BODY_FIRST ? 70u : 39u;
    memcpy(&seed.gpr[hi], &high, sizeof high);
    memcpy(&seed.gpr[lo], &low, sizeof low);
    if (bit < 256u) seed.gpr[bit < 128u ? hi : lo]._u8[(bit & 127u) >> 3] ^= (uint8_t)(1u << (bit & 7u));
}

static void producer_compare(unsigned branch, unsigned run, int admitted)
{
    unsigned counts[2];
    unsigned fp[2];
    spu_context* const states[2] = {&a, &b};
    const body_fn reference = run ? staged[branch] : original[branch];
    const body_fn targets[2] = {reference, unpack[branch]};
    for (unsigned side = 0; side < 2; ++side) {
        _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
        body_copy(states[side]);
        body_continuations = 0;
        const unsigned prior = unpack_admitted;
        targets[side](states[side]);
        CHECK(unpack_admitted == prior + side * (unsigned)admitted);
        counts[side] = body_continuations;
        fp[side] = _mm_getcsr();
        states[side]->ls = NULL;
    }
    CHECK(counts[0] == counts[1] && fp[0] == fp[1]);
    CHECK(SPU__TRAMP(&a) == SPU__TRAMP(&b));
    CHECK(!memcmp(&a, &b, sizeof a));
}

static void producer_cases(void)
{
    const char* env = getenv("GT6_IMG249_UNPACK_0194");
    const int default_mode = !(env && !strcmp(env, "0"));
    for (unsigned branch = BODY_FIRST; branch <= BODY_SECOND; ++branch) {
        for (unsigned bit = 0; bit < 256u; ++bit) {
            producer_seed(branch, 1u + bit % 31u, 0, bit);
            producer_compare(branch, 0, 0);
        }
        for (unsigned i = 0; i < 80u; ++i) {
            const unsigned kind = i % 5u;
            producer_seed(branch, 1u + i / 5u, kind, 256);
            producer_compare(branch, i & 1u, default_mode && kind < 3u);
            g_spu_ls_watch_n = 0;
        }
    }
    printf("IMG249_UNPACK_0194 CASES=672 SINGLE_BIT_MUTATIONS=512 ADMITTED=%u MISMATCHES=0\n", unpack_admitted);
}

static void producer_cycles(void)
{
    const unsigned calls = 4096u;
    const ULONGLONG deadline = GetTickCount64() + 10000u;
    for (unsigned branch = BODY_FIRST; branch <= BODY_SECOND; ++branch) {
        const unsigned count = branch == BODY_FIRST ? 24u : 16u;
        const unsigned shuffles = calls * count * (branch == BODY_FIRST ? 16u : 32u);
        producer_seed(branch, count, 0, 256);
        for (unsigned pair = 0; pair < 4u; ++pair) {
            for (unsigned side = 0; side < 2u; ++side) {
                const int active = (int)((pair + side) & 1u);
                gt6_img249_unpack_0194_mode = active;
                body_copy(&a);
                const unsigned prior = unpack_admitted;
                ULONG64 begin, end;
                _mm_setcsr(SPU_MXCSR_RZFZ);
                CHECK(QueryThreadCycleTime(GetCurrentThread(), &begin));
                for (unsigned call = 0; call < calls; ++call) {
                    memcpy(a.gpr, seed.gpr, sizeof a.gpr);
                    a.pc = seed.pc;
                    unpack[branch](&a);
                    if (!(call & 1023u)) CHECK(GetTickCount64() <= deadline);
                }
                CHECK(QueryThreadCycleTime(GetCurrentThread(), &end));
                CHECK(unpack_admitted == prior + (active ? calls : 0));
                if (!side) {
                    memcpy(&b, &a, sizeof b);
                } else {
                    CHECK(!memcmp(&a, &b, sizeof a));
                }
                printf("IMG249_SCREEN0194 PC=%05X PAIR=%u ARM=%c CYCLES=%llu CALLS=%u SHUFB192=%u UNPACK=%u\n",
                    seed.pc, pair, 'A' + active, end - begin, calls,
                    active ? 0u : shuffles, active ? shuffles : 0u);
            }
        }
    }
}

int main(int argc, char** argv)
{
    const unsigned csr = _mm_getcsr();
    spu__rz_mark(1);
    if (argc == 2 && !strcmp(argv[1], "--screen")) producer_cycles();
    else {
        CHECK(argc == 1);
        producer_cases();
    }
    _mm_setcsr(csr);
    return 0;
}
