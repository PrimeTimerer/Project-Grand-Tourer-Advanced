/* Generate img236_0185.inc with prepare_img236_0194.py. */
#include "gt6_img236_0194.h"
#define main img236_fixture_main
#include "test_img236_0190.c"
#undef main

static void last_fixture(unsigned row)
{
    (void)seed(12u);
    const uint32_t count = 1u + (row % 8u);
    g_spu_ls_watch_n = 0;
    initial.gpr[52]._u32[0] = 0x08000u + ((row >> 4) & 15u) * 16u;
    initial.gpr[53]._u32[0] = 0x18000u + ((row >> 3) & 15u) * 16u;
    initial.gpr[56]._u32[0] = initial.gpr[55]._u32[0] + count;
    switch (row % 8u) {
    case 0: initial.gpr[52]._u32[0] += 1u; break;
    case 1: initial.gpr[53]._u32[0] += 2u; break;
    case 2: mark_code(initial.gpr[52]._u32[0]); break;
    case 3: g_spu_ls_watch_n = 1; break;
    case 4: initial.gpr[53]._u32[0] = initial.gpr[52]._u32[0]; break;
    default:
        initial.gpr[52]._u32[0] += (row >> 4) & 12u;
        initial.gpr[53]._u32[0] += (row >> 6) & 12u;
        break;
    }
}

static int last_check(void)
{
    const char* env = getenv("GT6_IMG236_LAST_0194");
    const int active = !(env && !strcmp(env, "0"));
    const unsigned vectors = 1024u;
    uint32_t residues = 0;
    for (unsigned row = 0; row < vectors; ++row) {
        last_fixture(row);
        if (row & 8u) initial.gpr[56]._u32[0] = initial.gpr[55]._u32[0] + 1u;
        setup(&baseline, row & 16u ? external_a : NULL);
        setup(&candidate, row & 16u ? external_b : NULL);
        arm(0);
        if (row & 32u) __atomic_store_n(&g_gt6_spu_img236_fast, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&gt6_img236_last_0194_mode, 0, __ATOMIC_RELAXED);
        entries[0].run(&baseline);
        void (*const baseline_trampoline)(spu_context*) = SPU__TRAMP(&baseline);
        arm(1);
        __atomic_store_n(&gt6_img236_last_0194_mode, -1, __ATOMIC_RELAXED);
        const unsigned before = img236_last_admitted;
        entries[0].run(&candidate);
        const unsigned admitted = active && row % 8u >= 5u;
        if (admitted) {
            const uint32_t i = initial.gpr[56]._u32[0] - initial.gpr[55]._u32[0] - 1;
            const uint32_t d = (initial.gpr[52]._u32[0] + i * 132u) & 12u;
            residues |= 1u << (d | ((initial.gpr[53]._u32[0] & 12u) >> 2));
        }
        if (img236_last_admitted - before != admitted ||
            memcmp(baseline.ls, candidate.ls, SPU_LS_SIZE)) {
            fprintf(stderr, "IMG236_LAST_0194 row=%u LS_OR_ADMISSION_DIFF\n", row);
            return 1;
        }
        baseline.ls = candidate.ls = NULL;
        if (memcmp(&baseline, &candidate, sizeof baseline) ||
            baseline_trampoline != SPU__TRAMP(&candidate)) {
            fprintf(stderr, "IMG236_LAST_0194 row=%u CONTEXT_DIFF\n", row);
            return 1;
        }
    }
    if (active && residues != 0xffff) return 1;
    printf("IMG236_LAST_0194 VECTORS=%u ADMITTED=%u RESIDUES=%04x DIFFS=0\n",
        vectors, img236_last_admitted, residues);
    return 0;
}

static int last_screen(void)
{
    const unsigned calls = 12000u;
    const ULONGLONG deadline = GetTickCount64() + 10000u;
    last_fixture(5u);
    initial.gpr[56]._u32[0] = initial.gpr[55]._u32[0] + 5u;
    arm(1);
    for (unsigned pair = 0; pair < 4u; ++pair) {
        uint32_t before_hash = 0;
        for (unsigned side = 0; side < 2u; ++side) {
            const int active = (int)((pair + side) & 1u);
            __atomic_store_n(&gt6_img236_last_0194_mode, active, __ATOMIC_RELAXED);
            setup(&candidate, NULL);
            const unsigned before = img236_last_admitted;
            ULONG64 begin, end;
            if (!QueryThreadCycleTime(GetCurrentThread(), &begin)) return 2;
            for (unsigned call = 0; call < calls; ++call) {
                memcpy(candidate.gpr, initial.gpr, sizeof initial.gpr);
                candidate.pc = initial.pc;
                entries[0].run(&candidate);
                if (!(call & 1023u) && GetTickCount64() > deadline) return 3;
            }
            if (!QueryThreadCycleTime(GetCurrentThread(), &end)) return 2;
            const uint32_t hash = digest(&candidate);
            if ((side && hash != before_hash) || img236_last_admitted - before != (active ? calls : 0u))
                return 1;
            before_hash = hash;
            printf("IMG236_SCREEN0194 PAIR=%u ARM=%c CYCLES=%llu CALLS=%u LIFTED_RMW=%u BULK_BYTES=%u HASH=%08x\n",
                pair, 'A' + active, end - begin, calls, active ? 0u : 33u * calls,
                active ? 132u * calls : 0u, hash);
        }
    }
    return 0;
}

int main(int argc, char** argv)
{
    initial.ls = initial.ls_store;
    for (uint32_t address = 0; address < SPU_LS_SIZE; address += 4u)
        spu_ls_write32(&initial, address, next_word());
    _mm_setcsr((_mm_getcsr() & ~_MM_ROUND_MASK) | _MM_ROUND_TOWARD_ZERO);
    spu__rz_mark(1);
    if (argc == 2 && !strcmp(argv[1], "--screen")) return last_screen();
    return argc == 1 ? last_check() : 2;
}
