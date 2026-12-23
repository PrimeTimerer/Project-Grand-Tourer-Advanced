/* Compile this TU alone with the native SmoothMesh AVX2/FMA and SPU flags.
 * The fake scheduler exercises completed, deferred, refused and corrupt work. */
#ifndef GT6_WAVE2_LINK
#define GT6_WAVE2_LINK
#endif
#include "../../src/gt6_native_smoothmesh.c"

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
int g_spu_ls_watch_n;
uint8_t g_spu_stack_reset_hint[1024];
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}

enum { READY, MISS, REFUSE, VERIFY_READY, VERIFY_CORRUPT, TRACE_ONLY, INELIGIBLE };
static unsigned mode, issued, taken, sampled, compared;
static uint32_t expected_pc, frozen_bytes;
static w2_compute compute;
static uint8_t frozen[16384];
static const uint8_t* suffix;
static uint8_t suffix_before[16];
static unsigned cases, expected_fp;
static void fail(int line, const char* expression)
{
    fprintf(stderr, "mesh Wave2 pc=%05X mode=%u line=%d: %s\n", expected_pc, mode, line, expression);
    exit(1);
}
#define CHECK(expr) do { if (!(expr)) fail(__LINE__, #expr); } while (0)

uint32_t gt6_wave2_flags(void) { return 0; }
int gt6_wave2_eligible(uint32_t pc, uint32_t count)
{
    return pc == expected_pc && count >= 4u && mode != INELIGIBLE;
}
void gt6_wave2_count(uint32_t pc, uint32_t n) { (void)pc; (void)n; }
int gt6_wave2_sample(uint32_t pc) { return pc == expected_pc; }
int gt6_wave2_observe(uint32_t pc, const void* input, uint32_t bytes)
{
    CHECK(pc == expected_pc && input && bytes);
    ++sampled;
    return 1;
}
uint64_t gt6_wave2_issue(uint32_t pc, w2_compute fn, const void* input,
    uint32_t bytes, uint32_t cost_us)
{
    CHECK(pc == expected_pc && ++issued == 1u && cost_us > 0u);
    CHECK(bytes <= sizeof(frozen));
    memcpy(frozen, input, bytes);
    frozen_bytes = bytes;
    compute = fn;
    return mode == REFUSE ? 0 : 1;
}
static unsigned short x87_control(void)
{
    unsigned short cw;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    return cw;
}

uint32_t gt6_wave2_take(uint64_t ticket, void* out, uint32_t capacity)
{
    CHECK(ticket == 1u && ++taken == 1u);
    CHECK(memcmp(suffix, suffix_before, sizeof(suffix_before)) != 0);
    if (mode == MISS) return 0;

    const unsigned owner_fp = _mm_getcsr();
    const unsigned short owner_x87 = x87_control();
    const int owner_tls = t_spu_float_rz;
    spu__rz_mark(0);
    /* A deliberately distinct TLS value proves it is saved independently. */
    t_spu_float_rz = 7;
    _mm_setcsr(0x1f90u);
    const unsigned short worker_x87 = x87_control();
    const uint32_t vertex_bytes = expected_pc == 0x0C250u ? SM_BLEND_VERTEX : 16u;
    const uint32_t payload_bytes = sm_read_le32(frozen) * vertex_bytes;
    CHECK(compute(frozen, frozen_bytes, out, payload_bytes) == 0u);
    const uint32_t bytes = compute(frozen, frozen_bytes, out, capacity);
    CHECK(bytes == payload_bytes + SM_W2_FP_STATUS);
    CHECK(_mm_getcsr() == 0x1f90u && x87_control() == worker_x87 && t_spu_float_rz == 7);
    _mm_setcsr(owner_fp);
    __asm__ volatile("fldcw %0" :: "m"(owner_x87));
    t_spu_float_rz = owner_tls;
    if (mode == VERIFY_CORRUPT) ((uint8_t*)out)[4] ^= 1u;
    return bytes;
}
void gt6_wave2_compare(uint32_t pc, int equal)
{
    CHECK(pc == expected_pc && ++compared == 1u);
    CHECK(equal == (mode == VERIFY_READY));
}

static uint8_t base[SPU_LS_SIZE], actual[SPU_LS_SIZE], expected[SPU_LS_SIZE];
static const uint8_t shuffles[48] = {
    0x80,0x80,0x80,0x80, 0x00,0x01,0x10,0x11, 0x04,0x05,0x14,0x15, 0x08,0x09,0x18,0x19,
    0x02,0x03,0x12,0x13, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80,
    0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x0C,0x0D,0x0E,0x0F, 0x10,0x11,0x12,0x13,
};

static void begin(uint32_t pc, uint32_t suffix_addr)
{
    _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
    expected_pc = pc;
    issued = taken = sampled = compared = 0;
    memcpy(actual, base, sizeof(actual));
    memcpy(expected, base, sizeof(expected));
    suffix = actual + suffix_addr;
    memcpy(suffix_before, suffix, sizeof(suffix_before));
}

static void finish(void)
{
    CHECK(_mm_getcsr() == expected_fp);
    CHECK(sampled == 1u);
    CHECK(issued == (unsigned)(mode < TRACE_ONLY));
    CHECK(taken == (unsigned)(mode != REFUSE && mode < TRACE_ONLY));
    CHECK(compared == (unsigned)(mode == VERIFY_READY || mode == VERIFY_CORRUPT));
    CHECK(memcmp(actual, expected, sizeof(actual)) == 0);
    ++cases;
}

int main(void)
{
    _mm_setcsr(SPU_MXCSR_RZFZ);
    spu__rz_mark(1);
    enum { N = 17, OUT = 0x400, IN = 0x1000, STRIDE = 48, COUNT = 8, TABLE = 0x2000 };
    for (unsigned i = 0; i < sizeof(base); ++i) base[i] = (uint8_t)(i * 29u + (i >> 3));
    memcpy(base + 0x16A40u, shuffles, sizeof(shuffles));
    for (unsigned i = 0; i < N; ++i) {
        const uint32_t x = i % 3u == 0u ? 0x7f800000u : 0x3f800000u + i;
        sm_save(base + IN + i * STRIDE, (u128){._u32 = {x, 0x80000000u, 1u, 0xff800000u}});
        sm_write_be32(base + OUT + 3u + i * STRIDE, x);
    }
    const u128 ones = spu_splat_u32(0x3f800000u);
    const u128 zero = spu_splat_u32(0u);
    const u128 extended = (u128){._u32 = {0x7f800000u, 0x7f800001u, 0x3f800000u, 0x3f800000u}};
    const uint32_t off[] = {0, 5, 14, 26}, rot[] = {23, 23, 23, 0};
    const uint32_t mask[] = {0, 0x7fffffu, 0x3fffffu, 0};

    for (mode = READY; mode <= INELIGIBLE; ++mode) {
        const uint32_t enabled = W2_TRACE | (mode == TRACE_ONLY ? 0u : W2_VSPU) |
            (mode == VERIFY_READY || mode == VERIFY_CORRUPT ? W2_VERIFY : 0u);
        begin(0x14480u, OUT + COUNT * 16u);
        sm_14480_range(expected, expected, shuffles, IN + 3u, OUT + 5u,
            STRIDE, N, ones, zero, ones, zero, ones, 0);
        expected_fp = _mm_getcsr();
        _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
        uint32_t flags = enabled;
        int sample;
        uint32_t count = sm_w2_prefix(&flags, expected_pc, N, SM_W2_MAX, &sample);
        sm_w2_xform(flags, sample, count, actual, IN + 3u, OUT + 5u,
            STRIDE, N, ones, zero, ones, zero, ones, 0);
        finish();

        for (int use_mul = 0; use_mul <= 1; ++use_mul) {
            begin(0x0C250u, OUT + 3u + COUNT * STRIDE);
            sm_c250_range(expected + TABLE, expected, expected, IN, OUT + 3u, STRIDE, N, use_mul);
            expected_fp = _mm_getcsr();
            _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
            flags = enabled;
            count = sm_w2_prefix(&flags, expected_pc, N, SM_W2_MAX, &sample);
            sm_w2_blend(flags, sample, count, actual, TABLE, IN, OUT + 3u, STRIDE, N, use_mul);
            finish();
        }

        for (int bad = 0; bad <= 3; bad += 3) {
            const u128 scale = bad ? extended : ones;
            begin(0x11B30u, OUT + COUNT * STRIDE);
            sm_11b30_dispatch(expected, expected, N, IN * 8u + 5u, 53u, OUT, STRIDE,
                off, rot, mask, 14u, bad, scale, zero, 0);
            expected_fp = _mm_getcsr();
            _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
            flags = enabled;
            count = sm_w2_prefix(&flags, expected_pc, N, SM_UNPACK_MAX, &sample);
            sm_w2_unpack(flags, sample, count, actual, N, IN * 8u + 5u, 53u, OUT, STRIDE,
                off, rot, mask, 26u, 14u, bad, scale, zero, 0);
            finish();
        }
    }

    printf("mesh Wave2 %u cases passed\n", cases);
    return 0;
}
