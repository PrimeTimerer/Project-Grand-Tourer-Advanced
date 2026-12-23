
/* --pack is the QTC upload-only screen. --bench is the optional single
 * combined AB/BA run. --check validates every byte without any clocks. */
#define main original_pair201
#include "test_xform_pair_0197.c"
#undef main
#define TRI_MIX201
#define TRI_QTC201
#define main original_tri201
#include "test_tri_0201.c"
#undef main

void open_paths201(void);
void close_paths201(void);
uint32_t run_paths201(unsigned frame, int arm, unsigned* written, unsigned* hits,
                      unsigned* compact, int verify);
enum { FRAMES201 = 120 };
typedef struct {
    uint64_t cycles, ticks;
    unsigned written, hits, packed, digest, fp;
} frame201;
static frame201 samples201[2][FRAMES201];

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const int check = !strcmp(argv[1], "--check");
    const int pack_only = !strcmp(argv[1], "--pack");
    if (!check && !pack_only && strcmp(argv[1], "--bench")) return 2;
    LARGE_INTEGER hz = {0};
    if (!check && !QueryPerformanceFrequency(&hz)) return 2;
    (void)smc;
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_pairs197_mode = sm_clip188 = sm_zero191 = sm_bounds0200_mode = 1;
    const u128 scale = seed197(256, 32, 0, FINITE197);
    const unsigned count = check ? 8u : pack_only ? 32u : FRAMES201;
    const HANDLE thread = GetCurrentThread();
    open_paths201();
    for (unsigned pair = 0; pair < (check ? 1u : 4u); ++pair) {
        init201(32, 4, 0, 0);
        for (unsigned side = 0; side < 2; ++side) {
            const unsigned arm = (side + pair) & 1u;
            sm_stream0201_mode = (int)arm;
            gt6_tri201_mode = (int)arm;
            memcpy(ls197[arm], initial197, sizeof(initial197));
            _mm_setcsr(SPU_MXCSR_RZFZ);
            for (unsigned i = 0; i < count + 4u; ++i) {
                ULONG64 start = 0, end = 0;
                LARGE_INTEGER first = {0}, last = {0};
                unsigned written = 0, hits = 0, packed = 0;
                if (!check && (!QueryPerformanceCounter(&first) ||
                               !QueryThreadCycleTime(thread,&start))) return 1;
                unsigned digest = run_paths201(i, (int)arm, &written, &hits, &packed, check);
                if (!pack_only) for (unsigned j = 0; j < 128u; ++j) {
                    sm_write_be32(ls197[arm] + PAIR_IN197 + ((i+j)&255u)*32u,
                                  0x3e800000u + 37u*i+j);
                    range197(ls197[arm], 256, 32, 0, scale, 0);
                    digest += ls197[arm][UPPER188_OUT + j * 16u];
                    spu_context* c = &ctx[arm];
                    c->pc = 0x68a0u;
                    c->gpr[9]._u32[0] = 0x2020u;
                    c->gpr[18]._u32[0] = c->gpr[91]._u32[0] = 0u;
                    c->gpr[21]._u32[0] = 3u * (3u + (i+j)%28u);
                    fast_68A0(c);
                    digest += c->gpr[91]._u32[0] + c->gpr[70]._u32[1];
                }
                if (!check && (!QueryThreadCycleTime(thread,&end) ||
                               !QueryPerformanceCounter(&last))) return 1;
                if (i >= 4u) samples201[arm][i-4u] = (frame201){
                    end-start, (uint64_t)(last.QuadPart-first.QuadPart), written, hits, packed, digest, _mm_getcsr()};
            }
        }
        if (memcmp(ls197[0],ls197[1],sizeof(initial197)) || memcmp(ls[0],ls[1],SPU_LS_SIZE) ||
            memcmp(ctx[0].gpr,ctx[1].gpr,sizeof(ctx[0].gpr))) return 1;
        uint64_t ca=0, cb=0, ba=0, bb=0;
        unsigned packed=0, hits=0;
        for (unsigned f = 0; f < count; ++f) {
            const frame201 a = samples201[0][f], b = samples201[1][f];
            if (a.digest != b.digest || a.fp != b.fp || a.hits != b.hits ||
                a.packed || !b.packed || b.written >= a.written) {
                fprintf(stderr, "mismatch %u digest=%u/%u hits=%u/%u bytes=%u/%u packed=%u/%u\n",
                    f,a.digest,b.digest,a.hits,b.hits,a.written,b.written,a.packed,b.packed);
                return 1;
            }
            ca+=a.cycles; cb+=b.cycles; ba+=a.written; bb+=b.written; packed+=b.packed; hits+=b.hits;
            if (!check && !pack_only) printf("%u,%u,%llu,%llu,%llu,%llu,%u,%u,%u,%u,%u,%lld\n",
                pair,f,a.cycles,b.cycles,a.ticks,b.ticks,a.written,b.written,b.packed,a.hits,a.digest,hz.QuadPart);
        }
        if (check || pack_only) printf("TRAFFIC201 PAIR=%u ORDER=%s A_CYCLES=%llu B_CYCLES=%llu "
            "A_BYTES=%llu B_BYTES=%llu PACKED=%u HITS=%u EXACT=1\n",
            pair,pair&1u?"BA":"AB",ca,cb,ba,bb,packed,hits);
    }
    close_paths201();
    return 0;
}
