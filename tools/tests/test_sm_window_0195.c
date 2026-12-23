/* Standalone differential and QTC screen for the 11B30 window kernel.
 * Compile with the production AVX2/FMA and exact floating-point flags. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GT6_SM_WINDOW_TEST 1
static uint64_t sm_window195_count;
#include "gt6_native_smoothmesh.c"

volatile int g_spu_direct = 1;
uint8_t g_spu_stack_reset_hint[1024];
int g_spu_ls_watch_n;

void spu_overlay_note_ls_write(spu_context* ctx, uint32_t address, uint32_t size)
{
    (void)ctx; (void)address; (void)size;
    abort();
}

void spu_ls_watch_slow(uint32_t address, int write, const uint8_t* bytes, uint32_t pc, uint32_t lr)
{
    (void)address; (void)write; (void)bytes; (void)pc; (void)lr;
    abort();
}

enum { WINDOW_GOOD, WINDOW_CONSTANT, WINDOW_DYNAMIC, WINDOW_EXCEPTION, WINDOW_WIDE };
enum { OUTPUT_CANARY = 0xa9, INPUT_CANARY = 0x73, TIMING_CASES = 5, TIMING_OUTPUT = 16384 };

typedef struct {
    uint8_t* base;
    uint8_t* end;
} window_pages;

typedef struct {
    uint32_t n, phase, stride, out_lo, out_stride, fsm;
    uint32_t off[4], rotate[4], mask[4];
    u128 scale, bias;
    int bad_lanes;
} window_case;

static uint32_t random195_state = 0x11b30195u;

static uint32_t random195(void)
{
    random195_state ^= random195_state << 13;
    random195_state ^= random195_state >> 17;
    random195_state ^= random195_state << 5;
    return random195_state;
}

static int allocate195(window_pages* pages, size_t minimum)
{
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const size_t page = info.dwPageSize;
    const size_t bytes = ((minimum + page - 1u) / page) * page;
    pages->base = VirtualAlloc(NULL, bytes + page, MEM_RESERVE, PAGE_NOACCESS);
    if (!pages->base) return 0;
    pages->end = pages->base + bytes;
    /* The final reserved page is inaccessible. The last valid byte of the
     * logical source and destination is immediately before that page. */
    return VirtualAlloc(pages->base, bytes, MEM_COMMIT, PAGE_READWRITE) != NULL;
}

static window_case config195(uint32_t n, uint32_t phase, uint32_t stride, unsigned style, unsigned kind)
{
    static const uint32_t offsets[][4] = {{0, 0, 0, 0}, {0, 5, 41, 89}, {0, 7, 53, 96}};
    static const uint32_t widths[][4] = {{0, 1, 7, 23}, {23, 16, 12, 3}, {9, 2, 22, 0}};
    window_case c = {0};
    c.n = n;
    c.phase = phase;
    c.stride = stride;
    c.out_lo = style & 3u;
    c.out_stride = (style & 1u) ? 48u : 16u;
    c.fsm = style % 3u == 1u ? 10u : 15u;
    for (unsigned lane = 0; lane < 4u; ++lane) {
        c.off[lane] = offsets[style % 3u][lane];
        c.rotate[lane] = ((c.fsm >> (3u - lane)) & 1u) ? 23u : 0u;
        c.mask[lane] = sm_11b30_mask(widths[style % 3u][lane]);
        c.scale._u32[lane] = 0x3e800000u + (lane << 21);
        c.bias._u32[lane] = 0xc0000000u;
    }
    if (kind == WINDOW_CONSTANT || kind == WINDOW_DYNAMIC) {
        c.bad_lanes = 1;
        c.mask[0] = kind == WINDOW_CONSTANT ? 0u : sm_11b30_mask(23u);
        c.scale._u32[0] = 0x7f800001u;
    } else if (kind == WINDOW_EXCEPTION) {
        c.mask[0] = 0u;
        c.scale._u32[0] = 0x7f000000u;
        c.bias._u32[0] = 0;
    } else if (kind == WINDOW_WIDE) {
        c.off[3] = (style & 1u) ? 97u : 104u;
    }
    return c;
}

static size_t input_bytes195(const window_case* c)
{
    return (size_t)((c->phase + (c->n ? c->n - 1u : 0u) * c->stride + c->off[3]) / 8u) + 4u;
}

static size_t output_bytes195(const window_case* c)
{
    return c->n ? (size_t)c->out_lo + (c->n - 1u) * c->out_stride + 16u : 0u;
}

static uint32_t expected195(const window_case* c, unsigned kind)
{
    if (c->n < 32u || !c->stride || c->off[3] > 96u ||
        kind == WINDOW_DYNAMIC || kind == WINDOW_EXCEPTION) return 0;
    const size_t bytes = input_bytes195(c);
    uint32_t i = 0;
    for (; i + 1u < c->n; i += 2u)
        if ((c->phase + (i + 1u) * c->stride) / 8u + 16u > bytes) break;
    return i;
}

static void dispatch195(const window_case* c, const uint8_t* input, uint8_t* output)
{
    sm_11b30_dispatch(input, output, c->n, c->phase, c->stride, c->out_lo,
                      c->out_stride, c->off, c->rotate, c->mask, c->fsm,
                      c->bad_lanes, c->scale, c->bias, 0);
}

static uint64_t hash195(uint64_t hash, const uint8_t* p, size_t bytes)
{
    for (size_t i = 0; i < bytes; ++i)
        hash = (hash ^ p[i]) * UINT64_C(1099511628211);
    return hash;
}

static int intact195(const window_case* c, const window_pages* pages, const uint8_t* out)
{
    const uint8_t* p = pages->base;
    for (uint32_t i = 0; i < c->n; ++i) {
        const uint8_t* next = out + c->out_lo + i * c->out_stride;
        for (; p < next; ++p) if (*p != OUTPUT_CANARY) return 0;
        p = next + 16u;
    }
    for (; p < pages->end; ++p) if (*p != OUTPUT_CANARY) return 0;
    return 1;
}

static int differential195(window_pages* source, window_pages* a, window_pages* b)
{
    static const uint32_t lengths[] = {0, 1, 2, 24, 31, 32, 33, 65, 116, 192, 256};
    static const uint32_t strides[] = {0, 1, 3, 4, 7, 8, 37, 128};
    window_pages* const results[] = {a, b};
    uint64_t admitted[5] = {0};
    unsigned trials = 0;
    for (uint32_t phase = 0; phase < 8u; ++phase)
    for (unsigned s = 0; s < sizeof strides / sizeof strides[0]; ++s)
    for (unsigned k = 0; k < sizeof lengths / sizeof lengths[0]; ++k)
    for (unsigned kind = WINDOW_GOOD; kind <= WINDOW_WIDE; ++kind) {
        const window_case c = config195(lengths[k], phase, strides[s], phase + k + s, kind);
        const size_t input_bytes = input_bytes195(&c), output_bytes = output_bytes195(&c);
        uint8_t* const input = source->end - input_bytes;
        memset(source->base, INPUT_CANARY, (size_t)(source->end - source->base));
        for (size_t i = 0; i < input_bytes; ++i) input[i] = (uint8_t)random195();
        const size_t source_bytes = (size_t)(source->end - source->base);
        const uint64_t source_hash = hash195(0, source->base, source_bytes);
        const uint32_t expected = expected195(&c, kind);
        unsigned csr[2];
        for (unsigned side = 0; side < 2u; ++side) {
            window_pages* const dest = results[side];
            uint8_t* const output = dest->end - output_bytes;
            memset(dest->base, OUTPUT_CANARY, (size_t)(dest->end - dest->base));
            sm_window195_mode = (int)side;
            sm_window195_count = 0;
            _mm_setcsr(SPU_MXCSR_RZFZ | (trials & 0x15u));
            dispatch195(&c, input, output);
            csr[side] = _mm_getcsr();
            if (hash195(0, source->base, source_bytes) != source_hash ||
                !intact195(&c, dest, output) || sm_window195_count != (side ? expected : 0u)) {
                fprintf(stderr, "SM_WINDOW0195 case=%u phase=%u n=%u stride=%u kind=%u arm=%u count=%llu expect=%u\n",
                        trials, phase, c.n, c.stride, kind, side,
                        (unsigned long long)sm_window195_count, side ? expected : 0u);
                return 1;
            }
            if (side) admitted[kind] += sm_window195_count;
        }
        if (csr[0] != csr[1] || memcmp(a->base, b->base, (size_t)(a->end - a->base))) {
            fprintf(stderr, "SM_WINDOW0195 case=%u phase=%u n=%u stride=%u kind=%u csr=%x/%x output mismatch\n",
                    trials, phase, c.n, c.stride, kind, csr[0], csr[1]);
            return 1;
        }
        ++trials;
    }
    if (!admitted[WINDOW_GOOD] || !admitted[WINDOW_CONSTANT]) return 1;
    printf("SM_WINDOW0195 CASES=%u PHASES=8 OFF_VERTICES=0 ON_VERTICES=%llu CONSTANT_VERTICES=%llu FP_DIFFS=0 BYTE_DIFFS=0\n",
           trials, (unsigned long long)(admitted[WINDOW_GOOD] + admitted[WINDOW_CONSTANT]),
           (unsigned long long)admitted[WINDOW_CONSTANT]);
    return 0;
}

static int screen195(window_pages* source)
{
    static const uint32_t lengths[TIMING_CASES] = {24, 65, 116, 192, 256};
    static const uint32_t strides[TIMING_CASES] = {37, 64, 96, 64, 128};
    static uint8_t output[TIMING_CASES][TIMING_OUTPUT];
    window_case cases[TIMING_CASES];
    const uint32_t rounds = 2000u;
    uint64_t total = 0, hits = 0;
    for (unsigned k = 0; k < TIMING_CASES; ++k) {
        cases[k] = config195(lengths[k], k, strides[k], k + 1u, WINDOW_GOOD);
        total += cases[k].n;
        hits += expected195(&cases[k], WINDOW_GOOD);
    }
    for (uint8_t* p = source->base; p < source->end; ++p) *p = (uint8_t)random195();
    const ULONGLONG deadline = GetTickCount64() + 10000u;
    for (unsigned pair = 0; pair < 4u; ++pair) {
        uint64_t reference = 0;
        unsigned reference_csr = 0;
        for (unsigned side = 0; side < 2u; ++side) {
            const unsigned active = (pair + side) & 1u;
            sm_window195_mode = (int)active;
            sm_window195_count = 0;
            memset(output, OUTPUT_CANARY, sizeof output);
            _mm_setcsr(SPU_MXCSR_RZFZ);
            ULONG64 begin, end;
            if (!QueryThreadCycleTime(GetCurrentThread(), &begin)) return 2;
            for (uint32_t i = 0; i < rounds; ++i) {
                for (unsigned k = 0; k < TIMING_CASES; ++k)
                    dispatch195(&cases[k], source->end - input_bytes195(&cases[k]), output[k]);
                if (!(i & 31u) && GetTickCount64() > deadline) return 3;
            }
            if (!QueryThreadCycleTime(GetCurrentThread(), &end) || end <= begin) return 2;
            if (GetTickCount64() > deadline) return 3;
            const unsigned csr = _mm_getcsr();
            const uint64_t hash = hash195(0, (const uint8_t*)output, sizeof output);
            if ((side && (hash != reference || csr != reference_csr)) ||
                sm_window195_count != (active ? hits * rounds : 0u)) return 1;
            reference = hash;
            reference_csr = csr;
            printf("SM_WINDOW_SCREEN0195 PAIR=%u ARM=%c CYCLES=%llu CALLS=%u VERTICES=%llu SIMD_VERTICES=%llu VERTICES_PER_MC=%.2f HASH=%016llx\n",
                   pair, 'A' + (int)active, (unsigned long long)(end - begin),
                   rounds * TIMING_CASES, (unsigned long long)(total * rounds),
                   (unsigned long long)sm_window195_count,
                   (double)(total * rounds) * 1000000.0 / (double)(end - begin),
                   (unsigned long long)hash);
        }
    }
    return 0;
}

int main(int argc, char** argv)
{
    const int screen = argc == 2 && !strcmp(argv[1], "--screen");
    if (!screen && argc != 1) return 2;
    const unsigned csr = _mm_getcsr();
    spu__rz_mark(1);
    window_pages input = {0}, a = {0}, b = {0};
    int result = 2;
    if (allocate195(&input, 8192u)) {
        if (screen) result = screen195(&input);
        else if (allocate195(&a, TIMING_OUTPUT) && allocate195(&b, TIMING_OUTPUT))
            result = differential195(&input, &a, &b);
    }
    if (b.base) VirtualFree(b.base, 0, MEM_RELEASE);
    if (a.base) VirtualFree(a.base, 0, MEM_RELEASE);
    if (input.base) VirtualFree(input.base, 0, MEM_RELEASE);
    _mm_setcsr(csr);
    return result;
}
