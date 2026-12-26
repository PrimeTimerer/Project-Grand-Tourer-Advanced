/* gt6_native_cull.c - [GT6 0168] the triangle cull and pack of Gran Turismo 6's car vertex job as native code:
 * job module jobmod_9039b3cc346b ("SmoothMesh", image 249), function 0x13D20 and its software-pipelined loop
 * 0x13E88 - the job's heaviest block (about 0.6 - 0.8 ms of SPU time a frame in a 16-car race).
 *
 * What the SPU code does (the module's own bytes: EMAIN.ELF at 0x0143F280, streamed to LS 0x4000; the constants and
 * tables it loads are compared with what follows on every call):
 *   inputs  r3 = the end of the output (it is written downwards), r5 = the vertex records, r8 = the number of groups
 *           (4 triangles each), r4 * 8 + r7 = the bit position of the first group in the packed index stream,
 *           r6 = per index i of a group (byte i, i = 0..11) its bit offset; byte 1 is also the index width w and
 *           byte 12 a group's length in bits.
 *   a group twelve w-bit indices out of a 32-byte window of the stream (aligned at the group's bit position):
 *           index i starts at byte ((bo + r6[i]) >> 3) & 31 of the window, bit (bo + r6[i]) & 7 (bo = the position
 *           & 127); the 32 bits there, shifted left by that bit and right by 28 - w, are index * 16 plus the next
 *           stream bits, which the 16-byte aligned load of the record drops. Triangle t = indices 3t, 3t+1, 3t+2;
 *           a record is x, y, w, (output index << 16) | flags. Kept = the low half of the three flags' AND is zero
 *           and not 0 > the 3x3 determinant of the three (x, y, w). The kept triangles' output indices (u16 each)
 *           are right-aligned in 32 bytes by the module's two shufb tables (0x165E0 and 0x166E0, by the 4-bit kept
 *           mask), stored as the 32 bytes below r3 (three quadword stores, the one at r3 merged with what is
 *           there), and r3 goes down by 6 per kept triangle.
 * The native form does the groups in program order. Every value a store or r3 depends on is computed as the lifted
 * code computes it: the determinant with the native single-precision ops of the SPU float mode and the helpers' -0
 * rule where no input of the group can take any step out of their range (else with the helpers themselves - the
 * same results and the same MXCSR exception flags either way), the compare with the SPU float compare; the pack and the stores from the same tables, as the bytes the three quadword stores leave.
 * 0185 compares all 128 GPRs and all LS bytes with the lifted chain. The last
 * group reconstructs its speculative registers. GT6_CULL_FAST_0185=0 keeps
 * 0168's original ABI result (the caller at 0x7B60 only consumes r3).
 *
 * gt6_native_cull_13d20 returns 0 - the lifted code runs - when: the switch is off, the thread is not in the SPU
 * float mode, the local-store diagnostics are armed, the lifted chain would not run straight through (direct
 * calls off, a pending interrupt, a stack-reset hint), the group count is 0 (the lifted loop's 2^32 passes) or
 * above 65536, the constants or tables in the local store are not the module's, the stream position would wrap,
 * the output range overlaps the index stream or the vertex records (the lifted loop reads the next group before it
 * stores this one) or a page of resident code (the lifted stores note those).
 *
 * Switch: on by default, GT6_NATIVE_CULL=0 off; GT6_AB name "cull" (bit 0x80, main.cpp). Measured 2026-11-28 in two
 * in-run A/Bs (16-car race, 240 s, 8 s phases): -0.88 ms a frame +- 0.46 (-4.5 %) and -0.92 +- 0.51 (-4.8 %).
 */
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <immintrin.h>
#include "spu_context.h"
#include "spu_helpers.h"
#include "ps3emu/ps3_ab.h"
#include "gt6_carkeep_0222.h"

#define GT6_AB_NATIVE_CULL 0x0080u   /* GT6_AB "cull" (main.cpp); the other bits: ps3recomp/include/ps3emu/ps3_ab.h */

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && !defined(SPU_SCALAR_HELPERS)

static int s_cull_env = -1;
static int gt6_cull_on(void)
{
    int e = s_cull_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_CULL");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_cull_env = e;
    }
    return ps3_ab_on(GT6_AB_NATIVE_CULL, e);
}

/* the module's constants as 13D20 loads them (local-store bytes = SPU byte order) */
static const uint8_t k_162E0[16] = { 0,0,0,0, 1,1,1,1, 2,2,2,2, 3,3,3,3 };                           /* r2  */
static const uint8_t k_165A0[32] = { 0x08,0x09,0x0A,0x0B, 0x18,0x19,0x1A,0x1B, 0x0C,0x0D,0x0E,0x0F, 0x1C,0x1D,0x1E,0x1F,  /* r15 */
                                     0x00,0x01,0x02,0x03, 0x10,0x11,0x12,0x13, 0x04,0x05,0x06,0x07, 0x14,0x15,0x16,0x17 }; /* r14 */
static const uint8_t k_169E0[48] = { 8,8,8,8, 9,9,9,9, 10,10,10,10, 11,11,11,11,                     /* r11 */
                                     4,4,4,4, 5,5,5,5, 6,6,6,6, 7,7,7,7,                                 /* r9  */
                                     0x00,0x01,0x10,0x11, 0x04,0x05,0x14,0x15, 0x08,0x09,0x18,0x19, 0x0C,0x0D,0x1C,0x1D }; /* r16 */

static inline u128 cu(__m128i v) { u128 r; memcpy(&r, &v, 16); return r; }
static inline __m128i cm(u128 v) { __m128i r; memcpy(&r, &v, 16); return r; }
static inline int span_overlap(uint32_t alo, uint32_t ahi, uint32_t blo, uint32_t bhi) { return alo < bhi && blo < ahi; }

/* Tables made once from the rules the module's code and data follow (the local store is compared with them on
 * every call, so a module that differs is only refused):
 *   s_pack: the module's two shufb tables (0x165E0 = the first 16 bytes, 0x166E0 = the last 16 of 32) - for kept
 *           mask m (triangle t in bit 3 - t), 0x80 (a zero byte) for 32 - 6 * kept bytes, then for each kept t in
 *           order the bytes of its three output indices: 4t, 4t+1 (r62's word t, high half = v0), 4t+2, 4t+3 (v1),
 *           0x10 + 4t, 0x11 + 4t (v2's flags word, high half).
 *   s_pa / s_pb: the same as two pshufb controls, one on each source (0x80 = a zero byte).
 *   s_rot: a quadword rotated right by k bytes (what rotqby by 16 - k does).
 *   s_dc0 / s_dc1 / s_dsh: the twelve indices of a group in the usual layout (r6 byte i = i * w, w <= 16; the game
 *           uses 11): from the 32 stream bytes at the group's byte position (two vectors), index i's big-endian word
 *           at byte (b0 + i * w) >> 3 into lane i & 3 of vector i >> 2 (a pshufb on each half), and its left shift
 *           (b0 + i * w) & 7 (b0 = the position's bit, 0..7). Used for a group whose twelve words all lie inside
 *           the lifted code's 32-byte window (bo + 11 w <= 231: no wrap at its end, no carry between its bytes). */
#define NC_WMAX 16u
static uint8_t s_pack[16][32], s_pack_ls[512];
static __m128i s_pa[16][2], s_pb[16][2], s_rot[16];
static __m128i s_dc0[NC_WMAX + 1][8][3], s_dc1[NC_WMAX + 1][8][3], s_dsh[NC_WMAX + 1][8][3];
static __m128i s_dc11[8][3];
static atomic_int s_tables = 0; /* 0 = uninit, 1 = building, 2 = ready */
static void make_tables(void)
{
    int expected = 0;
    if (!atomic_compare_exchange_strong_explicit(&s_tables, &expected, 1,
            memory_order_acq_rel, memory_order_acquire)) {
        while (atomic_load_explicit(&s_tables, memory_order_acquire) != 2)
            _mm_pause();
        return;
    }
    for (unsigned m = 0; m < 16; ++m) {
        const unsigned n = (unsigned)__builtin_popcount(m);
        unsigned at = 32u - 6u * n;
        memset(s_pack[m], 0x80, 32);
        for (unsigned t = 0; t < 4; ++t)
            if (m & (8u >> t)) {
                const uint8_t c[6] = { (uint8_t)(4 * t), (uint8_t)(4 * t + 1), (uint8_t)(4 * t + 2), (uint8_t)(4 * t + 3),
                                       (uint8_t)(0x10 + 4 * t), (uint8_t)(0x11 + 4 * t) };
                memcpy(s_pack[m] + at, c, 6);
                at += 6;
            }
        for (unsigned h = 0; h < 2; ++h) {
            memcpy(s_pack_ls + 256 * h + 16 * m, s_pack[m] + 16 * h, 16);
            uint8_t pa[16], pb[16];
            for (unsigned i = 0; i < 16; ++i) {
                const uint8_t c = s_pack[m][16 * h + i];
                pa[i] = c < 0x10 ? c : 0x80;
                pb[i] = (c >= 0x10 && c < 0x20) ? (uint8_t)(c - 0x10) : 0x80;
            }
            memcpy(&s_pa[m][h], pa, 16);
            memcpy(&s_pb[m][h], pb, 16);
        }
    }
    for (unsigned k = 0; k < 16; ++k) {
        uint8_t r[16];
        for (unsigned i = 0; i < 16; ++i) r[i] = (uint8_t)((i - k) & 15u);
        memcpy(&s_rot[k], r, 16);
    }
    for (unsigned w = 0; w <= NC_WMAX; ++w)
        for (unsigned b0 = 0; b0 < 8; ++b0)
            for (unsigned k = 0; k < 3; ++k) {
                uint8_t c0[16], c1[16];
                uint32_t sh[4];
                for (unsigned j = 0; j < 4; ++j) {
                    const unsigned bit = b0 + (4 * k + j) * w, q = bit >> 3;
                    for (unsigned e = 0; e < 4; ++e) {          /* host byte e of the lane = stream byte q + 3 - e */
                        const unsigned src = q + 3u - e;
                        c0[4 * j + e] = src < 16u ? (uint8_t)src : 0x80;
                        c1[4 * j + e] = (src >= 16u && src < 32u) ? (uint8_t)(src - 16u) : 0x80;
                        if (w == 11u)
                            ((uint8_t*)&s_dc11[b0][k])[4 * j + e] = (uint8_t)(src - (k == 2 ? 11u : 0u));
                    }
                    sh[j] = bit & 7u;
                }
                memcpy(&s_dc0[w][b0][k], c0, 16);
                memcpy(&s_dc1[w][b0][k], c1, 16);
                memcpy(&s_dsh[w][b0][k], sh, 16);
            }
    atomic_store_explicit(&s_tables, 2, memory_order_release);
}

/* Compare all 608 bytes on every invocation. Join the singleton quadwords
 * into one vector so neither load touches adjacent LS bytes. */
static inline int tables_match(const uint8_t* ls)
{
    const __m256i ls_tail = _mm256_set_m128i(
        _mm_loadu_si128((const __m128i*)(ls + 0x16A00)),
        _mm_loadu_si128((const __m128i*)(ls + 0x162E0)));
    const __m256i expected_tail = _mm256_set_m128i(
        _mm_loadu_si128((const __m128i*)(k_169E0 + 32)),
        _mm_loadu_si128((const __m128i*)k_162E0));
    __m256i eq = _mm256_cmpeq_epi8(ls_tail, expected_tail);
    eq = _mm256_and_si256(eq, _mm256_cmpeq_epi8(
        _mm256_loadu_si256((const __m256i*)(ls + 0x165A0)),
        _mm256_loadu_si256((const __m256i*)k_165A0)));
    eq = _mm256_and_si256(eq, _mm256_cmpeq_epi8(
        _mm256_loadu_si256((const __m256i*)(ls + 0x169E0)),
        _mm256_loadu_si256((const __m256i*)k_169E0)));
#pragma clang loop unroll(full)
    for (unsigned i = 0; i < sizeof s_pack_ls; i += 32) {
        eq = _mm256_and_si256(eq, _mm256_cmpeq_epi8(
            _mm256_loadu_si256((const __m256i*)(ls + 0x165E0 + i)),
            _mm256_loadu_si256((const __m256i*)(s_pack_ls + i))));
    }
    return _mm256_movemask_epi8(eq) == -1;
}

static int cull_fast_0185(void)
{
    static atomic_int cached;
    int mode = atomic_load_explicit(&cached, memory_order_relaxed);
    if (__builtin_expect(mode == 0, 0)) {
        const char* v = getenv("GT6_CULL_FAST_0185");
        mode = (v && v[0] == '0' && v[1] == '\0') ? 1 : 2;
        atomic_store_explicit(&cached, mode, memory_order_relaxed);
    }
    return mode == 2;
}

static int cull_fast_0186(void)
{
    static atomic_int cached;
    int mode = atomic_load_explicit(&cached, memory_order_relaxed);
    if (__builtin_expect(mode == 0, 0)) {
        const char* v = getenv("GT6_CULL_FAST_0186");
        mode = (v && v[0] == '0' && v[1] == '\0') ? 1 : 2;
        atomic_store_explicit(&cached, mode, memory_order_relaxed);
    }
    return mode == 2;
}

#ifdef GT6_CULL_TEST_COUNTS
uint64_t gt6_cull_test_shuffles[2];
#define NC_COUNT(which, n) (gt6_cull_test_shuffles[(which)] += (n))
#else
#define NC_COUNT(which, n) ((void)0)
#endif

static inline __m128 xr_pos0(__m128 s)
{
    const __m128i i = _mm_castps_si128(s);
    return _mm_castsi128_ps(_mm_andnot_si128(_mm_cmpeq_epi32(i, _mm_set1_epi32((int)0x80000000u)), i));
}
#define XR_NEG(x) _mm_xor_ps((x), _mm_castsi128_ps(_mm_set1_epi32((int)0x80000000u)))

/* one log line for the first call taken and for the first refusal of each kind (the log shows the path is used) */
static volatile int s_said[16];
static __attribute__((noinline, cold)) int nc_refused(int why)
{
    static const char* const text[] = { "switch off", "not in the SPU float mode", "LS diagnostics armed",
        "the lifted chain would stop (direct calls / steps / stack hint)", "an interrupt pending", "group count",
        "constants not the module's", "tables not the module's", "stream position wraps", "stream out of the LS",
        "records span", "output out of the LS", "output over the stream or the records", "output over resident code" };
    if (!s_said[why]) {
        s_said[why] = 1;
        fprintf(stderr, "[native-cull] 13D20 left to the lifted code: %s\n", text[why]);
    }
    return 0;
}

/* The caller has already excluded LS diagnostics. The speculative loads
 * retain the SPU's aligned, wrapping local-store addressing. */
static inline u128 nc_tail_read(const uint8_t* ls, uint32_t lsa)
{
    const __m128i bswap = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    return cu(_mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(ls + (lsa & SPU_LS_MASK & ~15u))), bswap));
}

/* A word of packed offsets has the same cross-byte carry as the lifted
 * decoder. Build four big-endian words from its circular 32-byte window. */
static inline __m128i nc_decode_win(__m128i lo, __m128i hi, uint32_t offsets,
                                   __m128i cnt, __m128i base, __m128i mask)
{
    const __m128i repeat = _mm_setr_epi8(3,3,3,3, 2,2,2,2, 1,1,1,1, 0,0,0,0);
    const __m128i lane = _mm_setr_epi8(3,-1,-1,-1, 2,-1,-1,-1, 1,-1,-1,-1, 0,-1,-1,-1);
    const __m128i starts = _mm_shuffle_epi8(_mm_cvtsi32_si128((int)(offsets >> 3)), repeat);
    const __m128i indexes = _mm_and_si128(_mm_add_epi8(starts, _mm_set1_epi32(0x00010203)),
                                         _mm_set1_epi8(31));
    const __m128i from_hi = _mm_cmpgt_epi8(indexes, _mm_set1_epi8(15));
    const __m128i be = _mm_or_si128(_mm_shuffle_epi8(lo, _mm_or_si128(indexes, from_hi)),
                                   _mm_and_si128(from_hi, _mm_shuffle_epi8(hi, indexes)));
    const __m128i shift = _mm_and_si128(_mm_shuffle_epi8(_mm_cvtsi32_si128((int)offsets), lane),
                                       _mm_set1_epi32(7));
    return _mm_and_si128(_mm_add_epi32(base, _mm_srl_epi32(_mm_sllv_epi32(be, shift), cnt)), mask);
}

static inline void nc_load4(const uint8_t* ls, __m128i offsets, __m128i rec[4])
{
    rec[0] = _mm_loadu_si128((const __m128i*)(ls + (uint32_t)_mm_cvtsi128_si32(offsets)));
    rec[1] = _mm_loadu_si128((const __m128i*)(ls + (uint32_t)_mm_extract_epi32(offsets, 1)));
    rec[2] = _mm_loadu_si128((const __m128i*)(ls + (uint32_t)_mm_extract_epi32(offsets, 2)));
    rec[3] = _mm_loadu_si128((const __m128i*)(ls + (uint32_t)_mm_extract_epi32(offsets, 3)));
}

/* Rebuild the software pipeline only for the last group. r22 is the
 * per-lane stream stride. The prefix has already committed the exact LS
 * output, so the last output merge sees the same preceding bytes. */
static void nc_finish85(spu_context* ctx, uint32_t skipped)
{
    /* Keep the intermediate register file separate from the LS pointer.
     * Only the final values are committed to the context. */
    u128 gpr[80];
    memcpy(gpr + 3, ctx->gpr + 3, 6 * sizeof *gpr);
    const uint8_t* const ls = ctx->ls;
    const u128 advance = spu_andi(spu_shlqbyi(gpr[6], 9), 255);
    for (unsigned i = 0; i < 4; ++i) {
        gpr[7]._u32[i] += skipped * advance._u32[i];
        gpr[8]._u32[i] -= skipped;
    }
    gpr[71] = spu_shli(gpr[4], 3);
    gpr[2] = nc_tail_read(ls, 0x162E0);
    gpr[10] = spu_ilh(0x303);
    gpr[9] = nc_tail_read(ls, 0x169F0);
    gpr[13] = spu_ila(0x10203);
    gpr[11] = nc_tail_read(ls, 0x169E0);
    gpr[68] = spu_ilhu(0x8080);
    gpr[12] = spu_fsmbi(0x0);
    gpr[65] = spu_a(gpr[71], gpr[7]);
    gpr[69] = spu_shlqbyi(gpr[6], 9);
    gpr[68] = spu_iohl(gpr[68], 0x8001);
    gpr[59] = spu_link(0x13D50);
    gpr[70] = spu_andi(gpr[65], 127);
    gpr[14] = nc_tail_read(ls, 0x165B0);
    gpr[66] = spu_rotmi(gpr[65], -3);
    gpr[63] = spu_shufb(gpr[6], gpr[12], gpr[68]);
    gpr[22] = spu_andi(gpr[69], 255);
    gpr[67] = spu_shufb(gpr[70], gpr[70], gpr[10]);
    gpr[60] = spu_ila(0xFD50);
    gpr[15] = nc_tail_read(ls, 0x165A0);
    gpr[21] = spu_a(gpr[65], gpr[22]);
    gpr[16] = nc_tail_read(ls, 0x16A00);
    gpr[20] = spu_ai(gpr[63], -28);
    gpr[40] = nc_tail_read(ls, gpr[66]._u32[0] + 0x10);
    gpr[64] = spu_a(gpr[67], gpr[6]);
    gpr[39] = nc_tail_read(ls, gpr[66]._u32[0] + 0x0);
    gpr[50] = spu_andi(gpr[21], 127);
    gpr[17] = spu_fsmbi(0xFFFF);
    gpr[62] = spu_rotmi(gpr[64], -3);
    gpr[61] = spu_andbi(gpr[64], 7);
    gpr[45] = spu_shufb(gpr[50], gpr[50], gpr[10]);
    gpr[42] = spu_sf(gpr[60], gpr[59]);
    gpr[51] = spu_ila(0x125E0);
    gpr[38] = spu_shufb(gpr[61], gpr[61], gpr[9]);
    gpr[52] = spu_andbi(gpr[62], 31);
    gpr[34] = spu_shufb(gpr[61], gpr[61], gpr[2]);
    gpr[43] = spu_ila(0x126E0);
    gpr[33] = spu_shufb(gpr[61], gpr[61], gpr[11]);
    gpr[18] = spu_a(gpr[45], gpr[6]);
    gpr[49] = spu_shufb(gpr[52], gpr[52], gpr[9]);
    gpr[37] = spu_rotmi(gpr[21], -3);
    gpr[48] = spu_shufb(gpr[52], gpr[52], gpr[2]);
    gpr[19] = spu_a(gpr[51], gpr[42]);
    gpr[47] = spu_shufb(gpr[52], gpr[52], gpr[11]);
    gpr[23] = spu_a(gpr[43], gpr[42]);
    gpr[46] = spu_a(gpr[13], gpr[49]);
    gpr[44] = spu_a(gpr[13], gpr[48]);
    gpr[24] = nc_tail_read(ls, gpr[37]._u32[0] + 0x10);
    gpr[41] = spu_a(gpr[13], gpr[47]);
    gpr[36] = spu_shufb(gpr[39], gpr[40], gpr[46]);
    gpr[32] = spu_shufb(gpr[39], gpr[40], gpr[44]);
    gpr[35] = spu_shufb(gpr[39], gpr[40], gpr[41]);
    gpr[25] = nc_tail_read(ls, gpr[37]._u32[0] + 0x0);
    gpr[53] = spu_shl(gpr[36], gpr[38]);
    gpr[57] = spu_shl(gpr[32], gpr[34]);
    gpr[58] = spu_shl(gpr[35], gpr[33]);
    gpr[79] = spu_rotm(gpr[53], gpr[20]);
    gpr[4] = spu_rotm(gpr[57], gpr[20]);
    gpr[31] = spu_rotm(gpr[58], gpr[20]);
    gpr[56] = spu_rotqbyi(gpr[79], 4);
    gpr[55] = spu_rotqbyi(gpr[4], 8);
    gpr[54] = spu_rotqbyi(gpr[31], 12);
    gpr[30] = spu_rotqbyi(gpr[79], 8);
    gpr[45] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[56]._u32[0]);
    gpr[44] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[55]._u32[0]);
    gpr[43] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[54]._u32[0]);
    gpr[29] = spu_rotqbyi(gpr[79], 12);
    gpr[28] = spu_rotqbyi(gpr[4], 4);
    gpr[26] = spu_rotqbyi(gpr[4], 12);
    gpr[7] = spu_rotqbyi(gpr[31], 8);
    gpr[27] = spu_rotqbyi(gpr[31], 4);
    gpr[42] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[31]._u32[0]);
    gpr[46] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[30]._u32[0]);
    gpr[41] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[29]._u32[0]);
    gpr[40] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[28]._u32[0]);
    gpr[39] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[27]._u32[0]);
    gpr[38] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[26]._u32[0]);
    gpr[37] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[7]._u32[0]);
    gpr[47] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[4]._u32[0]);
    gpr[36] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[79]._u32[0]);
    gpr[35] = spu_shufb(gpr[45], gpr[43], gpr[14]);
    gpr[34] = spu_shufb(gpr[44], gpr[42], gpr[14]);
    gpr[33] = spu_shufb(gpr[40], gpr[41], gpr[14]);
    gpr[32] = spu_shufb(gpr[38], gpr[39], gpr[14]);
    gpr[31] = spu_shufb(gpr[47], gpr[46], gpr[15]);
    gpr[50] = spu_shufb(gpr[34], gpr[35], gpr[15]);
    gpr[30] = spu_shufb(gpr[47], gpr[46], gpr[14]);
    gpr[49] = spu_shufb(gpr[36], gpr[37], gpr[14]);
    gpr[52] = spu_shufb(gpr[33], gpr[49], gpr[14]);
    gpr[51] = spu_rotmi(gpr[18], -3);
    gpr[53] = spu_shufb(gpr[30], gpr[32], gpr[15]);
    gpr[55] = spu_shufb(gpr[34], gpr[35], gpr[14]);
    gpr[58] = spu_shufb(gpr[33], gpr[49], gpr[15]);
    gpr[59] = spu__xr_fm(gpr[52], gpr[50]);
    gpr[69] = spu_shufb(gpr[40], gpr[41], gpr[15]);
    gpr[70] = spu_andbi(gpr[51], 31);
    gpr[71] = spu_shufb(gpr[30], gpr[32], gpr[14]);
    gpr[72] = spu_andbi(gpr[18], 7);
    gpr[74] = spu_shufb(gpr[38], gpr[39], gpr[15]);
    gpr[73] = spu__xr_fm(gpr[55], gpr[53]);
    gpr[77] = spu_shufb(gpr[36], gpr[37], gpr[15]);
    gpr[76] = spu_shufb(gpr[70], gpr[70], gpr[9]);
    gpr[75] = spu_shufb(gpr[70], gpr[70], gpr[2]);
    gpr[78] = spu__xr_fma(gpr[58], gpr[55], gpr[59], 0x80000000u, 0);
    gpr[79] = spu_shufb(gpr[44], gpr[42], gpr[15]);
    gpr[4] = spu__xr_fm(gpr[71], gpr[58]);
    gpr[7] = spu_shufb(gpr[31], gpr[74], gpr[14]);
    gpr[18] = spu_a(gpr[13], gpr[76]);
    gpr[26] = spu_shufb(gpr[72], gpr[72], gpr[9]);
    gpr[27] = spu_a(gpr[13], gpr[75]);
    gpr[28] = spu_shufb(gpr[45], gpr[43], gpr[15]);
    gpr[39] = spu__xr_fma(gpr[50], gpr[71], gpr[73], 0x80000000u, 0);
    gpr[40] = spu_shufb(gpr[69], gpr[77], gpr[14]);
    gpr[41] = spu_shufb(gpr[25], gpr[24], gpr[18]);
    gpr[43] = spu__xr_fm(gpr[78], gpr[7]);
    gpr[42] = spu_shufb(gpr[72], gpr[72], gpr[2]);
    gpr[45] = spu_shufb(gpr[25], gpr[24], gpr[27]);
    gpr[44] = spu__xr_fma(gpr[53], gpr[52], gpr[4], 0x80000000u, 0);
    gpr[48] = spu_shufb(gpr[70], gpr[70], gpr[11]);
    gpr[50] = spu_shl(gpr[41], gpr[26]);
    gpr[49] = spu_shufb(gpr[69], gpr[77], gpr[15]);
    gpr[51] = spu_shufb(gpr[31], gpr[74], gpr[15]);
    gpr[55] = spu_shl(gpr[45], gpr[42]);
    gpr[54] = spu_shufb(gpr[72], gpr[72], gpr[11]);
    gpr[57] = spu__xr_fma(gpr[39], gpr[40], gpr[43], 0, 0);
    gpr[58] = spu_shufb(gpr[79], gpr[28], gpr[14]);
    gpr[35] = spu_rotm(gpr[50], gpr[20]);
    gpr[29] = nc_tail_read(ls, gpr[3]._u32[0] + 0x0);
    gpr[77] = spu_a(gpr[13], gpr[48]);
    gpr[61] = spu_shufb(gpr[79], gpr[28], gpr[15]);
    gpr[56] = spu_rotm(gpr[55], gpr[20]);
    gpr[62] = spu_shufb(gpr[51], gpr[49], gpr[16]);
    gpr[78] = spu_and(gpr[51], gpr[49]);
    gpr[76] = spu_shufb(gpr[25], gpr[24], gpr[77]);
    gpr[73] = spu_rotqbyi(gpr[35], 8);
    gpr[74] = spu__xr_fma(gpr[44], gpr[58], gpr[57], 0, 0);
    gpr[75] = spu_rotqbyi(gpr[35], 12);
    gpr[72] = spu_and(gpr[61], gpr[78]);
    gpr[70] = spu_rotqbyi(gpr[56], 4);
    gpr[21] = spu_a(gpr[21], gpr[22]);
    gpr[52] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[56]._u32[0]);
    gpr[63] = spu_andi(gpr[3], 15);
    gpr[65] = spu_rotqbyi(gpr[56], 8);
    gpr[71] = spu_shl(gpr[76], gpr[54]);
    gpr[53] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[73]._u32[0]);
    gpr[64] = spu_andi(gpr[21], 127);
    gpr[41] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[75]._u32[0]);
    gpr[69] = spu_fcgt(gpr[12], gpr[74]);
    gpr[59] = spu_rotqbyi(gpr[35], 4);
    gpr[67] = spu_ceqhi(gpr[72], 0);
    gpr[40] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[70]._u32[0]);
    gpr[66] = spu_rotm(gpr[71], gpr[20]);
    gpr[68] = spu_rotqbyi(gpr[56], 12);
    gpr[60] = spu_andc(gpr[67], gpr[69]);
    gpr[44] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[65]._u32[0]);
    gpr[56] = spu_sfi(gpr[63], 16);
    gpr[38] = spu_shufb(gpr[64], gpr[64], gpr[10]);
    gpr[45] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[59]._u32[0]);
    gpr[34] = spu_gb(gpr[60]);
    gpr[31] = spu_shufb(gpr[52], gpr[53], gpr[15]);
    gpr[28] = spu_shlqby(gpr[17], gpr[56]);
    gpr[33] = spu_rotqbyi(gpr[66], 12);
    gpr[37] = spu_shli(gpr[34], 4);
    gpr[30] = spu_shufb(gpr[52], gpr[53], gpr[14]);
    gpr[63] = spu_rotqbyi(gpr[66], 8);
    gpr[36] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[35]._u32[0]);
    gpr[32] = spu_rotqbyi(gpr[66], 4);
    gpr[65] = nc_tail_read(ls, gpr[19]._u32[0] + gpr[37]._u32[0]);
    gpr[18] = spu_a(gpr[38], gpr[6]);
    gpr[64] = nc_tail_read(ls, gpr[23]._u32[0] + gpr[37]._u32[0]);
    gpr[67] = spu_cntb(gpr[34]);
    gpr[43] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[33]._u32[0]);
    gpr[39] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[32]._u32[0]);
    gpr[33] = spu_shufb(gpr[40], gpr[41], gpr[14]);
    gpr[47] = spu_rotmi(gpr[21], -3);
    gpr[38] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[68]._u32[0]);
    gpr[27] = spu_mpyui(gpr[67], 6);
    gpr[42] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[66]._u32[0]);
    gpr[60] = spu_shufb(gpr[62], gpr[61], gpr[65]);
    gpr[57] = spu_shufb(gpr[62], gpr[61], gpr[64]);
    gpr[37] = nc_tail_read(ls, gpr[5]._u32[0] + gpr[63]._u32[0]);
    gpr[35] = spu_shufb(gpr[45], gpr[43], gpr[14]);
    gpr[48] = spu_rotqby(gpr[60], gpr[56]);
    gpr[24] = nc_tail_read(ls, gpr[47]._u32[0] + 0x10);
    gpr[26] = spu_rotqby(gpr[57], gpr[56]);
    gpr[34] = spu_shufb(gpr[44], gpr[42], gpr[14]);
    gpr[32] = spu_shufb(gpr[38], gpr[39], gpr[14]);
    spu_ls_write128(ctx, gpr[3]._u32[0] + -0x20, gpr[48]);
    gpr[46] = spu_selb(gpr[26], gpr[48], gpr[28]);
    gpr[25] = nc_tail_read(ls, gpr[47]._u32[0] + 0x0);
    gpr[54] = spu_selb(gpr[29], gpr[26], gpr[28]);
    gpr[49] = spu_shufb(gpr[36], gpr[37], gpr[14]);
    gpr[50] = spu_shufb(gpr[34], gpr[35], gpr[15]);
    gpr[8] = spu_ai(gpr[8], -1);
    spu_ls_write128(ctx, gpr[3]._u32[0] + -0x10, gpr[46]);
    spu_ls_write128(ctx, gpr[3]._u32[0] + 0x0, gpr[54]);
    gpr[3] = spu_sf(gpr[27], gpr[3]);
    memcpy(ctx->gpr + 2, gpr + 2, 78 * sizeof *gpr);
}

/* [GT6 0222] GT6_CAR_KEEP_0222 integration for 0x13D20 (default 0 = OFF).
 *   0 = OFF (zero-overhead single relaxed load)
 *   1 = ON  (active cache: copy packed output & update r3, skip cull loop)
 *   2 = SHADOW/PARITY (run both cull loop & cache, verify byte-for-byte) */
static atomic_int s_ck_mode_0222 = -1;
static gt6_ck_cache_t s_ck_cache_0222;
static uint8_t* s_ck_slab_0222;
static atomic_int s_ck_init_0222 = 0; /* 0=uninit, 1=initing, 2=ready */
static atomic_uint_fast64_t s_ck_calls_0222 = 0;
static SPU_THREAD_LOCAL float t_ck_lod_y_0222 = 1.0f;

static inline int gt6_ck_mode_fast_0222(void)
{
    int m = atomic_load_explicit(&s_ck_mode_0222, memory_order_relaxed);
    if (__builtin_expect(m < 0, 0)) {
        m = gt6_ck_mode_from_env();
        atomic_store_explicit(&s_ck_mode_0222, m, memory_order_relaxed);
    }
    return m;
}

static void gt6_ck_ensure_init_0222(int mode)
{
    if (atomic_load_explicit(&s_ck_init_0222, memory_order_acquire) == 2)
        return;
    int expected = 0;
    if (!atomic_compare_exchange_strong_explicit(&s_ck_init_0222, &expected, 1,
            memory_order_acq_rel, memory_order_acquire)) {
        while (atomic_load_explicit(&s_ck_init_0222, memory_order_acquire) != 2)
            _mm_pause();
        return;
    }
    const uint32_t mb = gt6_ck_mb_from_env();
    uint32_t bytes = mb * 1024u * 1024u;
    uint8_t* slab = (uint8_t*)malloc(bytes);
    if (!slab) {
        bytes = 32u * 1024u * 1024u;
        slab = (uint8_t*)malloc(bytes);
    }
    if (slab && gt6_ck_init(&s_ck_cache_0222, 0x50000000u, bytes, GT6_CK_TABLE_DEFAULT, mode)) {
        s_ck_slab_0222 = slab;
    } else {
        free(slab);
        s_ck_slab_0222 = NULL;
        s_ck_cache_0222.mode = GT6_CK_MODE_OFF;
    }
    atomic_store_explicit(&s_ck_init_0222, 2, memory_order_release);
}

const gt6_ck_stats_t* gt6_native_cull_ck_stats_0222(void)
{
    return &s_ck_cache_0222.stats;
}

void gt6_native_cull_ck_set_lod_0222(float y)
{
    t_ck_lod_y_0222 = y;
}

void gt6_native_cull_ck_reset_0222(int mode)
{
    if (mode != GT6_CK_MODE_OFF) {
        gt6_ck_ensure_init_0222(mode);
        if (s_ck_cache_0222.table) {
            gt6_ck_reset_epoch(&s_ck_cache_0222);
            memset(&s_ck_cache_0222.stats, 0, sizeof(s_ck_cache_0222.stats));
            s_ck_cache_0222.mode = mode;
        }
    }
    atomic_store_explicit(&s_ck_calls_0222, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_ck_mode_0222, mode, memory_order_release);
}

/* [GT6 0222] Bit-exact 2-group (8-triangle) AVX2/FMA determinant kernel for 0x13D20
 * (default ON, rollback GT6_NATIVE_SPU_0222=0). Returns 1 if fast AVX2 path executed
 * all 8 lanes (no input > 2^40 in mag), or 0 if caller should use the exact helper path. */
static atomic_int s_native_spu_0222 = -1;
int gt6_native_spu_0222_on(void)
{
    int e = atomic_load_explicit(&s_native_spu_0222, memory_order_relaxed);
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_SPU_0222");
        e = !(v && v[0] == '0' && v[1] == '\0');
        atomic_store_explicit(&s_native_spu_0222, e, memory_order_relaxed);
    }
    return e;
}

void gt6_native_spu_0222_reset_0222(int mode)
{
    if (mode < 0) {
        atomic_store_explicit(&s_native_spu_0222, -1, memory_order_release);
    } else {
        atomic_store_explicit(&s_native_spu_0222, mode != 0 ? 1 : 0, memory_order_release);
    }
}

static inline __m256 xr_pos0_256(__m256 s)
{
    const __m256i i = _mm256_castps_si256(s);
    return _mm256_castsi256_ps(_mm256_andnot_si256(_mm256_cmpeq_epi32(i, _mm256_set1_epi32((int)0x80000000u)), i));
}

static inline int gt6_native_cull_det8_avx2_0222_inl(const __m256i X[3], const __m256i Y[3], const __m256i W[3],
                                                     __m256i* out_det, __m256i* out_p4)
{
    const __m256i absm = _mm256_set1_epi32(0x7FFFFFFF);
    __m256i mx = _mm256_max_epu32(_mm256_and_si256(X[0], absm), _mm256_and_si256(X[1], absm));
    mx = _mm256_max_epu32(mx, _mm256_max_epu32(_mm256_and_si256(X[2], absm), _mm256_and_si256(Y[0], absm)));
    mx = _mm256_max_epu32(mx, _mm256_max_epu32(_mm256_and_si256(Y[1], absm), _mm256_and_si256(Y[2], absm)));
    mx = _mm256_max_epu32(mx, _mm256_max_epu32(_mm256_and_si256(W[0], absm), _mm256_and_si256(W[1], absm)));
    mx = _mm256_max_epu32(mx, _mm256_and_si256(W[2], absm));
    const __m256i big = _mm256_cmpgt_epi32(mx, _mm256_set1_epi32(0x537FFFFF));
    if (__builtin_expect(!_mm256_testz_si256(big, big), 0))
        return 0;
    const __m256 neg = _mm256_castsi256_ps(_mm256_set1_epi32((int)0x80000000u));
    const __m256 x0 = _mm256_castsi256_ps(X[0]), x1 = _mm256_castsi256_ps(X[1]), x2 = _mm256_castsi256_ps(X[2]);
    const __m256 y0 = _mm256_castsi256_ps(Y[0]), y1 = _mm256_castsi256_ps(Y[1]), y2 = _mm256_castsi256_ps(Y[2]);
    const __m256 f59 = xr_pos0_256(_mm256_mul_ps(x1, y2));
    const __m256 f73 = xr_pos0_256(_mm256_mul_ps(x2, y0));
    const __m256 f78 = xr_pos0_256(_mm256_fmadd_ps(_mm256_xor_ps(y1, neg), x2, f59));
    const __m256 f4  = xr_pos0_256(_mm256_mul_ps(x0, y1));
    const __m256 f39 = xr_pos0_256(_mm256_fmadd_ps(_mm256_xor_ps(y2, neg), x0, f73));
    const __m256 f43 = xr_pos0_256(_mm256_mul_ps(f78, _mm256_castsi256_ps(W[0])));
    const __m256 f44 = xr_pos0_256(_mm256_fmadd_ps(_mm256_xor_ps(y0, neg), x1, f4));
    const __m256 f57 = xr_pos0_256(_mm256_fmadd_ps(f39, _mm256_castsi256_ps(W[1]), f43));
    *out_det = _mm256_castps_si256(xr_pos0_256(_mm256_fmadd_ps(f44, _mm256_castsi256_ps(W[2]), f57)));
    *out_p4  = _mm256_castps_si256(f4);
    return 1;
}

int gt6_native_cull_det8_avx2_0222(const __m256i X[3], const __m256i Y[3], const __m256i W[3],
                                   __m256i* out_det, __m256i* out_p4)
{
    return gt6_native_cull_det8_avx2_0222_inl(X, Y, W, out_det, out_p4);
}

static inline void nc_decode_group(const uint8_t* ls, uint32_t bitpos, u128 r6,
                                   uint32_t vbase, uint32_t width, uint32_t cnt,
                                   int fast, int usual, int try11, uint32_t fast_bo,
                                   __m128i bswap, __m128i lsq, __m128i vb4, __m128i cntv,
                                   __m128i X[3], __m128i Y[3], __m128i W[3], __m128i F[3])
{
    __m128i rec[12];
    if (usual && (bitpos & 127u) <= fast_bo && try11) {
        /* Groups 0 and 1 fit in the first window. Group 2 starts at
         * byte 11 or 12 and fits in the overlapping window at byte 11. */
        const uint8_t* stream = ls + (bitpos >> 3);
        const __m128i lo = _mm_loadu_si128((const __m128i*)stream);
        const __m128i hi = _mm_loadu_si128((const __m128i*)(stream + 11u));
        const unsigned b0 = bitpos & 7u;
        NC_COUNT(1, 3);
#pragma clang loop unroll(full)
        for (unsigned k = 0; k < 3; ++k) {
            const __m128i be = _mm_shuffle_epi8(k == 2 ? hi : lo, s_dc11[b0][k]);
            const __m128i d = _mm_srli_epi32(_mm_sllv_epi32(be, s_dsh[11][b0][k]), 17);
            nc_load4(ls, _mm_and_si128(_mm_add_epi32(d, vb4), lsq), rec + 4 * k);
        }
    } else if (usual && (bitpos & 127u) <= fast_bo) {
        const __m128i u0 = _mm_loadu_si128((const __m128i*)(ls + (bitpos >> 3)));
        const __m128i u1 = _mm_loadu_si128((const __m128i*)(ls + (bitpos >> 3) + 16u));
        const unsigned b0 = bitpos & 7u;
        NC_COUNT(0, 6);
        for (int k = 0; k < 3; ++k) {
            const __m128i be = _mm_or_si128(_mm_shuffle_epi8(u0, s_dc0[width][b0][k]), _mm_shuffle_epi8(u1, s_dc1[width][b0][k]));
            __m128i d = _mm_sllv_epi32(be, s_dsh[width][b0][k]);
            d = _mm_and_si128(_mm_add_epi32(_mm_srl_epi32(d, cntv), vb4), lsq);
            nc_load4(ls, d, rec + 4 * k);
        }
    } else if (fast) {
        const uint32_t at = (bitpos >> 3) & ~15u;
        const __m128i lo = _mm_loadu_si128((const __m128i*)(ls + at));
        const __m128i hi = _mm_loadu_si128((const __m128i*)(ls + at + 16u));
        const uint32_t splat = (bitpos & 127u) * 0x01010101u;
        for (unsigned k = 0; k < 3; ++k)
            nc_load4(ls, nc_decode_win(lo, hi, splat + r6._u32[k], cntv, vb4, lsq), rec + 4 * k);
    } else {
        uint8_t win[36];
        memcpy(win, ls + ((bitpos >> 3) & SPU_LS_MASK & ~15u), 16);
        memcpy(win + 16, ls + (((bitpos >> 3) + 16u) & SPU_LS_MASK & ~15u), 16);
        memcpy(win + 32, win, 4);
        const uint32_t splat = (bitpos & 127u) * 0x01010101u;
        for (int k = 0; k < 3; ++k) {
            const uint32_t s = splat + r6._u32[k];               /* r64 / r18, word k = SPU bytes 4k..4k+3 */
            for (int j = 0; j < 4; ++j) {
                const unsigned sh = 24u - 8u * (unsigned)j;
                const uint32_t o = ((s >> 3) >> sh) & 31u, b = (s >> sh) & 7u;
                uint32_t v;
                memcpy(&v, win + o, 4);
                const uint32_t x = __builtin_bswap32(v) << b;
                const uint32_t idx16 = cnt < 32u ? x >> cnt : 0u;
                rec[4 * k + j] = _mm_loadu_si128((const __m128i*)(ls + ((vbase + idx16) & SPU_LS_MASK & ~15u)));
            }
        }
    }
    if (!fast)
        for (unsigned i = 0; i < 12; ++i)
            rec[i] = _mm_shuffle_epi8(rec[i], bswap);
    /* x, y, w, flags of the three vertices of the four triangles */
    for (int r = 0; r < 3; ++r) {
        const __m128i t0 = _mm_unpacklo_epi32(rec[r], rec[3 + r]), t1 = _mm_unpacklo_epi32(rec[6 + r], rec[9 + r]);
        const __m128i t2 = _mm_unpackhi_epi32(rec[r], rec[3 + r]), t3 = _mm_unpackhi_epi32(rec[6 + r], rec[9 + r]);
        X[r] = _mm_unpacklo_epi64(t0, t1); Y[r] = _mm_unpackhi_epi64(t0, t1);
        W[r] = _mm_unpacklo_epi64(t2, t3); F[r] = _mm_unpackhi_epi64(t2, t3);
    }
    if (fast) {
        for (unsigned r = 0; r < 3; ++r) {
            X[r] = _mm_shuffle_epi8(X[r], bswap);
            Y[r] = _mm_shuffle_epi8(Y[r], bswap);
            W[r] = _mm_shuffle_epi8(W[r], bswap);
        }
    }
}

static inline u128 nc_det4_one(const __m128i X[3], const __m128i Y[3], const __m128i W[3], u128* p4)
{
    /* every input below 2^40 in magnitude (no Inf / NaN pattern = the SPU's extended range either): no product
     * or sum on the way can reach FLT_MAX (2^123 at most), so the helpers would take every lane as the native
     * op gives it and raise the same exception flags; otherwise the helpers themselves, as the loop does */
    const __m128i absm = _mm_set1_epi32(0x7FFFFFFF);
    __m128i mx = _mm_max_epu32(_mm_and_si128(X[0], absm), _mm_and_si128(X[1], absm));
    mx = _mm_max_epu32(mx, _mm_max_epu32(_mm_and_si128(X[2], absm), _mm_and_si128(Y[0], absm)));
    mx = _mm_max_epu32(mx, _mm_max_epu32(_mm_and_si128(Y[1], absm), _mm_and_si128(Y[2], absm)));
    mx = _mm_max_epu32(mx, _mm_max_epu32(_mm_and_si128(W[0], absm), _mm_and_si128(W[1], absm)));
    mx = _mm_max_epu32(mx, _mm_and_si128(W[2], absm));
    const __m128i big = _mm_cmpgt_epi32(mx, _mm_set1_epi32(0x537FFFFF));   /* biased exponent above 166 */
    if (__builtin_expect(_mm_testz_si128(big, big), 1)) {
        const __m128 x0 = _mm_castsi128_ps(X[0]), x1 = _mm_castsi128_ps(X[1]), x2 = _mm_castsi128_ps(X[2]);
        const __m128 y0 = _mm_castsi128_ps(Y[0]), y1 = _mm_castsi128_ps(Y[1]), y2 = _mm_castsi128_ps(Y[2]);
        const __m128 f59 = xr_pos0(_mm_mul_ps(x1, y2));
        const __m128 f73 = xr_pos0(_mm_mul_ps(x2, y0));
        const __m128 f78 = xr_pos0(_mm_fmadd_ps(XR_NEG(y1), x2, f59));
        const __m128 f4 = xr_pos0(_mm_mul_ps(x0, y1));
        const __m128 f39 = xr_pos0(_mm_fmadd_ps(XR_NEG(y2), x0, f73));
        const __m128 f43 = xr_pos0(_mm_mul_ps(f78, _mm_castsi128_ps(W[0])));
        const __m128 f44 = xr_pos0(_mm_fmadd_ps(XR_NEG(y0), x1, f4));
        const __m128 f57 = xr_pos0(_mm_fmadd_ps(f39, _mm_castsi128_ps(W[1]), f43));
        *p4 = cu(_mm_castps_si128(f4));
        return cu(_mm_castps_si128(xr_pos0(_mm_fmadd_ps(f44, _mm_castsi128_ps(W[2]), f57))));
    } else {
        const u128 p59 = spu__xr_fm(cu(X[1]), cu(Y[2]));
        const u128 p73 = spu__xr_fm(cu(X[2]), cu(Y[0]));
        const u128 p78 = spu__xr_fma(cu(Y[1]), cu(X[2]), p59, 0x80000000u, 0);
        *p4 = spu__xr_fm(cu(X[0]), cu(Y[1]));
        const u128 p39 = spu__xr_fma(cu(Y[2]), cu(X[0]), p73, 0x80000000u, 0);
        const u128 p43 = spu__xr_fm(p78, cu(W[0]));
        const u128 p44 = spu__xr_fma(cu(Y[0]), cu(X[1]), *p4, 0x80000000u, 0);
        const u128 p57 = spu__xr_fma(p39, cu(W[1]), p43, 0, 0);
        return spu__xr_fma(p44, cu(W[2]), p57, 0, 0);
    }
}

static inline void nc_pack_store_group(uint8_t* ls, u128 det, const __m128i F[3],
                                       int fast, u128 zero, __m128i bswap, __m128i hi16,
                                       const uint8_t rev4[16], uint32_t* io_r3)
{
    uint32_t r3 = *io_r3;
    const __m128i back = cm(spu_fcgt(zero, det));
    /* kept: ceqhi(flags AND, 0) and not back, bit 0 of each word; gb puts word 0 in bit 3 */
    const __m128i fand = _mm_and_si128(F[2], _mm_and_si128(F[0], F[1]));
    const __m128i flags = fast ? _mm_srli_epi32(fand, 16) : fand;
    const __m128i keep = _mm_andnot_si128(back, _mm_cmpeq_epi16(flags, _mm_setzero_si128()));
    const unsigned mask = rev4[_mm_movemask_ps(_mm_castsi128_ps(_mm_slli_epi32(keep, 31)))];
    /* the 32 bytes below r3 (the module's tables on r62 = the v0 | v1 halves and on v2's flags word, in
     * local-store byte order), stored as the lifted loop's three quadword stores leave them: the quadword at
     * r3 - 32 - (r3 & 15) is the first 16 rotated right by r3 & 15, then the 32 bytes themselves at r3 - 32 */
    const __m128i pair = fast ? _mm_or_si128(_mm_andnot_si128(hi16, F[0]), _mm_slli_epi32(F[1], 16))
                              : _mm_shuffle_epi8(_mm_or_si128(_mm_and_si128(F[0], hi16), _mm_srli_epi32(F[1], 16)), bswap);
    const __m128i v2f = fast ? F[2] : _mm_shuffle_epi8(F[2], bswap);
    const __m128i lo = _mm_or_si128(_mm_shuffle_epi8(pair, s_pa[mask][0]), _mm_shuffle_epi8(v2f, s_pb[mask][0]));
    const __m128i hi = _mm_or_si128(_mm_shuffle_epi8(pair, s_pa[mask][1]), _mm_shuffle_epi8(v2f, s_pb[mask][1]));
    _mm_storeu_si128((__m128i*)(ls + ((r3 & ~15u) - 32u)), _mm_shuffle_epi8(lo, s_rot[r3 & 15u]));
    _mm256_storeu_si256((__m256i*)(ls + r3 - 32u), _mm256_set_m128i(hi, lo));
    *io_r3 = r3 - 6u * (uint32_t)__builtin_popcount(mask);
}

int gt6_native_cull_13d20(spu_context* ctx)
{
    if (!gt6_cull_on())
        return nc_refused(0);
    if (!spu__x8_rz())
        return nc_refused(1);
    if (g_spu_ls_rdiag || g_spu_ls_wdiag)
        return nc_refused(2);
#ifdef SPU_DIRECT_TAILCALLS
    /* the chain 13D20 -> 13D50 -> 13E80 -> 13E88 goes through three SPU_DIRECTs; run only where all three continue */
    if (!(g_spu_direct > 0) || !ctx->steps || g_spu_stack_reset_hint[(0x13D50u >> 2) & 1023u] ||
        g_spu_stack_reset_hint[(0x13E80u >> 2) & 1023u] || g_spu_stack_reset_hint[(0x13E88u >> 2) & 1023u])
        return nc_refused(3);
#endif
    if (ctx->int_enable && (ctx->event_status & ctx->event_mask))
        return nc_refused(4);
    const uint32_t groups = ctx->gpr[8]._u32[0];
    if (groups == 0 || groups > 65536u)
        return nc_refused(5);
    uint8_t* const ls = ctx->ls;
    if (atomic_load_explicit(&s_tables, memory_order_acquire) != 2)
        make_tables();
    const int fast = cull_fast_0185();
    if (fast) {
        if (!tables_match(ls))
            return nc_refused(7);
    } else {
        if (memcmp(ls + 0x162E0, k_162E0, 16) || memcmp(ls + 0x165A0, k_165A0, 32) || memcmp(ls + 0x169E0, k_169E0, 48))
            return nc_refused(6);
        for (unsigned m = 0; m < 16; ++m)
            if (memcmp(ls + 0x165E0 + 16 * m, s_pack[m], 16) || memcmp(ls + 0x166E0 + 16 * m, s_pack[m] + 16, 16))
                return nc_refused(7);
    }

    const u128 r6 = ctx->gpr[6];
    const uint32_t vbase = ctx->gpr[5]._u32[0];
    const uint32_t bit0 = (ctx->gpr[4]._u32[0] << 3) + ctx->gpr[7]._u32[0];   /* r65 = (r4 << 3) + r7 */
    const uint32_t step = r6._u8[12 ^ 3];                                     /* r22 = (r6 << 9 bytes) & 255 */
    const uint32_t width = r6._u8[1 ^ 3];                                     /* r20 = width - 28 */
    const uint32_t cnt = (28u - width) & 63u;                                 /* rotm r20: right by -(r20) & 63 */
    uint32_t r3 = ctx->gpr[3]._u32[0];

    /* the ranges: the stream windows, the records, the output */
    const uint64_t last = (uint64_t)bit0 + (uint64_t)(groups - 1u) * step;
    if (last > 0xFFFFFFFFull)
        return nc_refused(8);
    const uint32_t s_lo = (bit0 >> 3) & ~15u, s_hi = (((uint32_t)last >> 3) & ~15u) + 32u;
    if (s_hi > SPU_LS_SIZE || ((bit0 >> 3) & ~(uint32_t)SPU_LS_MASK))
        return nc_refused(9);
    const uint32_t v_span = cnt >= 32u ? 16u : (cnt <= 13u ? (uint32_t)SPU_LS_SIZE : (1u << (32u - cnt)) + 16u);
    const uint32_t v_lo = vbase & SPU_LS_MASK & ~15u;
    if (v_span >= SPU_LS_SIZE || v_lo + v_span > SPU_LS_SIZE)
        return nc_refused(10);
    const uint64_t o_low = (uint64_t)r3 - 32u - 24ull * (groups - 1u);
    if (r3 > SPU_LS_SIZE - 16u || (int64_t)o_low < 0)
        return nc_refused(11);
    const uint32_t o_lo = (uint32_t)o_low & ~15u, o_hi = (r3 & ~15u) + 16u;
    if (span_overlap(o_lo, o_hi, s_lo, s_hi) || span_overlap(o_lo, o_hi, v_lo, v_lo + v_span))
        return nc_refused(12);
    /* The last group consumes one speculative stream window originally
     * prefetched before the previous store. Require it to remain intact,
     * along with all the constant tables that are reloaded by the tail. */
    if (fast && groups > 1u) {
        const uint32_t next = (uint32_t)((last + step) >> 3) & ~15u;
        if (next + 32u > SPU_LS_SIZE || span_overlap(o_lo, o_hi, next, next + 32u) ||
            span_overlap(o_lo, o_hi, 0x162e0u, 0x162f0u) ||
            span_overlap(o_lo, o_hi, 0x165a0u, 0x167e0u) ||
            span_overlap(o_lo, o_hi, 0x169e0u, 0x16a10u)) return nc_refused(12);
    }
    /* a store into resident code is noted per store by the lifted code (spu_ls_code_store_check): leave that to it */
    for (uint32_t pg = o_lo >> SPU_CODE_PAGE_SHIFT; pg <= ((o_hi - 1u) >> SPU_CODE_PAGE_SHIFT); ++pg)
        if (ctx->resident_code_pages[pg >> 6] & (UINT64_C(1) << (pg & 63)))
            return nc_refused(13);
    /* the usual index layout: r6 byte i = i * w, w <= 16, and the 32 bytes the fast decode reads inside the LS */
    int usual = width <= NC_WMAX && ((uint32_t)last >> 3) + 32u <= SPU_LS_SIZE;
    const int try11 = usual && fast && width == 11u && groups > 1u && cull_fast_0186();
    if (try11) {
        const __m128i expected = _mm_setr_epi32(0x000b1621, 0x2c37424d, 0x58636e79, 0);
        const __m128i diff = _mm_xor_si128(cm(r6), expected);
        usual = _mm_testz_si128(diff, _mm_setr_epi32(-1, -1, -1, 0));
    } else {
        for (unsigned i = 0; usual && i < 12; ++i)
            usual = r6._u8[i ^ 3] == i * width;
    }
    const uint32_t fast_bo = usual ? 231u - 11u * width : 0u;      /* a group with bo <= this: the fast decode */
    if (!s_said[usual ? 15 : 14]) {
        s_said[usual ? 15 : 14] = 1;
        fprintf(stderr, "[native-cull] 13D20 native: first call with %s index layout (%u groups, width %u)\n",
                usual ? "the usual" : "another", groups, width);
    }

    /* [GT6 0222] GT6_CAR_KEEP_0222 lookup (0 = OFF single-load bypass) */
    const int ck_mode = gt6_ck_mode_fast_0222();
    const uint32_t r3_orig = r3;
    gt6_ck_key128_t ck_key = { 0, 0 };
    uint8_t ck_bucket = 0;
    int ck_promote = 0;
    const gt6_ck_entry_t* ck_hit = NULL;
    if (__builtin_expect(ck_mode != GT6_CK_MODE_OFF, 0)) {
        gt6_ck_ensure_init_0222(ck_mode);
        if (s_ck_slab_0222 && s_ck_cache_0222.table) {
            ck_bucket = gt6_ck_lod_bucket(t_ck_lod_y_0222);
            const uint64_t s_hash = gt6_ck_hash_bytes(ls + s_lo, (size_t)(s_hi - s_lo), (uint64_t)bit0);
            const uint64_t v_hash = gt6_ck_hash_bytes(ls + v_lo, (size_t)v_span, s_hash);
            const uint64_t p_hash = gt6_ck_hash_bytes(&r6, sizeof(r6), (uint64_t)(r3 & 15u));
            const uint32_t attr_sig = (groups << 16) | ((width & 0xFFu) << 8) | (step & 0xFFu);
            ck_key = gt6_ck_make_key(0x13D20u, attr_sig, vbase, v_hash, p_hash, ck_bucket);
            ck_hit = gt6_ck_lookup(&s_ck_cache_0222, ck_key, ck_bucket, &ck_promote);
            if (ck_mode == GT6_CK_MODE_ON && ck_hit) {
                const uint32_t out_bytes = ck_hit->idx_count * 2u;
                const uint32_t rel = ck_hit->ib_ea - s_ck_cache_0222.kept_base_ea;
                if (out_bytes <= r3_orig && out_bytes <= ck_hit->size_bytes &&
                    (uint64_t)rel + out_bytes <= (uint64_t)s_ck_cache_0222.kept_size) {
                    if (out_bytes > 0u)
                        memcpy(ls + (r3_orig - out_bytes), s_ck_slab_0222 + rel, out_bytes);
                    ctx->gpr[3]._u32[0] = r3_orig - out_bytes;
                    if (fast) {
                        nc_finish85(ctx, groups - 1u);
                    } else {
                        ctx->gpr[2] = spu_ls_read128(ctx, 0x162E0);
                        for (int k = 0; k < 4; ++k)
                            ctx->gpr[8]._u32[k] -= groups;
                    }
                    return 1;
                }
            }
        }
    }

    const __m128i bswap = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
    const __m128i hi16 = _mm_set1_epi32((int)0xFFFF0000u), lsq = _mm_set1_epi32((int)(SPU_LS_MASK & ~15u));
    const __m128i vb4 = _mm_set1_epi32((int)vbase), cntv = _mm_cvtsi32_si128((int)cnt);
    const u128 zero = cu(_mm_setzero_si128());
    static const uint8_t rev4[16] = { 0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15 };
    u128 p4 = ctx->gpr[4];
    uint32_t bitpos = bit0;
    const uint32_t ngroups = groups - (uint32_t)fast;
    const int use_avx2 = gt6_native_spu_0222_on();
    for (uint32_t g = 0; g < ngroups; ) {
        if (use_avx2 && (g + 1u < ngroups)) {
            __m128i X0[3], Y0[3], W0[3], F0[3];
            __m128i X1[3], Y1[3], W1[3], F1[3];
            nc_decode_group(ls, bitpos, r6, vbase, width, cnt, fast, usual, try11, fast_bo,
                            bswap, lsq, vb4, cntv, X0, Y0, W0, F0);
            bitpos += step;
            nc_decode_group(ls, bitpos, r6, vbase, width, cnt, fast, usual, try11, fast_bo,
                            bswap, lsq, vb4, cntv, X1, Y1, W1, F1);
            bitpos += step;
            __m256i X8[3], Y8[3], W8[3], det8, p4_8;
            for (int r = 0; r < 3; ++r) {
                X8[r] = _mm256_set_m128i(X1[r], X0[r]);
                Y8[r] = _mm256_set_m128i(Y1[r], Y0[r]);
                W8[r] = _mm256_set_m128i(W1[r], W0[r]);
            }
            u128 det0, det1;
            if (__builtin_expect(gt6_native_cull_det8_avx2_0222_inl(X8, Y8, W8, &det8, &p4_8), 1)) {
                det0 = cu(_mm256_castsi256_si128(det8));
                det1 = cu(_mm256_extracti128_si256(det8, 1));
                p4 = cu(_mm256_extracti128_si256(p4_8, 1));
            } else {
                det0 = nc_det4_one(X0, Y0, W0, &p4);
                det1 = nc_det4_one(X1, Y1, W1, &p4);
            }
            nc_pack_store_group(ls, det0, F0, fast, zero, bswap, hi16, rev4, &r3);
            nc_pack_store_group(ls, det1, F1, fast, zero, bswap, hi16, rev4, &r3);
            g += 2u;
        } else {
            __m128i X[3], Y[3], W[3], F[3];
            nc_decode_group(ls, bitpos, r6, vbase, width, cnt, fast, usual, try11, fast_bo,
                            bswap, lsq, vb4, cntv, X, Y, W, F);
            bitpos += step;
            const u128 det = nc_det4_one(X, Y, W, &p4);
            nc_pack_store_group(ls, det, F, fast, zero, bswap, hi16, rev4, &r3);
            g += 1u;
        }
    }
    ctx->gpr[3]._u32[0] = r3;
    if (__builtin_expect(ck_mode != GT6_CK_MODE_OFF, 0) && s_ck_slab_0222 && s_ck_cache_0222.table) {
        const uint32_t out_bytes = r3_orig - r3;
        if (ck_mode == GT6_CK_MODE_PARITY && ck_hit) {
            const uint32_t rel = ck_hit->ib_ea - s_ck_cache_0222.kept_base_ea;
            if (out_bytes == ck_hit->idx_count * 2u &&
                (uint64_t)rel + out_bytes <= (uint64_t)s_ck_cache_0222.kept_size) {
                (void)gt6_ck_parity_compare(&s_ck_cache_0222, ls + r3, s_ck_slab_0222 + rel, out_bytes);
            } else {
                GT6_CK_INC(&s_ck_cache_0222.stats.parity_checks);
                GT6_CK_INC(&s_ck_cache_0222.stats.parity_mismatches);
            }
        } else if (ck_promote && out_bytes <= r3_orig) {
            const gt6_ck_entry_t* pe = gt6_ck_promote(&s_ck_cache_0222, ck_key, ck_bucket,
                                                      0u, out_bytes > 0u ? out_bytes : 16u,
                                                      out_bytes / 2u, 0u);
            if (pe && out_bytes > 0u) {
                const uint32_t rel = pe->ib_ea - s_ck_cache_0222.kept_base_ea;
                if ((uint64_t)rel + out_bytes <= (uint64_t)s_ck_cache_0222.kept_size)
                    memcpy(s_ck_slab_0222 + rel, ls + r3, out_bytes);
            }
        }
        if (ck_mode == GT6_CK_MODE_PARITY) {
            const uint64_t calls = atomic_fetch_add_explicit(&s_ck_calls_0222, 1u, memory_order_relaxed) + 1u;
            if (calls == 1u || (calls % 500u) == 0u) {
                fprintf(stderr,
                        "[gt6-ck] calls=%llu hits=%llu misses=%llu promotions=%llu parity_checks=%llu parity_mismatches=%llu bytes_used=%llu\n",
                        (unsigned long long)calls,
                        (unsigned long long)GT6_CK_LOAD(&s_ck_cache_0222.stats.hits),
                        (unsigned long long)GT6_CK_LOAD(&s_ck_cache_0222.stats.misses),
                        (unsigned long long)GT6_CK_LOAD(&s_ck_cache_0222.stats.promotions),
                        (unsigned long long)GT6_CK_LOAD(&s_ck_cache_0222.stats.parity_checks),
                        (unsigned long long)GT6_CK_LOAD(&s_ck_cache_0222.stats.parity_mismatches),
                        (unsigned long long)GT6_CK_LOAD(&s_ck_cache_0222.stats.bytes_used));
            }
        }
    }
    if (fast) {
        nc_finish85(ctx, groups - 1u);
        return 1;
    }
    ctx->gpr[2] = spu_ls_read128(ctx, 0x162E0);
    ctx->gpr[4] = p4;
    for (int k = 0; k < 4; ++k)
        ctx->gpr[8]._u32[k] -= groups;
    return 1;
}

#else
static inline void nc_decode_group(const uint8_t* ls, uint32_t bitpos, u128 r6,
                                   uint32_t vbase, uint32_t width, uint32_t cnt,
                                   int fast, int usual, int try11, uint32_t fast_bo,
                                   __m128i bswap, __m128i lsq, __m128i vb4, __m128i cntv,
                                   __m128i X[3], __m128i Y[3], __m128i W[3], __m128i F[3])
{
    __m128i rec[12];
    if (usual && (bitpos & 127u) <= fast_bo && try11) {
        /* Groups 0 and 1 fit in the first window. Group 2 starts at
         * byte 11 or 12 and fits in the overlapping window at byte 11. */
        const uint8_t* stream = ls + (bitpos >> 3);
        const __m128i lo = _mm_loadu_si128((const __m128i*)stream);
        const __m128i hi = _mm_loadu_si128((const __m128i*)(stream + 11u));
        const unsigned b0 = bitpos & 7u;
        NC_COUNT(1, 3);
#pragma clang loop unroll(full)
        for (unsigned k = 0; k < 3; ++k) {
            const __m128i be = _mm_shuffle_epi8(k == 2 ? hi : lo, s_dc11[b0][k]);
            const __m128i d = _mm_srli_epi32(_mm_sllv_epi32(be, s_dsh[11][b0][k]), 17);
            nc_load4(ls, _mm_and_si128(_mm_add_epi32(d, vb4), lsq), rec + 4 * k);
        }
    } else if (usual && (bitpos & 127u) <= fast_bo) {
        const __m128i u0 = _mm_loadu_si128((const __m128i*)(ls + (bitpos >> 3)));
        const __m128i u1 = _mm_loadu_si128((const __m128i*)(ls + (bitpos >> 3) + 16u));
        const unsigned b0 = bitpos & 7u;
        NC_COUNT(0, 6);
        for (int k = 0; k < 3; ++k) {
            const __m128i be = _mm_or_si128(_mm_shuffle_epi8(u0, s_dc0[width][b0][k]), _mm_shuffle_epi8(u1, s_dc1[width][b0][k]));
            __m128i d = _mm_sllv_epi32(be, s_dsh[width][b0][k]);
            d = _mm_and_si128(_mm_add_epi32(_mm_srl_epi32(d, cntv), vb4), lsq);
            nc_load4(ls, d, rec + 4 * k);
        }
    } else if (fast) {
        const uint32_t at = (bitpos >> 3) & ~15u;
        const __m128i lo = _mm_loadu_si128((const __m128i*)(ls + at));
        const __m128i hi = _mm_loadu_si128((const __m128i*)(ls + at + 16u));
        const uint32_t splat = (bitpos & 127u) * 0x01010101u;
        for (unsigned k = 0; k < 3; ++k)
            nc_load4(ls, nc_decode_win(lo, hi, splat + r6._u32[k], cntv, vb4, lsq), rec + 4 * k);
    } else {
        uint8_t win[36];
        memcpy(win, ls + ((bitpos >> 3) & SPU_LS_MASK & ~15u), 16);
        memcpy(win + 16, ls + (((bitpos >> 3) + 16u) & SPU_LS_MASK & ~15u), 16);
        memcpy(win + 32, win, 4);
        const uint32_t splat = (bitpos & 127u) * 0x01010101u;
        for (int k = 0; k < 3; ++k) {
            const uint32_t s = splat + r6._u32[k];               /* r64 / r18, word k = SPU bytes 4k..4k+3 */
            for (int j = 0; j < 4; ++j) {
                const unsigned sh = 24u - 8u * (unsigned)j;
                const uint32_t o = ((s >> 3) >> sh) & 31u, b = (s >> sh) & 7u;
                uint32_t v;
                memcpy(&v, win + o, 4);
                const uint32_t x = __builtin_bswap32(v) << b;
                const uint32_t idx16 = cnt < 32u ? x >> cnt : 0u;
                rec[4 * k + j] = _mm_loadu_si128((const __m128i*)(ls + ((vbase + idx16) & SPU_LS_MASK & ~15u)));
            }
        }
    }
    if (!fast)
        for (unsigned i = 0; i < 12; ++i)
            rec[i] = _mm_shuffle_epi8(rec[i], bswap);
    /* x, y, w, flags of the three vertices of the four triangles */
    for (int r = 0; r < 3; ++r) {
        const __m128i t0 = _mm_unpacklo_epi32(rec[r], rec[3 + r]), t1 = _mm_unpacklo_epi32(rec[6 + r], rec[9 + r]);
        const __m128i t2 = _mm_unpackhi_epi32(rec[r], rec[3 + r]), t3 = _mm_unpackhi_epi32(rec[6 + r], rec[9 + r]);
        X[r] = _mm_unpacklo_epi64(t0, t1); Y[r] = _mm_unpackhi_epi64(t0, t1);
        W[r] = _mm_unpacklo_epi64(t2, t3); F[r] = _mm_unpackhi_epi64(t2, t3);
    }
    if (fast) {
        for (unsigned r = 0; r < 3; ++r) {
            X[r] = _mm_shuffle_epi8(X[r], bswap);
            Y[r] = _mm_shuffle_epi8(Y[r], bswap);
            W[r] = _mm_shuffle_epi8(W[r], bswap);
        }
    }
}

static inline u128 nc_det4_one(const __m128i X[3], const __m128i Y[3], const __m128i W[3], u128* p4)
{
    /* every input below 2^40 in magnitude (no Inf / NaN pattern = the SPU's extended range either): no product
     * or sum on the way can reach FLT_MAX (2^123 at most), so the helpers would take every lane as the native
     * op gives it and raise the same exception flags; otherwise the helpers themselves, as the loop does */
    const __m128i absm = _mm_set1_epi32(0x7FFFFFFF);
    __m128i mx = _mm_max_epu32(_mm_and_si128(X[0], absm), _mm_and_si128(X[1], absm));
    mx = _mm_max_epu32(mx, _mm_max_epu32(_mm_and_si128(X[2], absm), _mm_and_si128(Y[0], absm)));
    mx = _mm_max_epu32(mx, _mm_max_epu32(_mm_and_si128(Y[1], absm), _mm_and_si128(Y[2], absm)));
    mx = _mm_max_epu32(mx, _mm_max_epu32(_mm_and_si128(W[0], absm), _mm_and_si128(W[1], absm)));
    mx = _mm_max_epu32(mx, _mm_and_si128(W[2], absm));
    const __m128i big = _mm_cmpgt_epi32(mx, _mm_set1_epi32(0x537FFFFF));   /* biased exponent above 166 */
    if (__builtin_expect(_mm_testz_si128(big, big), 1)) {
        const __m128 x0 = _mm_castsi128_ps(X[0]), x1 = _mm_castsi128_ps(X[1]), x2 = _mm_castsi128_ps(X[2]);
        const __m128 y0 = _mm_castsi128_ps(Y[0]), y1 = _mm_castsi128_ps(Y[1]), y2 = _mm_castsi128_ps(Y[2]);
        const __m128 f59 = xr_pos0(_mm_mul_ps(x1, y2));
        const __m128 f73 = xr_pos0(_mm_mul_ps(x2, y0));
        const __m128 f78 = xr_pos0(_mm_fmadd_ps(XR_NEG(y1), x2, f59));
        const __m128 f4 = xr_pos0(_mm_mul_ps(x0, y1));
        const __m128 f39 = xr_pos0(_mm_fmadd_ps(XR_NEG(y2), x0, f73));
        const __m128 f43 = xr_pos0(_mm_mul_ps(f78, _mm_castsi128_ps(W[0])));
        const __m128 f44 = xr_pos0(_mm_fmadd_ps(XR_NEG(y0), x1, f4));
        const __m128 f57 = xr_pos0(_mm_fmadd_ps(f39, _mm_castsi128_ps(W[1]), f43));
        *p4 = cu(_mm_castps_si128(f4));
        return cu(_mm_castps_si128(xr_pos0(_mm_fmadd_ps(f44, _mm_castsi128_ps(W[2]), f57))));
    } else {
        const u128 p59 = spu__xr_fm(cu(X[1]), cu(Y[2]));
        const u128 p73 = spu__xr_fm(cu(X[2]), cu(Y[0]));
        const u128 p78 = spu__xr_fma(cu(Y[1]), cu(X[2]), p59, 0x80000000u, 0);
        *p4 = spu__xr_fm(cu(X[0]), cu(Y[1]));
        const u128 p39 = spu__xr_fma(cu(Y[2]), cu(X[0]), p73, 0x80000000u, 0);
        const u128 p43 = spu__xr_fm(p78, cu(W[0]));
        const u128 p44 = spu__xr_fma(cu(Y[0]), cu(X[1]), *p4, 0x80000000u, 0);
        const u128 p57 = spu__xr_fma(p39, cu(W[1]), p43, 0, 0);
        return spu__xr_fma(p44, cu(W[2]), p57, 0, 0);
    }
}

static inline void nc_pack_store_group(uint8_t* ls, u128 det, const __m128i F[3],
                                       int fast, u128 zero, __m128i bswap, __m128i hi16,
                                       const uint8_t rev4[16], uint32_t* io_r3)
{
    uint32_t r3 = *io_r3;
    const __m128i back = cm(spu_fcgt(zero, det));
    /* kept: ceqhi(flags AND, 0) and not back, bit 0 of each word; gb puts word 0 in bit 3 */
    const __m128i fand = _mm_and_si128(F[2], _mm_and_si128(F[0], F[1]));
    const __m128i flags = fast ? _mm_srli_epi32(fand, 16) : fand;
    const __m128i keep = _mm_andnot_si128(back, _mm_cmpeq_epi16(flags, _mm_setzero_si128()));
    const unsigned mask = rev4[_mm_movemask_ps(_mm_castsi128_ps(_mm_slli_epi32(keep, 31)))];
    /* the 32 bytes below r3 (the module's tables on r62 = the v0 | v1 halves and on v2's flags word, in
     * local-store byte order), stored as the lifted loop's three quadword stores leave them: the quadword at
     * r3 - 32 - (r3 & 15) is the first 16 rotated right by r3 & 15, then the 32 bytes themselves at r3 - 32 */
    const __m128i pair = fast ? _mm_or_si128(_mm_andnot_si128(hi16, F[0]), _mm_slli_epi32(F[1], 16))
                              : _mm_shuffle_epi8(_mm_or_si128(_mm_and_si128(F[0], hi16), _mm_srli_epi32(F[1], 16)), bswap);
    const __m128i v2f = fast ? F[2] : _mm_shuffle_epi8(F[2], bswap);
    const __m128i lo = _mm_or_si128(_mm_shuffle_epi8(pair, s_pa[mask][0]), _mm_shuffle_epi8(v2f, s_pb[mask][0]));
    const __m128i hi = _mm_or_si128(_mm_shuffle_epi8(pair, s_pa[mask][1]), _mm_shuffle_epi8(v2f, s_pb[mask][1]));
    _mm_storeu_si128((__m128i*)(ls + ((r3 & ~15u) - 32u)), _mm_shuffle_epi8(lo, s_rot[r3 & 15u]));
    _mm256_storeu_si256((__m256i*)(ls + r3 - 32u), _mm256_set_m128i(hi, lo));
    *io_r3 = r3 - 6u * (uint32_t)__builtin_popcount(mask);
}

int gt6_native_cull_13d20(spu_context* ctx) { (void)ctx; return 0; }
const gt6_ck_stats_t* gt6_native_cull_ck_stats_0222(void) { return NULL; }
void gt6_native_cull_ck_set_lod_0222(float y) { (void)y; }
void gt6_native_cull_ck_reset_0222(int mode) { (void)mode; }
int gt6_native_spu_0222_on(void) { return 0; }
void gt6_native_spu_0222_reset_0222(int mode) { (void)mode; }
#endif
