/* gt6_native_audb468.c - [GT6 0201] the engine-sound synthesiser's voice-record packer (SGX audio module socisynth, load
 * 0x04C00, loop LS 0xB468 / 0xB4D0) as native code. Third audio leaf after 0x9318 ([GT6 0198]) and 0x12DC0 ([GT6 0199]); the
 * sound of the game is mixed by ONE SPU host thread that runs out of time on 6-core CPUs without AVX-512. This loop took
 * 11.3 % of all SPU float fix-up calls of a race ([GT6 0180]).
 *
 * The lifted loop, once per voice i (r16 = 656 i, r18 = i + 1 after it; V = r17 + r16 = the voice record, 16 aligned; the
 * output record O = r15 + 24 i), builds 24 bytes with six read-modify-write quad inserts:
 *     O+0  halfword <- voice bytes 0..1               (rotqby by r16 + 14, chd)
 *     O+2  halfword <- voice bytes 10..11             (rotqbyi 8, chd)
 *     O+4  halfword <- low 16 bits of cfltu(word at V+0x208, 158)
 *     O+6  halfword <- low 16 bits of cfltu(fm(r21, word at V+0x0C), 173)
 *     O+8  word     <- fm(r22, word at V+0x10)
 *     O+16 doubleword <- bytes V+0x130 .. V+0x137     (cdd)
 * Only word 0 of every operand is used; words 1-3 of r21 / r22 / the loaded quads are other fields of the record (flags, ints
 * read as floats) that often sit in the SPU's extended range, so the lifted fm paid exact fix-ups on garbage lanes. The loop
 * ends (do-while) when r19 <= r18, always after at least one voice; the only exit is 0xB530 and the registers live there are
 * r19 r20 r24 (scratch/aud/live.py), none of which the loop writes.
 *
 * aud_try_b468(ctx) returns 1 when it did the whole loop (LS committed exactly as the lifted loop leaves it; r15 / r16 / r18
 * advanced as the lifted loop leaves them) and the lifted code goes on at 0xB530, 0 when a guard failed (LS and registers
 * untouched: the lifted loop runs). Exactness by construction: the two multiplies and the two cfltu are the SAME helpers the
 * lifted code calls (spu_fm / spu_cfltu), on a quad whose four lanes all hold the word-0 operand, so lane 0 of the result is
 * the lifted lane 0 for every input (denormals, zeros of both signs, extended range, overflow) and no value-range fall-back is
 * needed. The stores are the same bytes as the quad read-modify-write (every other byte of a quad is written back unchanged),
 * in the same order. Guards (fall back to the lifted loop): LS diagnostics armed, stride != 656, r16 / r17 not 16 aligned,
 * output not 8 aligned, count over 1024, any address outside the LS, the output intersecting the voice array (the lifted loop
 * reads each voice just before it writes the record, so overlap would be order dependent), a resident code page under the
 * output (the lifted write would report it).
 *
 * The call sits at the end of the dispatcher B3E0 (the only way into the loop; the lifted B468 / B4D0 loop back to each other),
 * generated spu_audio/gt6_socisynth_04c00/spu_recomp.c, put back by tools/native_audb468_hook.py after a new lift. On by
 * default; GT6_NATIVE_AUDB468=0 off. The first line "[audb468]" after 4,096 calls and then every 2^20 calls gives how many
 * calls ran native and why the others did not. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* 0 native, 1 diagnostics armed, 2 stride / alignment, 3 count, 4 address range, 5 output meets the voices, 6 code page */
unsigned long long g_audb468_stat[8];
#define AUD_STAT(i) (g_audb468_stat[i]++)

#define AUD_MAXV 1024u

static inline uint32_t aud_be32(const uint8_t* p) { uint32_t w; memcpy(&w, p, 4); return __builtin_bswap32(w); }
static inline void aud_st_be32(uint8_t* p, uint32_t v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
static inline u128 aud_splat(uint32_t w) { u128 r; r._u32[0] = r._u32[1] = r._u32[2] = r._u32[3] = w; return r; }

int aud_try_b468(spu_context* ctx)
{
    if (__builtin_expect(g_spu_ls_rdiag != 0 || g_spu_ls_wdiag != 0, 0)) { AUD_STAT(1); return 0; }
    const uint32_t V0 = ctx->gpr[17]._u32[0], R = ctx->gpr[16]._u32[0], S = ctx->gpr[23]._u32[0], P = ctx->gpr[15]._u32[0];
    if (__builtin_expect(S != 656u || ((V0 | R) & 15u) != 0 || (P & 7u) != 0, 0)) { AUD_STAT(2); return 0; }
    const int64_t cnt = (int64_t)(int32_t)ctx->gpr[19]._u32[0] - (int64_t)(int32_t)ctx->gpr[18]._u32[0];
    const uint32_t n = cnt < 1 ? 1u : (cnt > (int64_t)AUD_MAXV ? 0u : (uint32_t)cnt);   /* do-while: at least one voice */
    if (__builtin_expect(n == 0, 0)) { AUD_STAT(3); return 0; }
    if (__builtin_expect(P >= (uint32_t)SPU_LS_SIZE || V0 >= (uint32_t)SPU_LS_SIZE || R >= (uint32_t)SPU_LS_SIZE, 0)) { AUD_STAT(4); return 0; }
    const uint64_t vlo = (uint64_t)V0 + R, vhi = vlo + 656ull * (n - 1u) + 0x210u;
    const uint64_t olo = P & ~15ull, ohi = ((uint64_t)P + 24ull * n + 15u) & ~15ull;
    if (__builtin_expect(vhi > (uint64_t)SPU_LS_SIZE || ohi > (uint64_t)SPU_LS_SIZE, 0)) { AUD_STAT(4); return 0; }
    if (__builtin_expect(!(ohi <= vlo || olo >= vhi), 0)) { AUD_STAT(5); return 0; }
    for (uint32_t pg = (uint32_t)olo >> SPU_CODE_PAGE_SHIFT, pe = (uint32_t)(ohi - 1u) >> SPU_CODE_PAGE_SHIFT; pg <= pe; pg++)
        if (__builtin_expect((ctx->resident_code_pages[pg >> 6] >> (pg & 63)) & 1u, 0)) { AUD_STAT(6); return 0; }

    const u128 k21 = aud_splat(ctx->gpr[21]._u32[0]), k22 = aud_splat(ctx->gpr[22]._u32[0]);
    uint8_t* const ls = ctx->ls;
    const uint8_t* v = ls + vlo;
    uint8_t* o = ls + P;
    for (uint32_t i = 0; i < n; i++, v += 656, o += 24) {
        const u128 c2 = spu_cfltu(aud_splat(aud_be32(v + 0x208)), 158);                     /* O+4 */
        const u128 m3 = spu_fm(k21, aud_splat(aud_be32(v + 0x0C)));                         /* O+6 */
        const u128 c3 = spu_cfltu(m3, 173);
        const u128 m4 = spu_fm(k22, aud_splat(aud_be32(v + 0x10)));                         /* O+8 */
        o[0] = v[0]; o[1] = v[1];
        o[2] = v[10]; o[3] = v[11];
        o[4] = (uint8_t)(c2._u32[0] >> 8); o[5] = (uint8_t)c2._u32[0];
        o[6] = (uint8_t)(c3._u32[0] >> 8); o[7] = (uint8_t)c3._u32[0];
        aud_st_be32(o + 8, m4._u32[0]);
        memcpy(o + 16, v + 0x130, 8);
    }
    /* registers: the loop's own counters (whole quads, as the lifted spu_ai / spu_a leave them; dead at 0xB530) */
    for (int l = 0; l < 4; l++) {
        ctx->gpr[15]._u32[l] += 24u * n;
        ctx->gpr[16]._u32[l] += ctx->gpr[23]._u32[l] * n;
        ctx->gpr[18]._u32[l] += n;
    }
    AUD_STAT(0);
    return 1;
}

static int s_audb468_env = -1;
static unsigned long long s_audb468_calls, s_audb468_next = 4096;

/* the hook's entry: the switch, the call, now and then a line. 0 = run the lifted loop, 1 = go on at 0xB530 */
int gt6_native_audb468(spu_context* ctx)
{
    int e = s_audb468_env;
    if (__builtin_expect(e < 0, 0)) {
        const char* v = getenv("GT6_NATIVE_AUDB468");
        e = !(v && v[0] == '0' && v[1] == '\0');
        s_audb468_env = e;
        fprintf(stderr, "[audb468] the engine-sound voice-record packer (socisynth 0xB468) as native code: %s\n",
                e ? "on (GT6_NATIVE_AUDB468=0 turns it off)" : "off");
    }
    if (!e) return 0;
    const int done = aud_try_b468(ctx);
    if (__builtin_expect(++s_audb468_calls >= s_audb468_next, 0)) {
        s_audb468_next = s_audb468_calls + (1ull << 20);
        fprintf(stderr, "[audb468] %llu calls: %llu native; the lifted loop for diagnostics %llu, stride / alignment %llu, "
                        "count %llu, address %llu, output meets voices %llu, code page %llu\n",
                s_audb468_calls, g_audb468_stat[0], g_audb468_stat[1], g_audb468_stat[2], g_audb468_stat[3],
                g_audb468_stat[4], g_audb468_stat[5], g_audb468_stat[6]);
    }
    return done;
}
