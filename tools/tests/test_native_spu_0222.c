/* Bit-exact verification & cycle micro-benchmark for GT6 0222 AVX2 SPU kernel:
 *   1. 16,384-triangle determinant parity (gt6_native_cull_det8_avx2_0222 vs 2x SSE)
 *   2. Full 0x13D20 end-to-end cull-loop parity (GT6_NATIVE_SPU_0222=0 vs =1)
 *      across 200 randomized meshes (1..64 groups, odd & even, degenerate/edge/NaN/large)
 *   3. [gt6-ck] shadow parity check (GT6_CAR_KEEP_0222=2) sanity check
 * Compile (linked with gt6_native_cull.c):
 *   clang-cl /nologo /TC /std:c11 /O2 /W4 /WX -msse4.1 -mavx2 -mfma ^
 *     /I ps3recomp\runtime\spu /I ps3recomp\include /I . ^
 *     gt6_native_cull.c tools\tests\test_native_spu_0222.c /Fe:test_native_spu_0222.exe
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <immintrin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "gt6_carkeep_0222.h"

/* Declarations for gt6_native_cull.c */
int gt6_native_cull_13d20(spu_context* ctx);
int gt6_native_spu_0222_on(void);
void gt6_native_spu_0222_reset_0222(int mode);
int gt6_native_cull_det8_avx2_0222(const __m256i X[3], const __m256i Y[3], const __m256i W[3],
                                   __m256i* out_det, __m256i* out_p4);
const gt6_ck_stats_t* gt6_native_cull_ck_stats_0222(void);
void gt6_native_cull_ck_reset_0222(int mode);

/* Minimal runtime globals required by gt6_native_cull.c */
volatile unsigned g_ps3_ab_mask = 0;
volatile int      g_ps3_ab_phase = 0;
volatile unsigned g_ps3_ab_gen = 0;
volatile unsigned g_ps3_ab_on_bits = 0;
volatile int      g_spu_direct = 1;
uint8_t           g_spu_stack_reset_hint[1024];
int               g_spu_ls_watch_n = 0;
int               g_spu_ls_dbg = 0;

void spu_ls_watch_slow(uint32_t a, int w, const uint8_t* b, uint32_t pc, uint32_t lr)
{
    (void)a; (void)w; (void)b; (void)pc; (void)lr;
}

void spu_overlay_note_ls_write(spu_context* c, uint32_t a, uint32_t n)
{
    (void)c; (void)a; (void)n;
}

#define CHECK_SPU(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static inline __m128 xr_pos0_128(__m128 s)
{
    const __m128i i = _mm_castps_si128(s);
    return _mm_castsi128_ps(_mm_andnot_si128(_mm_cmpeq_epi32(i, _mm_set1_epi32((int)0x80000000u)), i));
}

static int ref_det4_sse(const __m128i X[3], const __m128i Y[3], const __m128i W[3],
                        __m128i* out_det, __m128i* out_p4)
{
    const __m128i absm = _mm_set1_epi32(0x7FFFFFFF);
    __m128i mx = _mm_max_epu32(_mm_and_si128(X[0], absm), _mm_and_si128(X[1], absm));
    mx = _mm_max_epu32(mx, _mm_max_epu32(_mm_and_si128(X[2], absm), _mm_and_si128(Y[0], absm)));
    mx = _mm_max_epu32(mx, _mm_max_epu32(_mm_and_si128(Y[1], absm), _mm_and_si128(Y[2], absm)));
    mx = _mm_max_epu32(mx, _mm_max_epu32(_mm_and_si128(W[0], absm), _mm_and_si128(W[1], absm)));
    mx = _mm_max_epu32(mx, _mm_and_si128(W[2], absm));
    const __m128i big = _mm_cmpgt_epi32(mx, _mm_set1_epi32(0x537FFFFF));
    if (!_mm_testz_si128(big, big))
        return 0;
    const __m128 neg = _mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u));
    const __m128 x0 = _mm_castsi128_ps(X[0]), x1 = _mm_castsi128_ps(X[1]), x2 = _mm_castsi128_ps(X[2]);
    const __m128 y0 = _mm_castsi128_ps(Y[0]), y1 = _mm_castsi128_ps(Y[1]), y2 = _mm_castsi128_ps(Y[2]);
    const __m128 f59 = xr_pos0_128(_mm_mul_ps(x1, y2));
    const __m128 f73 = xr_pos0_128(_mm_mul_ps(x2, y0));
    const __m128 f78 = xr_pos0_128(_mm_fmadd_ps(_mm_xor_ps(y1, neg), x2, f59));
    const __m128 f4  = xr_pos0_128(_mm_mul_ps(x0, y1));
    const __m128 f39 = xr_pos0_128(_mm_fmadd_ps(_mm_xor_ps(y2, neg), x0, f73));
    const __m128 f43 = xr_pos0_128(_mm_mul_ps(f78, _mm_castsi128_ps(W[0])));
    const __m128 f44 = xr_pos0_128(_mm_fmadd_ps(_mm_xor_ps(y0, neg), x1, f4));
    const __m128 f57 = xr_pos0_128(_mm_fmadd_ps(f39, _mm_castsi128_ps(W[1]), f43));
    *out_det = _mm_castps_si128(xr_pos0_128(_mm_fmadd_ps(f44, _mm_castsi128_ps(W[2]), f57)));
    *out_p4  = _mm_castps_si128(f4);
    return 1;
}

static uint32_t rng_next(uint32_t* s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static uint32_t rng_float_bits(uint32_t* s, int edge)
{
    static const uint32_t edges[] = {
        0x00000000u, /* +0 */
        0x80000000u, /* -0 */
        0x00000001u, /* min subnormal */
        0x80000001u, /* -min subnormal */
        0x007FFFFFu, /* max subnormal */
        0x3F800000u, /* 1.0 */
        0xBF800000u, /* -1.0 */
        0x537FFFFFu, /* max fast range */
        0x53800000u, /* trigger fallback */
        0x7F7FFFFFu, /* FLT_MAX */
        0x7F800000u, /* +Inf */
        0xFF800000u, /* -Inf */
        0x7FC00001u  /* NaN */
    };
    if (edge)
        return edges[rng_next(s) % (sizeof(edges) / sizeof(edges[0]))];
    float v = ((float)(int32_t)(rng_next(s) & 0xFFFFu) - 32768.0f) * (1.0f / 256.0f);
    uint32_t bits = 0;
    memcpy(&bits, &v, 4u);
    return bits;
}

static float bits_to_float(uint32_t bits)
{
    float out;
    memcpy(&out, &bits, 4u);
    return out;
}

static void write_be32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void write_bits_be(uint8_t* buf, uint32_t bitpos, uint32_t width, uint32_t val)
{
    for (uint32_t i = 0; i < width; ++i) {
        const uint32_t bit = (val >> (width - 1u - i)) & 1u;
        const uint32_t pos = bitpos + i;
        const uint32_t byte_i = pos >> 3;
        const uint32_t shift = 7u - (pos & 7u);
        buf[byte_i] = (uint8_t)((buf[byte_i] & ~(1u << shift)) | (bit << shift));
    }
}

static void populate_cull_tables(uint8_t* ls)
{
    static const uint8_t k_162E0[16] = { 0,0,0,0, 1,1,1,1, 2,2,2,2, 3,3,3,3 };
    static const uint8_t k_165A0[32] = {
        0x08,0x09,0x0A,0x0B, 0x18,0x19,0x1A,0x1B, 0x0C,0x0D,0x0E,0x0F, 0x1C,0x1D,0x1E,0x1F,
        0x00,0x01,0x02,0x03, 0x10,0x11,0x12,0x13, 0x04,0x05,0x06,0x07, 0x14,0x15,0x16,0x17
    };
    static const uint8_t k_169E0[48] = {
        8,8,8,8, 9,9,9,9, 10,10,10,10, 11,11,11,11,
        4,4,4,4, 5,5,5,5, 6,6,6,6, 7,7,7,7,
        0x00,0x01,0x10,0x11, 0x04,0x05,0x14,0x15, 0x08,0x09,0x18,0x19, 0x0C,0x0D,0x1C,0x1D
    };
    memcpy(ls + 0x162E0, k_162E0, 16);
    memcpy(ls + 0x165A0, k_165A0, 32);
    memcpy(ls + 0x169E0, k_169E0, 48);
    for (unsigned m = 0; m < 16; ++m) {
        uint8_t row[32];
        const unsigned n = (unsigned)__builtin_popcount(m);
        unsigned at = 32u - 6u * n;
        memset(row, 0x80, 32);
        for (unsigned t = 0; t < 4; ++t) {
            if (m & (8u >> t)) {
                const uint8_t c[6] = {
                    (uint8_t)(4 * t), (uint8_t)(4 * t + 1),
                    (uint8_t)(4 * t + 2), (uint8_t)(4 * t + 3),
                    (uint8_t)(0x10 + 4 * t), (uint8_t)(0x11 + 4 * t)
                };
                memcpy(row + at, c, 6);
                at += 6;
            }
        }
        memcpy(ls + 0x165E0 + 16u * m, row, 16);
        memcpy(ls + 0x166E0 + 16u * m, row + 16, 16);
    }
}

static spu_context s_ctx_ref;
static spu_context s_ctx_avx;
static spu_context s_ctx_base;

static int test_full_13d20_loop_parity(uint32_t* out_meshes, uint32_t* out_r3_diffs,
                                       uint32_t* out_byte_diffs, uint32_t* out_odd,
                                       uint32_t* out_even)
{
    uint32_t rng = 0x0223C011u;
    uint32_t meshes = 0, r3_diffs = 0, byte_diffs = 0, odd_cnt = 0, even_cnt = 0;

    for (uint32_t m = 0; m < 200u; ++m) {
        memset(&s_ctx_base, 0, sizeof(s_ctx_base));
        s_ctx_base.ls = s_ctx_base.ls_store;
        s_ctx_base.steps = 1;
        populate_cull_tables(s_ctx_base.ls);

        const uint32_t groups = 1u + (rng_next(&rng) % 64u);
        if (groups & 1u) odd_cnt++; else even_cnt++;

        const uint32_t width = 11u;
        const uint32_t step = 12u * width; /* 132 bits per group */
        const uint32_t stream_ls = 0x18000u;
        const uint32_t bit_off = rng_next(&rng) & 127u;
        const uint32_t verts_ls = 0x20000u;
        const uint32_t r3_align = rng_next(&rng) & 15u;
        const uint32_t r3_start = 0x15F00u + r3_align;

        /* Edge modes: 0=normal, 1=degenerate, 2=NaN/Inf/large/subnormal mix */
        const int mode = (int)(m % 5u);
        const uint32_t num_verts = 2048u;
        for (uint32_t v = 0; v < num_verts; ++v) {
            uint8_t* rec = s_ctx_base.ls + verts_ls + v * 16u;
            uint32_t x, y, w;
            if (mode == 1) {
                /* Degenerate collinear / zero-area triangles */
                x = rng_float_bits(&rng, 0);
                y = x;
                w = 0x3F800000u;
            } else if (mode == 2 && (v % 13u) == 0u) {
                /* Edge: NaN, Inf, -0, subnormal, > 2^40 */
                x = rng_float_bits(&rng, 1);
                y = rng_float_bits(&rng, 1);
                w = rng_float_bits(&rng, 1);
            } else if (mode == 3) {
                /* Large coordinates (> 2^40 fallback path) */
                x = 0x54000000u | (rng_next(&rng) & 0x00FFFFFFu);
                y = 0x54000000u | (rng_next(&rng) & 0x00FFFFFFu);
                w = (rng_next(&rng) & 1u) ? 0x3F800000u : 0xBF800000u;
            } else {
                x = rng_float_bits(&rng, 0);
                y = rng_float_bits(&rng, 0);
                w = 0x3F800000u;
            }
            const uint32_t idx16 = (v * 3u + m) & 0xFFFFu;
            const uint32_t flags = ((rng_next(&rng) & 3u) == 0u) ? (rng_next(&rng) & 0xFu) : 0u;
            write_be32(rec + 0, x);
            write_be32(rec + 4, y);
            write_be32(rec + 8, w);
            write_be32(rec + 12, (idx16 << 16) | flags);
        }

        /* Pack 12 * groups indices into the 11-bit stream */
        uint32_t bp = bit_off;
        for (uint32_t g = 0; g < groups; ++g) {
            for (uint32_t i = 0; i < 12u; ++i) {
                const uint32_t vi = rng_next(&rng) & (num_verts - 1u);
                write_bits_be(s_ctx_base.ls + stream_ls, bp + i * width, width, vi);
            }
            bp += step;
        }

        /* r6: byte i = i * width, byte 12 = step */
        u128 r6;
        memset(&r6, 0, sizeof(r6));
        for (uint32_t i = 0; i < 12u; ++i)
            r6._u8[i ^ 3u] = (uint8_t)(i * width);
        r6._u8[12u ^ 3u] = (uint8_t)step;

        s_ctx_base.gpr[3]._u32[0] = r3_start;
        s_ctx_base.gpr[4]._u32[0] = stream_ls >> 3;
        s_ctx_base.gpr[5]._u32[0] = verts_ls;
        s_ctx_base.gpr[6] = r6;
        s_ctx_base.gpr[7]._u32[0] = bit_off;
        for (int k = 0; k < 4; ++k)
            s_ctx_base.gpr[8]._u32[k] = groups;

        /* Pre-fill output region with sentinel pattern to verify exact byte writes */
        const uint32_t out_span = 32u + 24u * groups + 32u;
        const uint32_t out_lo = r3_start - out_span + 32u;
        memset(s_ctx_base.ls + out_lo, 0xA5, out_span);

        /* Run rollback path: GT6_NATIVE_SPU_0222=0 */
        memcpy(&s_ctx_ref, &s_ctx_base, sizeof(s_ctx_base));
        s_ctx_ref.ls = s_ctx_ref.ls_store;
        gt6_native_spu_0222_reset_0222(0);
        CHECK_SPU(gt6_native_cull_13d20(&s_ctx_ref) == 1);

        /* Run AVX2 2-group path: GT6_NATIVE_SPU_0222=1 */
        memcpy(&s_ctx_avx, &s_ctx_base, sizeof(s_ctx_base));
        s_ctx_avx.ls = s_ctx_avx.ls_store;
        gt6_native_spu_0222_reset_0222(1);
        CHECK_SPU(gt6_native_cull_13d20(&s_ctx_avx) == 1);

        if (s_ctx_ref.gpr[3]._u32[0] != s_ctx_avx.gpr[3]._u32[0])
            r3_diffs++;
        for (uint32_t a = out_lo; a < out_lo + out_span; ++a) {
            if (s_ctx_ref.ls[a] != s_ctx_avx.ls[a])
                byte_diffs++;
        }
        meshes++;
    }

    /* Quick [gt6-ck] shadow parity check (GT6_CAR_KEEP_0222=2) */
    gt6_native_cull_ck_reset_0222(GT6_CK_MODE_PARITY);
    for (int iter = 0; iter < 4; ++iter) {
        memcpy(&s_ctx_avx, &s_ctx_base, sizeof(s_ctx_base));
        s_ctx_avx.ls = s_ctx_avx.ls_store;
        CHECK_SPU(gt6_native_cull_13d20(&s_ctx_avx) == 1);
    }
    const gt6_ck_stats_t* st = gt6_native_cull_ck_stats_0222();
    CHECK_SPU(st != NULL);
    CHECK_SPU(st->misses >= 2u);
    CHECK_SPU(st->promotions >= 1u);
    CHECK_SPU(st->hits >= 2u);
    CHECK_SPU(st->parity_checks >= 2u);
    CHECK_SPU(st->parity_mismatches == 0u);
    CHECK_SPU(st->bytes_used > 0u);
    gt6_native_cull_ck_reset_0222(GT6_CK_MODE_OFF);
    gt6_native_spu_0222_reset_0222(1);

    *out_meshes = meshes;
    *out_r3_diffs = r3_diffs;
    *out_byte_diffs = byte_diffs;
    *out_odd = odd_cnt;
    *out_even = even_cnt;
    return 0;
}

int main(int argc, char** argv)
{
    int enforce_bench = 0;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--bench") == 0)
            enforce_bench = 1;
    }

    /* SPU float mode: RZ (0x6000) | FTZ (0x8000) | DAZ (0x0040) + x87 RZ mark */
    g_spu_ls_rdiag = 0;
    g_spu_ls_wdiag = 0;
    const unsigned old_csr = _mm_getcsr();
    _mm_setcsr((old_csr & ~0x6000u) | 0xE040u);
    spu__rz_mark(1);

    uint32_t rng = 0x20260222u;
    uint32_t bit_diffs = 0u;
    uint32_t tested_tris = 0u;
    uint32_t fallback_hits = 0u;

    /* 1. 2048 batches x 8 triangles = 16,384 randomized + edge-case triangles */
    for (uint32_t batch = 0; batch < 2048u; ++batch) {
        int use_edge = (batch & 7u) == 0u;
        float x[3][8], y[3][8], w[3][8];
        for (int r = 0; r < 3; ++r) {
            for (int lane = 0; lane < 8; ++lane) {
                x[r][lane] = bits_to_float(rng_float_bits(&rng, use_edge));
                y[r][lane] = bits_to_float(rng_float_bits(&rng, use_edge));
                w[r][lane] = bits_to_float(rng_float_bits(&rng, use_edge));
            }
        }
        __m256i X256[3], Y256[3], W256[3];
        __m128i Xlo[3], Ylo[3], Wlo[3], Xhi[3], Yhi[3], Whi[3];
        for (int r = 0; r < 3; ++r) {
            X256[r] = _mm256_castps_si256(_mm256_loadu_ps(x[r]));
            Y256[r] = _mm256_castps_si256(_mm256_loadu_ps(y[r]));
            W256[r] = _mm256_castps_si256(_mm256_loadu_ps(w[r]));
            Xlo[r] = _mm256_castsi256_si128(X256[r]);
            Ylo[r] = _mm256_castsi256_si128(Y256[r]);
            Wlo[r] = _mm256_castsi256_si128(W256[r]);
            Xhi[r] = _mm256_extracti128_si256(X256[r], 1);
            Yhi[r] = _mm256_extracti128_si256(Y256[r], 1);
            Whi[r] = _mm256_extracti128_si256(W256[r], 1);
        }

        __m256i det8 = _mm256_setzero_si256(), p4_8 = _mm256_setzero_si256();
        __m128i dlo = _mm_setzero_si128(), plo = _mm_setzero_si128();
        __m128i dhi = _mm_setzero_si128(), phi = _mm_setzero_si128();
        int ok8 = gt6_native_cull_det8_avx2_0222(X256, Y256, W256, &det8, &p4_8);
        int ok_lo = ref_det4_sse(Xlo, Ylo, Wlo, &dlo, &plo);
        int ok_hi = ref_det4_sse(Xhi, Yhi, Whi, &dhi, &phi);

        CHECK_SPU(ok8 == (ok_lo && ok_hi));
        if (ok8) {
            uint32_t d_avx[8], p_avx[8], d_ref[8], p_ref[8];
            _mm256_storeu_si256((__m256i*)d_avx, det8);
            _mm256_storeu_si256((__m256i*)p_avx, p4_8);
            _mm_storeu_si128((__m128i*)d_ref, dlo);
            _mm_storeu_si128((__m128i*)(d_ref + 4), dhi);
            _mm_storeu_si128((__m128i*)p_ref, plo);
            _mm_storeu_si128((__m128i*)(p_ref + 4), phi);
            for (int lane = 0; lane < 8; ++lane) {
                if (d_avx[lane] != d_ref[lane] || p_avx[lane] != p_ref[lane])
                    bit_diffs++;
            }
        } else {
            fallback_hits++;
        }
        tested_tris += 8u;
    }

    /* 2. Full 0x13D20 end-to-end loop parity: 200 randomized meshes (1..64 groups) */
    uint32_t meshes = 0, r3_diffs = 0, byte_diffs = 0, odd_cnt = 0, even_cnt = 0;
    CHECK_SPU(test_full_13d20_loop_parity(&meshes, &r3_diffs, &byte_diffs, &odd_cnt, &even_cnt) == 0);

    /* 3. Speedup benchmark: 200,000 iterations x 8 triangles */
    __m256i bx[3], by[3], bw[3];
    __m128i sx0[3], sy0[3], sw0[3], sx1[3], sy1[3], sw1[3];
    for (int r = 0; r < 3; ++r) {
        bx[r] = _mm256_castps_si256(_mm256_setr_ps(1.2f, 2.3f, 3.4f, 4.5f, 5.6f, 6.7f, 7.8f, 8.9f));
        by[r] = _mm256_castps_si256(_mm256_setr_ps(-2.1f, 3.2f, -4.3f, 5.4f, -6.5f, 7.6f, -8.7f, 9.8f));
        bw[r] = _mm256_castps_si256(_mm256_setr_ps(1.0f, 1.5f, 2.0f, 2.5f, 3.0f, 3.5f, 4.0f, 4.5f));
        sx0[r] = _mm256_castsi256_si128(bx[r]); sx1[r] = _mm256_extracti128_si256(bx[r], 1);
        sy0[r] = _mm256_castsi256_si128(by[r]); sy1[r] = _mm256_extracti128_si256(by[r], 1);
        sw0[r] = _mm256_castsi256_si128(bw[r]); sw1[r] = _mm256_extracti128_si256(bw[r], 1);
    }

    const uint32_t iters = 200000u;
    ULONG64 c0 = 0, c1 = 0, c2 = 0, c3 = 0;
    volatile uint32_t sink = 0;

    QueryThreadCycleTime(GetCurrentThread(), &c0);
    for (uint32_t i = 0; i < iters; ++i) {
        __m128i d0, p0, d1, p1;
        (void)ref_det4_sse(sx0, sy0, sw0, &d0, &p0);
        (void)ref_det4_sse(sx1, sy1, sw1, &d1, &p1);
        sink += (uint32_t)_mm_cvtsi128_si32(d0) ^ (uint32_t)_mm_cvtsi128_si32(d1);
        sx0[0] = _mm_xor_si128(sx0[0], _mm_set1_epi32((int)(i & 1u)));
    }
    QueryThreadCycleTime(GetCurrentThread(), &c1);

    QueryThreadCycleTime(GetCurrentThread(), &c2);
    for (uint32_t i = 0; i < iters; ++i) {
        __m256i d8, p8;
        (void)gt6_native_cull_det8_avx2_0222(bx, by, bw, &d8, &p8);
        sink += (uint32_t)_mm_cvtsi128_si32(_mm256_castsi256_si128(d8));
        bx[0] = _mm256_xor_si256(bx[0], _mm256_set1_epi32((int)(i & 1u)));
    }
    QueryThreadCycleTime(GetCurrentThread(), &c3);

    const double sse_cyc = (double)(c1 - c0) / (double)iters;
    const double avx_cyc = (double)(c3 - c2) / (double)iters;
    const double speedup = sse_cyc / avx_cyc;

    printf("native_spu_0222: tris=%u fallback_edge=%u BIT_DIFFS=%u loop_meshes=%u odd=%u even=%u R3_DIFFS=%u BYTE_DIFFS=%u sse_cyc/8tri=%.2f avx2_cyc/8tri=%.2f speedup=%.2fx sink=%u\n",
           tested_tris, fallback_hits, bit_diffs, meshes, odd_cnt, even_cnt, r3_diffs, byte_diffs,
           sse_cyc, avx_cyc, speedup, (unsigned)sink);

    spu__rz_mark(0);
    _mm_setcsr(old_csr);
    CHECK_SPU(tested_tris == 16384u);
    CHECK_SPU(bit_diffs == 0u);
    CHECK_SPU(fallback_hits == 256u);
    CHECK_SPU(meshes == 200u);
    CHECK_SPU(r3_diffs == 0u);
    CHECK_SPU(byte_diffs == 0u);
    if (enforce_bench)
        CHECK_SPU(speedup >= 1.15);
    printf("PASS test_native_spu_0222 (BIT_DIFFS=0, R3_DIFFS=0, BYTE_DIFFS=0, tris=%u, meshes=%u, speedup=%.2fx%s)\n",
           tested_tris, meshes, speedup, enforce_bench ? ", bench=enforced" : ", bench=telemetry");
    return 0;
}
