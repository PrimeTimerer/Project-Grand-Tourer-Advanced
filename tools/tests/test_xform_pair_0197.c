/* Build as one TU with the production native SmoothMesh AVX2/FMA flags.
 * No arguments runs exactness checks; --bench runs only the bounded screen. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
void spu_overlay_note_ls_write(spu_context* ctx, uint32_t address, uint32_t size)
{ (void)ctx; (void)address; (void)size; abort(); }
void spu_ls_watch_slow(uint32_t address, int write, const uint8_t* bytes, uint32_t pc, uint32_t lr)
{ (void)address; (void)write; (void)bytes; (void)pc; (void)lr; abort(); }

enum { PAIR_IN197 = 0x8000, PAIR_SHUFFLES197 = 0x16a40, PROFILE197 = 5 };
enum { FINITE197, ZERO197, FLAGS197, FIRST_BAD197, LATE_BAD197, OVERFLOW197, STYLES197 };
static spu_context fixture197;
static uint8_t initial197[SPU_LS_SIZE], ls197[2][SPU_LS_SIZE];
static uint32_t rng197 = UINT32_C(0x14480197);

static uint32_t random197(void)
{
    rng197 ^= rng197 << 13;
    rng197 ^= rng197 >> 17;
    rng197 ^= rng197 << 5;
    return rng197;
}

static uint32_t finite197(void)
{
    const uint32_t r = random197();
    return (r & 0x807fffffu) | ((116u + ((r >> 23) & 15u)) << 23);
}

static u128 seed197(uint32_t n, uint32_t stride, uint32_t offset, unsigned style)
{
    static const uint32_t edges[] = {
        0u, 0x80000000u, 1u, 0x80000001u, 0x007fffffu, 0x807fffffu,
        0x00800000u, 0x80800000u, 0x7f7ffffeu, 0x7f7fffffu, 0x7f800000u,
        0xff800000u, 0x7f800001u, 0xff800001u, 0x7fc00001u, 0xffffffffu
    };
    upper188_seed(&fixture197, initial197, n);
    for (uint32_t i = 0; i < n; ++i) {
        uint8_t* in = initial197 + ((PAIR_IN197 + offset + i * stride) & ~15u);
        uint8_t* out = initial197 + UPPER188_OUT + i * 16u;
        for (unsigned lane = 0; lane < 4u; ++lane) {
            uint32_t value = finite197();
            if (style == ZERO197) value = edges[(i + lane) & 7u];
            if (style == FLAGS197 && lane == 3u) value = edges[i & 15u];
            if (style == FIRST_BAD197 && i == 0u && lane == 1u) value = 0x7f800001u;
            if (style == LATE_BAD197 && i == 6u && lane == 2u) value = 0xff800001u;
            if (style == OVERFLOW197 && i % 7u == 5u && lane == 0u) value = 0x40800000u;
            sm_write_be32(in + lane * 4u, value);
            sm_write_be32(out + lane * 4u, random197());
        }
    }
    for (unsigned lane = 0; lane < 16u; ++lane) {
        uint32_t value = finite197();
        if (style == ZERO197) value = edges[lane & 7u];
        if (style == OVERFLOW197 && lane < 4u) value = 0x7effffffu;
        sm_write_be32(initial197 + UPPER188_MAT + lane * 4u, value);
    }
    u128 scale;
    for (unsigned lane = 0; lane < 4u; ++lane)
        scale._u32[lane] = style == ZERO197 ? edges[lane] : finite197();
    return scale;
}

static void range197(uint8_t* ls, uint32_t n, uint32_t stride, uint32_t offset,
                     u128 scale, int options)
{
    sm_14480_range(ls, ls, ls + PAIR_SHUFFLES197, PAIR_IN197 + offset, UPPER188_OUT,
        stride, n, sm_load(ls + UPPER188_MAT), sm_load(ls + UPPER188_MAT + 16u),
        sm_load(ls + UPPER188_MAT + 32u), sm_load(ls + UPPER188_MAT + 48u), scale, options);
}

static uint32_t prefix197(uint8_t* ls, uint32_t n, uint32_t stride, u128 scale)
{
    return sm_pairs197(ls, ls, ls + PAIR_SHUFFLES197, PAIR_IN197, UPPER188_OUT,
        stride, n, sm_load(ls + UPPER188_MAT), sm_load(ls + UPPER188_MAT + 16u),
        sm_load(ls + UPPER188_MAT + 32u), sm_load(ls + UPPER188_MAT + 48u), scale, 0);
}

static int guards197(void)
{
    upper188_seed(&fixture197, initial197, 16u);
    upper188_enter_leaf(&fixture197);
    u128 matrix[4];
    if (!sm_xform_guard(&fixture197, fixture197.gpr, 1, matrix)) return 0;
    const u128 output = fixture197.gpr[3], input = fixture197.gpr[4];
    fixture197.gpr[3] = input;
    if (sm_xform_guard(&fixture197, fixture197.gpr, 1, matrix)) return 0;
    fixture197.gpr[3] = output;
    fixture197.gpr[4] = spu_pref_u32(SPU_LS_SIZE - 16u);
    if (sm_xform_guard(&fixture197, fixture197.gpr, 1, matrix)) return 0;
    fixture197.gpr[4] = input;
    const unsigned pg = UPPER188_OUT >> SPU_CODE_PAGE_SHIFT;
    fixture197.resident_code_pages[pg >> 6] = UINT64_C(1) << (pg & 63u);
    if (sm_xform_guard(&fixture197, fixture197.gpr, 1, matrix)) return 0;
    fixture197.resident_code_pages[pg >> 6] = 0;
    fixture197.int_enable = 1;
    fixture197.event_status = fixture197.event_mask = 1;
    if (sm_xform_guard(&fixture197, fixture197.gpr, 1, matrix)) return 0;

    const u128 scale = seed197(16u, 16u, 0u, LATE_BAD197);
    memcpy(ls197[0], initial197, sizeof initial197);
    _mm_setcsr(SPU_MXCSR_RZFZ);
    if (prefix197(ls197[0], 16u, 16u, scale) != 4u ||
        memcmp(ls197[0] + UPPER188_OUT + 64u, initial197 + UPPER188_OUT + 64u,
               SPU_LS_SIZE - UPPER188_OUT - 64u)) return 0;
    const unsigned unmasked = SPU_MXCSR_RZFZ & ~(unsigned)_MM_MASK_INVALID;
    memcpy(ls197[0], initial197, sizeof initial197);
    _mm_setcsr(unmasked);
    const uint32_t prefix = prefix197(ls197[0], 16u, 16u, scale);
    const unsigned csr = _mm_getcsr();
    _mm_setcsr(SPU_MXCSR_RZFZ);
    return !prefix && csr == unmasked && !memcmp(ls197[0], initial197, sizeof initial197);
}

static int differential197(void)
{
    static const uint32_t counts[] = {0, 1, 2, 3, 7, 8, 9, 11, 16, 24, 31, 65, 116, 192, 256, 257};
    static const uint32_t strides[] = {0, 1, 15, 16, 17, 23, 32, 48, 63, 128};
    unsigned trials = 0;
    uint64_t exact = 0;
    if (!guards197()) {
        fprintf(stderr, "XFORM_PAIR0197 guard or exceptional-prefix mismatch\n");
        return 1;
    }
    for (unsigned c = 0; c < sizeof counts / sizeof counts[0]; ++c)
    for (unsigned s = 0; s < sizeof strides / sizeof strides[0]; ++s)
    for (unsigned style = 0; style < STYLES197; ++style) {
        const uint32_t n = counts[c], stride = strides[s], offset = (trials * 5u) & 15u;
        const u128 scale = seed197(n, stride, offset, style);
        uint32_t fp[2];
        uint64_t falls[2];
        for (unsigned arm = 0; arm < 2u; ++arm) {
            memcpy(ls197[arm], initial197, sizeof initial197);
            _mm_setcsr(SPU_MXCSR_RZFZ | (trials & 0x3fu));
            sm_clip188 = (trials % 11u) != 0;
            sm_zero191 = (trials % 13u) != 0;
            sm_pairs197_mode = (int)arm;
            __atomic_store_n(&sm_14480_exact, 0, __ATOMIC_RELAXED);
            range197(ls197[arm], n, stride, offset, scale, 2);
            fp[arm] = _mm_getcsr();
            falls[arm] = __atomic_load_n(&sm_14480_exact, __ATOMIC_RELAXED);
        }
        const uint32_t end = UPPER188_OUT + n * 16u;
        if (fp[0] != fp[1] || falls[0] != falls[1] ||
            memcmp(ls197[0], ls197[1], sizeof initial197) ||
            memcmp(ls197[1], initial197, UPPER188_OUT) ||
            memcmp(ls197[1] + end, initial197 + end, SPU_LS_SIZE - end)) {
            fprintf(stderr, "XFORM_PAIR0197 trial=%u n=%u stride=%u style=%u FP=%08x/%08x exact=%" PRIu64 "/%" PRIu64 "\n",
                    trials, n, stride, style, fp[0], fp[1], falls[0], falls[1]);
            return 1;
        }
        exact += falls[0];
        ++trials;
    }
    if (!exact) return 1;
    printf("XFORM_PAIR0197 CASES=%u GUARDS=PASS ADVERSE_PREFIX=4 EXACT_VERTICES=%" PRIu64 " LS_DIFFS=0 FP_DIFFS=0\n",
           trials, exact);
    return 0;
}

static uint64_t hash197(const uint8_t* ls, uint32_t fp)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (uint32_t i = 0; i < SPU_LS_SIZE; ++i)
        hash = (hash ^ ls[i]) * UINT64_C(1099511628211);
    return (hash ^ fp) * UINT64_C(1099511628211);
}

static int bench197(void)
{
    static const uint32_t lengths[PROFILE197] = {24u, 65u, 116u, 192u, 256u};
    static const uint32_t strides[PROFILE197] = {16u, 16u, 32u, 48u, 16u};
    static uint8_t source[PROFILE197][SPU_LS_SIZE], work[2][PROFILE197][SPU_LS_SIZE];
    u128 scales[PROFILE197];
    uint64_t vertices = 0, grouped = 0;
    const uint32_t rounds = 3000u;
    const ULONGLONG deadline = GetTickCount64() + 18000u;
    sm_clip188 = sm_zero191 = 1;
    for (unsigned k = 0; k < PROFILE197; ++k) {
        scales[k] = seed197(lengths[k], strides[k], 0u, FINITE197);
        memcpy(source[k], initial197, SPU_LS_SIZE);
        memcpy(ls197[0], initial197, SPU_LS_SIZE);
        _mm_setcsr(SPU_MXCSR_RZFZ);
        const uint32_t done = prefix197(ls197[0], lengths[k], strides[k], scales[k]);
        if (done != (lengths[k] & ~3u)) return 1;
        vertices += lengths[k];
        grouped += done;
    }
    for (unsigned pair = 0; pair < 4u; ++pair) {
        uint64_t cycles[2], hash[2];
        uint32_t fp[2];
        for (unsigned turn = 0; turn < 2u; ++turn) {
            const unsigned arm = turn ^ (pair & 1u);
            sm_pairs197_mode = (int)arm;
            memcpy(work[arm], source, sizeof source);
            _mm_setcsr(SPU_MXCSR_RZFZ);
            ULONG64 begin, end;
            if (!QueryThreadCycleTime(GetCurrentThread(), &begin)) return 2;
            for (uint32_t round = 0; round < rounds; ++round) {
                for (unsigned k = 0; k < PROFILE197; ++k) {
                    sm_write_be32(work[arm][k] + PAIR_IN197 + (round % lengths[k]) * strides[k],
                                  0x3e800000u + 53u * round);
                    range197(work[arm][k], lengths[k], strides[k], 0, scales[k], 0);
                }
                if (!(round & 31u) && GetTickCount64() >= deadline) return 3;
            }
            if (!QueryThreadCycleTime(GetCurrentThread(), &end) || end <= begin) return 2;
            if (GetTickCount64() >= deadline) return 3;
            fp[arm] = _mm_getcsr();
            cycles[arm] = end - begin;
            hash[arm] = 0;
            for (unsigned k = 0; k < PROFILE197; ++k)
                hash[arm] = (hash[arm] ^ hash197(work[arm][k], fp[arm])) * UINT64_C(1099511628211);
        }
        const int equal = fp[0] == fp[1] && hash[0] == hash[1] &&
                          !memcmp(work[0], work[1], sizeof work[0]);
        printf("XFORM_PAIR_SCREEN0197 PAIR=%u ORDER=%s CALLS=%u VERTICES=%" PRIu64
               " B_GROUPED=%" PRIu64 " A_CYCLES=%" PRIu64 " B_CYCLES=%" PRIu64
               " A_HASH=%016" PRIx64 " B_HASH=%016" PRIx64 " EXACT=%d\n",
               pair, pair & 1u ? "BA" : "AB", rounds * PROFILE197, vertices * rounds,
               grouped * rounds, cycles[0], cycles[1], hash[0], hash[1], equal);
        if (!equal) return 1;
    }
    return 0;
}

int main(int argc, char** argv)
{
    const unsigned old = _mm_getcsr();
    spu__rz_mark(1);
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    const int result = argc == 1 ? differential197() :
        argc == 2 && !strcmp(argv[1], "--bench") ? bench197() : 2;
    _mm_setcsr(old);
    return result;
}
