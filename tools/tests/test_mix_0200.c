/* --check is untimed. --bench is the one optional four-pair coupled run. */
#define main original_pair_0197
#include "test_xform_pair_0197.c"
#undef main
void prepare_paths200(int mode);
uint32_t run_paths200(unsigned frame, unsigned* copies, unsigned* hits);
void close_paths200(void);
enum { FRAMES200 = 120, RUNS200 = 4 };
typedef struct {
    uint64_t cycles, ticks;
    unsigned frame, copies, hits, digest, fp;
} frame200;
static frame200 samples200[2][FRAMES200];

int main(int argc, char** argv)
{
    if (argc != 2 || (strcmp(argv[1],"--check") && strcmp(argv[1],"--bench"))) return 2;
    const int timing = !strcmp(argv[1],"--bench");
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    const u128 scale = seed197(192, 32, 0, FINITE197);
    const unsigned count = timing ? FRAMES200 : 8u;
    LARGE_INTEGER hz = {0};
    if (timing && !QueryPerformanceFrequency(&hz)) return 1;
    for (unsigned pair = 0; pair < (timing ? RUNS200 : 1u); ++pair) {
        for (unsigned side = 0; side < 2; ++side) {
            const unsigned arm = (side + pair) & 1u;
            sm_bounds0200_mode = (int)arm;
            prepare_paths200((int)arm);
            memcpy(ls197[arm], initial197, sizeof(initial197));
            _mm_setcsr(SPU_MXCSR_RZFZ);
            for (unsigned i = 0; i < count + 4u; ++i) {
                ULONG64 start = 0, end = 0;
                LARGE_INTEGER first = {0}, last = {0};
                unsigned copies = 0, hits = 0;
                if (timing && (!QueryPerformanceCounter(&first) ||
                               !QueryThreadCycleTime(GetCurrentThread(),&start))) return 1;
                unsigned digest = run_paths200(i, &copies, &hits);
                for (unsigned j = 0; j < 128u; ++j) {
                    sm_write_be32(ls197[arm] + PAIR_IN197 + ((i+j)%192u)*32u, 0x3e800000u + 37u*i+j);
                    range197(ls197[arm], 192, 32, 0, scale, 0);
                    digest += ls197[arm][UPPER188_OUT + j * 16u];
                }
                if (timing && (!QueryThreadCycleTime(GetCurrentThread(),&end) ||
                               !QueryPerformanceCounter(&last))) return 1;
                if (i >= 4u) samples200[arm][i-4u] = (frame200){
                    end-start, (uint64_t)(last.QuadPart-first.QuadPart), i-4u, copies, hits, digest, _mm_getcsr()};
            }
        }
        if (memcmp(ls197[0],ls197[1],sizeof(initial197))) return 1;
        for (unsigned f = 0; f < count; ++f) {
            const frame200 a = samples200[0][f], b = samples200[1][f];
            if (a.digest != b.digest || a.fp != b.fp || a.hits != b.hits ||
                (f%4u == 3u ? a.copies != b.copies : b.copies >= a.copies)) return 1;
            if (timing) printf("%u,%u,%llu,%llu,%llu,%llu,%u,%u,%u,%u,%lld\n",
                pair, f, a.cycles, b.cycles, a.ticks, b.ticks, a.copies, b.copies, a.hits, a.digest, hz.QuadPart);
        }
    }
    close_paths200();
    if (!timing) puts("MIX200 EXACT=1 HOT_HITS_PRESERVED=1 COLD_REDUCED=1");
    return 0;
}
