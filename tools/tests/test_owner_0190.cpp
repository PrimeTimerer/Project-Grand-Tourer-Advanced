#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "gt6_lod_0190.h"
#include "gt6_owner_trace_0190.h"
#include "ps3recomp/runtime/spu/spu_context.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at line %d: %s\n", __LINE__,      \
                         #cond);                                                 \
            std::abort();                                                        \
        }                                                                        \
    } while (0)

namespace {

inline void write_be32(uint8_t* p, uint32_t v)
{
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[3] = static_cast<uint8_t>(v & 0xFFu);
}

inline void write_be16(uint8_t* p, uint16_t v)
{
    p[0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[1] = static_cast<uint8_t>(v & 0xFFu);
}

inline void write_be_f32(uint8_t* p, float v)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    write_be32(p, bits);
}

inline uint32_t f32_bits(float v)
{
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    return bits;
}

/* Compact SHA-256 for verifying zero guest-memory mutation. */
std::array<uint8_t, 32> sha256_bytes(const uint8_t* data, size_t len)
{
    static constexpr uint32_t K[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    auto rotr = [](uint32_t x, uint32_t n) { return (x >> n) | (x << (32u - n)); };
    uint32_t h[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ull;
    std::vector<uint8_t> buf(data, data + len);
    buf.push_back(0x80u);
    while ((buf.size() % 64u) != 56u)
        buf.push_back(0x00u);
    for (int i = 7; i >= 0; --i)
        buf.push_back(static_cast<uint8_t>((bit_len >> (i * 8)) & 0xFFu));

    for (size_t off = 0; off < buf.size(); off += 64u) {
        uint32_t w[64]{};
        for (int i = 0; i < 16; ++i) {
            const uint8_t* p = &buf[off + static_cast<size_t>(i) * 4u];
            w[i] = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
                   (uint32_t(p[2]) << 8) | uint32_t(p[3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = hh + S1 + ch + K[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    std::array<uint8_t, 32> out{};
    for (int i = 0; i < 8; ++i)
        write_be32(&out[static_cast<size_t>(i) * 4u], h[i]);
    return out;
}

struct GuestFixture {
    uint8_t j[96]{};
    uint8_t m[48]{};
    uint8_t k[80]{};
    uint8_t e[8]{};
};

GuestFixture make_fixture(uint32_t next_j_ea, uint32_t k_ea, uint32_t m_ea,
                          uint32_t e_base_ea, uint16_t idx, float s_val,
                          float p00, float p11, float near_m)
{
    GuestFixture fx{};
    write_be32(fx.j + 0x00, next_j_ea);
    write_be32(fx.j + 0x04, k_ea);
    write_be32(fx.j + 0x08, 0x31000000u);
    write_be32(fx.j + 0x20, 0x32000000u);
    write_be32(fx.j + 0x24, m_ea);
    write_be16(fx.j + 0x3A, idx);
    write_be_f32(fx.j + 0x3C, s_val);
    write_be_f32(fx.j + 0x40, 1.0f);
    write_be32(fx.j + 0x48, 0x33000000u);
    write_be16(fx.j + 0x4C, 0);
    write_be16(fx.j + 0x4E, 1);

    fx.m[0x07] = 4;
    write_be32(fx.m + 0x08, e_base_ea);
    write_be_f32(fx.m + 0x0C, 1.0f);
    write_be_f32(fx.m + 0x18, 1.0f);
    write_be_f32(fx.m + 0x1C, 10.0f);
    fx.m[0x20] = 16;
    write_be16(fx.m + 0x28, 8);

    // K+00..3F identity-like clip matrix + K+40 P00, K+44 P11, K+48 near, K+4C cull-flip
    write_be_f32(fx.k + 0x00, p00);
    write_be_f32(fx.k + 0x14, p11);
    write_be_f32(fx.k + 0x28, 1.0f);
    write_be_f32(fx.k + 0x2C, 1.0f);
    write_be_f32(fx.k + 0x40, p00);
    write_be_f32(fx.k + 0x44, p11);
    write_be_f32(fx.k + 0x48, near_m);
    write_be32(fx.k + 0x4C, 0u);

    write_be16(fx.e + 0x02, 1);
    write_be16(fx.e + 0x04, 1);
    write_be16(fx.e + 0x06, 1);
    return fx;
}

uint32_t invoke_5ba0(spu_context& ctx, uint32_t ls_addr, const uint8_t* j_96, float source_s)
{
    std::memcpy(ctx.ls + ls_addr, j_96, 96);
    const uint32_t s_bits = f32_bits(source_s);
    ctx.gpr[85]._u32[0] = ls_addr;
    for (int i = 0; i < 4; ++i)
        ctx.gpr[16]._u32[i] = s_bits;

    const uint32_t candidate = gt6_lod_0190_link_bits(
        &ctx, static_cast<uint32_t>(ctx.image_id), ls_addr, s_bits, ctx.ls + ls_addr);
    if (candidate != s_bits) {
        for (int i = 0; i < 4; ++i)
            ctx.gpr[16]._u32[i] = candidate;
    }
    return candidate;
}

spu_context make_spu(uint32_t spu_id, uint32_t image_id, uint32_t pc)
{
    spu_context ctx{};
    ctx.ls = ctx.ls_store;
    ctx.spu_id = spu_id;
    ctx.image_id = static_cast<int>(image_id);
    ctx.resident_ovl = 0;
    ctx.pc = pc;
    return ctx;
}

/* Test 1: Same model on two different cars (Car A = Player Human, Car B = Distant AI) */
void test_same_model_two_cars(const char* out_dir)
{
    gt6_owner190_reset_for_test(out_dir, 4096, 64, 16);
    gt6_owner190_set_view_state(1, 1, 0x1001u, 0, 0, 0);

    // Both share modelset_id = 0x4242, part_id = 7, patch_group_id = 11.
    gt6_owner190_sync_entry(1, 0x20000100u, 0x20001000u, 0, 0x20010000u,
                            0x1001u, 0x20020000u, GT6_OWNER_VT_HUMAN,
                            0x20030000u, 0, 0, 1, 1);
    gt6_owner190_sync_entry(1, 0x20000200u, 0x20002000u, 1, 0x20011000u,
                            0x1002u, 0x20021000u, GT6_OWNER_VT_GROVE,
                            0x20031000u, 1, 0, 0, 1);

    const float s_val = 98.0f;
    const uint32_t s_bits = f32_bits(s_val);
    GuestFixture fxA = make_fixture(0, 0x21000000u, 0x21001000u, 0x21002000u, 0, s_val, 1.0f, 1.0f, 0.5f);
    GuestFixture fxB = make_fixture(0, 0x21000000u, 0x21003000u, 0x21004000u, 1, s_val, 1.0f, 1.0f, 0.5f);

    spu_context spu = make_spu(0, 249, 0x5BA0);

    // Car A (Player Human) -> even if far with geom proof, MUST be protected!
    gt6_owner190_begin_car_submit(1, 1, 0x1001u, 0x4242u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 120.0f, 2.0f, 1, 1);
    gt6_owner190_note_ppu_j(0x30001000u, 0, 7, 11, 0x00C2F970u,
                            fxA.j, fxA.m, fxA.k, fxA.e, 1, 1, 100);
    gt6_owner190_end_car_submit();
    gt6_owner190_set_test_geom_proof(0x30001000u, 1, 0.01f);

    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1000u, 0x30001000u, 96, fxA.j);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4E04, 0x21660u, 0x21000000u, 80, fxA.k);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4CA4, 0x11C0u, 0x21001000u, 48, fxA.m);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4EA4, 0x1200u, 0x21002000u, 8, fxA.e);

    CHECK(invoke_5ba0(spu, 0x1000u, fxA.j, s_val) == s_bits);
    Gt6Owner190Stats stA{};
    gt6_owner190_get_stats(&stA);
    CHECK(stA.last_matched == 1);
    CHECK(stA.last_role == OWNER_ROLE_PLAYER_HUMAN);
    CHECK(stA.last_ai_owner_verified == 0);
    CHECK(stA.last_quality_certified == 0);
    CHECK(stA.last_applied == 0);

    // Car B (Distant AI, same modelset_id = 0x4242) -> distinct owner_id, ai_owner_verified == 1
    gt6_owner190_begin_car_submit(1, 1, 0x1002u, 0x4242u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 120.0f, 2.0f, 1, 1);
    gt6_owner190_note_ppu_j(0x30002000u, 0, 7, 11, 0x00C2F970u,
                            fxB.j, fxB.m, fxB.k, fxB.e, 1, 1, 101);
    gt6_owner190_end_car_submit();

    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1100u, 0x30002000u, 96, fxB.j);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4CA4, 0x12C0u, 0x21003000u, 48, fxB.m);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4EA4, 0x1300u, 0x21004008u, 8, fxB.e);

    CHECK(invoke_5ba0(spu, 0x1100u, fxB.j, s_val) == s_bits);
    Gt6Owner190Stats stB{};
    gt6_owner190_get_stats(&stB);
    CHECK(stB.last_matched == 1);
    CHECK(stB.last_role == OWNER_ROLE_AI);
    CHECK(stB.last_ai_owner_verified == 1);
    CHECK(stB.last_dist_size_pass == 1);
    CHECK(stB.last_owner_id != stA.last_owner_id);
    CHECK(stB.applied == 0);
    gt6_owner190_window(1000, 1, 1);
    gt6_owner190_shutdown();
    std::printf("[PASS] test_same_model_two_cars\n");
}

/* Test 2: Free Run with 2 Human drivers + ctl_ai_flag==0 candidate -> ALL protected */
void test_freerun_two_humans()
{
    gt6_owner190_reset_for_test(nullptr, 1024, 16, 16);
    gt6_owner190_set_view_state(2, 1, 0, 0, 0, 0);

    // Human 1 (entry 0), Human 2 (entry 1, even if ctl_ai_flag=1), Candidate 3 (ctl_ai_flag=0)
    gt6_owner190_sync_entry(2, 0x20100100u, 0x20101000u, 0, 0x20110000u,
                            0x2001u, 0x20120000u, GT6_OWNER_VT_HUMAN,
                            0x20130000u, 0, 0, 1, 1);
    gt6_owner190_sync_entry(2, 0x20100200u, 0x20102000u, 1, 0x20111000u,
                            0x2002u, 0x20121000u, GT6_OWNER_VT_HUMAN,
                            0x20131000u, 1, 0, 0, 1);
    gt6_owner190_sync_entry(2, 0x20100300u, 0x20103000u, 2, 0x20112000u,
                            0x2003u, 0x20122000u, GT6_OWNER_VT_GROVE,
                            0x20132000u, 0, 0, 0, 1);

    const float s_val = 98.0f;
    const uint32_t s_bits = f32_bits(s_val);
    spu_context spu = make_spu(1, 249, 0x5BA0);

    for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t inst = 0x2001u + i;
        const uint32_t j_ea = 0x30100000u + i * 0x100u;
        GuestFixture fx = make_fixture(0, 0x21100000u, 0x21101000u, 0x21102000u, 0, s_val, 1.0f, 1.0f, 0.5f);
        gt6_owner190_begin_car_submit(2, 1, inst, 0x5000u, 0, GT6_PASS_MAIN,
                                      0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                      0, 0.0f, 0.0f, 140.0f, 2.0f, 2, 2);
        gt6_owner190_note_ppu_j(j_ea, 0, 1, 1, 0x00C2F970u,
                                fx.j, fx.m, fx.k, fx.e, 2, 2, 200 + i);
        gt6_owner190_end_car_submit();
        gt6_owner190_set_test_geom_proof(j_ea, 1, 0.01f);
        gt6_owner190_note_spu_get(1, 249, 0, 0x4A54, 0x1000u + i * 0x100u, j_ea, 96, fx.j);
        CHECK(invoke_5ba0(spu, 0x1000u + i * 0x100u, fx.j, s_val) == s_bits);

        Gt6Owner190Stats st{};
        gt6_owner190_get_stats(&st);
        CHECK(st.last_role == OWNER_ROLE_PLAYER_HUMAN);
        CHECK(st.last_ai_owner_verified == 0);
        CHECK(st.last_quality_certified == 0);
        CHECK(st.last_applied == 0);
    }
    Gt6Owner190Stats final_st{};
    gt6_owner190_get_stats(&final_st);
    CHECK(final_st.ai_owner_verified == 0);
    CHECK(final_st.quality_certified == 0);
    gt6_owner190_shutdown();
    std::printf("[PASS] test_freerun_two_humans\n");
}

/* Test 3: B-Spec player-owned car (GroveVt + bspec_active == 1) -> protected */
void test_bspec_player_protected()
{
    gt6_owner190_reset_for_test(nullptr, 1024, 16, 16);
    gt6_owner190_set_view_state(3, 1, 0, 0, 0, 0);

    gt6_owner190_sync_entry(3, 0x20200100u, 0x20201000u, 0, 0x20210000u,
                            0x3001u, 0x20220000u, GT6_OWNER_VT_GROVE,
                            0x20230000u, 1, 1, 0, 1);

    const float s_val = 98.0f;
    const uint32_t s_bits = f32_bits(s_val);
    GuestFixture fx = make_fixture(0, 0x21200000u, 0x21201000u, 0x21202000u, 0, s_val, 1.0f, 1.0f, 0.5f);
    spu_context spu = make_spu(2, 249, 0x5BA0);

    gt6_owner190_begin_car_submit(3, 1, 0x3001u, 0x6000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 150.0f, 2.0f, 3, 3);
    gt6_owner190_note_ppu_j(0x30200000u, 0, 2, 3, 0x00C2F970u,
                            fx.j, fx.m, fx.k, fx.e, 3, 3, 300);
    gt6_owner190_end_car_submit();
    gt6_owner190_set_test_geom_proof(0x30200000u, 1, 0.01f);
    gt6_owner190_note_spu_get(2, 249, 0, 0x4A54, 0x1000u, 0x30200000u, 96, fx.j);

    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    Gt6Owner190Stats st{};
    gt6_owner190_get_stats(&st);
    CHECK(st.last_matched == 1);
    CHECK(st.last_role == OWNER_ROLE_BSPEC_PLAYER);
    CHECK(st.last_ai_owner_verified == 0);
    CHECK(st.last_quality_certified == 0);
    CHECK(st.last_applied == 0);
    CHECK(std::strcmp(st.last_reject_reason, "bspec_protected") == 0);
    gt6_owner190_shutdown();
    std::printf("[PASS] test_bspec_player_protected\n");
}

/* Test 4: Slot & LS reuse (reusing J EA / LS slot without fresh matching GET, or stale owner_gen) */
void test_slot_and_ls_reuse()
{
    gt6_owner190_reset_for_test(nullptr, 1024, 16, 16);
    gt6_owner190_set_view_state(4, 1, 0, 0, 0, 0);
    gt6_owner190_sync_entry(4, 0x20300100u, 0x20301000u, 0, 0x20310000u,
                            0x4001u, 0x20320000u, GT6_OWNER_VT_GROVE,
                            0x20330000u, 1, 0, 0, 1);

    const float s_val = 98.0f;
    const uint32_t s_bits = f32_bits(s_val);
    GuestFixture fx = make_fixture(0, 0x21300000u, 0x21301000u, 0x21302000u, 0, s_val, 1.0f, 1.0f, 0.5f);
    spu_context spu = make_spu(0, 249, 0x5BA0);

    // 4a: Produce J1 at j_ea, GET it into 0x1000, then rewrite SAME j_ea (j_gen bumps) WITHOUT fresh GET!
    gt6_owner190_begin_car_submit(4, 1, 0x4001u, 0x7000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 120.0f, 2.0f, 4, 4);
    gt6_owner190_note_ppu_j(0x30300000u, 0, 1, 1, 0x00C2F970u,
                            fx.j, fx.m, fx.k, fx.e, 4, 4, 400);
    gt6_owner190_end_car_submit();
    gt6_owner190_set_test_geom_proof(0x30300000u, 1, 0.01f);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1000u, 0x30300000u, 96, fx.j);

    // Rewrite same j_ea in new submit_seq -> bumps j_gen, invalidating earlier GET in LS!
    gt6_owner190_begin_car_submit(4, 1, 0x4001u, 0x7000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 120.0f, 2.0f, 4, 4);
    gt6_owner190_note_ppu_j(0x30300000u, 0, 1, 1, 0x00C2F970u,
                            fx.j, fx.m, fx.k, fx.e, 4, 4, 401);
    gt6_owner190_end_car_submit();

    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    Gt6Owner190Stats st{};
    gt6_owner190_get_stats(&st);
    CHECK(st.last_matched == 0);
    CHECK(st.last_quality_certified == 0);
    CHECK(st.unmatched == 1);

    // 4b: Fresh GET now succeeds, then overwrite LS 0x1000 with unrelated 32B DMA GET -> rejected!
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1000u, 0x30300000u, 96, fx.j);
    uint8_t other[32]{};
    gt6_owner190_note_spu_get(0, 249, 0, 0x4CE4, 0x1000u, 0x39990000u, 32, other);
    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st);
    CHECK(st.last_matched == 0);
    CHECK(st.last_quality_certified == 0);
    CHECK(st.unmatched == 2);

    // 4c: Stale owner_gen (car despawns / alive=0 after submit) -> rejected!
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1000u, 0x30300000u, 96, fx.j);
    gt6_owner190_sync_entry(4, 0x20300100u, 0x20301000u, 0, 0x20310000u,
                            0x4001u, 0x20320000u, GT6_OWNER_VT_GROVE,
                            0x20330000u, 1, 0, 0, 0 /* alive=0 */);
    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st);
    CHECK(st.last_ai_owner_verified == 0);
    CHECK(st.last_quality_certified == 0);

    gt6_owner190_shutdown();
    std::printf("[PASS] test_slot_and_ls_reuse\n");
}

/* Test 5: Camera swap, focus target switch, mirror / 0x1703 shadow / env passes, replay mode */
void test_camera_passes_focus_replay()
{
    gt6_owner190_reset_for_test(nullptr, 1024, 16, 16);
    gt6_owner190_set_view_state(5, 10, 0, 0, 0, 0);
    gt6_owner190_sync_entry(5, 0x20400100u, 0x20401000u, 0, 0x20410000u,
                            0x5001u, 0x20420000u, GT6_OWNER_VT_GROVE,
                            0x20430000u, 1, 0, 0, 1);

    const float s_val = 98.0f;
    const uint32_t s_bits = f32_bits(s_val);
    GuestFixture fx = make_fixture(0, 0x21400000u, 0x21401000u, 0x21402000u, 0, s_val, 1.0f, 1.0f, 0.5f);
    spu_context spu = make_spu(0, 249, 0x5BA0);

    auto run_case = [&](uint32_t submit_view_gen, uint32_t live_view_gen,
                        uint32_t pass_kind, uint32_t focus_flag,
                        uint32_t focused_inst, uint32_t is_replay,
                        uint32_t j_ea) {
        gt6_owner190_set_view_state(5, submit_view_gen, focused_inst, is_replay, 0, 0);
        gt6_owner190_begin_car_submit(5, submit_view_gen, 0x5001u, 0x8000u, 0, pass_kind,
                                      focus_flag, is_replay, 0, 0,
                                      1920.0f, 1080.0f, 1.0f, 1.0f,
                                      0, 0.0f, 0.0f, 120.0f, 2.0f, 5, 5);
        gt6_owner190_note_ppu_j(j_ea, 0, 1, 1, 0x00C2F970u,
                                fx.j, fx.m, fx.k, fx.e, 5, 5, 500);
        gt6_owner190_end_car_submit();
        gt6_owner190_set_test_geom_proof(j_ea, 1, 0.01f);
        gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1000u, j_ea, 96, fx.j);
        if (live_view_gen != submit_view_gen)
            gt6_owner190_set_view_state(5, live_view_gen, focused_inst, is_replay, 0, 0);
        CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
        Gt6Owner190Stats st{};
        gt6_owner190_get_stats(&st);
        CHECK(st.last_live_unfocused == 0);
        CHECK(st.last_quality_certified == 0);
        CHECK(st.last_applied == 0);
    };

    run_case(10, 11, GT6_PASS_MAIN, 0, 0, 0, 0x30400000u);        // camera swap mid-flight
    run_case(11, 11, GT6_PASS_MAIN, 1, 0, 0, 0x30400100u);        // focus_flag = 1
    run_case(11, 11, GT6_PASS_MAIN, 0, 0x5001u, 0, 0x30400200u);  // focused_render_instance_id
    run_case(11, 11, GT6_PASS_MIRROR, 0, 0, 0, 0x30400300u);      // mirror pass
    run_case(11, 11, 0x1703u, 0, 0, 0, 0x30400400u);              // 0x1703 shadow/alt pass
    run_case(11, 11, GT6_PASS_ENV, 0, 0, 0, 0x30400500u);         // env pass
    run_case(11, 11, GT6_PASS_MAIN, 0, 0, 1, 0x30400600u);        // replay mode

    Gt6Owner190Stats st{};
    gt6_owner190_get_stats(&st);
    CHECK(st.quality_certified == 0);
    CHECK(st.applied == 0);
    gt6_owner190_shutdown();
    std::printf("[PASS] test_camera_passes_focus_replay\n");
}

/* Test 6: Next-link chain (4A54 first + 4C48 next) & BOTH producers (ppu_direct + spu_img236 96B & 144B) */
void test_both_producers_and_next_links()
{
    gt6_owner190_reset_for_test(nullptr, 1024, 32, 8);
    gt6_owner190_set_view_state(6, 1, 0, 0, 0, 0);
    gt6_owner190_sync_entry(6, 0x20500100u, 0x20501000u, 0, 0x20510000u,
                            0x6001u, 0x20520000u, GT6_OWNER_VT_GROVE,
                            0x20530000u, 1, 0, 0, 1);

    const float s_val = 98.0f;
    const uint32_t s_bits = f32_bits(s_val);
    GuestFixture fx1 = make_fixture(0x30500100u, 0x21500000u, 0x21501000u, 0x21502000u, 0, s_val, 1.0f, 1.0f, 0.5f);
    GuestFixture fx2 = make_fixture(0u,          0x21500000u, 0x21501000u, 0x21502000u, 1, s_val, 1.0f, 1.0f, 0.5f);
    spu_context spu249 = make_spu(0, 249, 0x5BA0);

    // 6a. PPU direct chain: first link at 0x30500000, next link at 0x30500100
    gt6_owner190_begin_car_submit(6, 1, 0x6001u, 0x9000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 120.0f, 2.0f, 6, 6);
    gt6_owner190_note_ppu_j(0x30500000u, 0, 1, 10, 0x00C2F970u,
                            fx1.j, fx1.m, fx1.k, fx1.e, 6, 6, 600);
    gt6_owner190_note_ppu_j(0x30500100u, 0x30500000u, 2, 11, 0x00C2F970u,
                            fx2.j, fx2.m, fx2.k, fx2.e, 6, 6, 601);
    gt6_owner190_end_car_submit();

    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1000u, 0x30500000u, 96, fx1.j);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4C48, 0x1100u, 0x30500100u, 96, fx2.j);
    CHECK(invoke_5ba0(spu249, 0x1000u, fx1.j, s_val) == s_bits);
    Gt6Owner190Stats st{};
    gt6_owner190_get_stats(&st);
    CHECK(st.last_matched == 1 && st.last_ai_owner_verified == 1);
    CHECK(invoke_5ba0(spu249, 0x1100u, fx2.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st);
    CHECK(st.last_matched == 1 && st.last_ai_owner_verified == 1);

    // 6b. SPU img236 path: 144B (48B header + 96B J) at 0x30510000 -> J1 at 0x30510030,
    //     then 96B J2 at 0x30510200 + 4B J+00 link update on 0x30510030!
    gt6_owner190_begin_car_submit(6, 1, 0x6001u, 0x9000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 125.0f, 2.0f, 6, 6);
    gt6_owner190_note_modelset_submit(0x28000100u, 3, 12, 0x008EB400u, fx1.k, 6, 6, 610);
    gt6_owner190_end_car_submit();

    gt6_owner190_note_spu_job_begin(3, 236, 0, 0x10598u, 0x28000100u, 777, 6, 6, 611);
    uint8_t buf144[144]{};
    // First 48B = list header; next 96B = J (originally with next_j_ea = 0, updated via 4B PUT later)
    GuestFixture fx3 = make_fixture(0u, 0x21500000u, 0x21501000u, 0x21502000u, 0, s_val, 1.0f, 1.0f, 0.5f);
    std::memcpy(buf144 + 48, fx3.j, 96);
    gt6_owner190_note_spu_put(3, 236, 0, 0x25350u, 0x2C0u, 0x30510000u, 144, buf144);
    gt6_owner190_note_spu_put(3, 236, 0, 0x25350u, 0x2F0u, 0x30510200u, 96, fx2.j);
    uint8_t next_ptr[4]{};
    write_be32(next_ptr, 0x30510200u);
    gt6_owner190_note_spu_put(3, 236, 0, 0x25350u, 0x2F0u, 0x30510030u, 4, next_ptr);

    // Update J+0x00 on fx3 copy as guest memory would reflect before GET
    write_be32(fx3.j + 0x00, 0x30510200u);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1200u, 0x30510030u, 96, fx3.j);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4C48, 0x1300u, 0x30510200u, 96, fx2.j);

    CHECK(invoke_5ba0(spu249, 0x1200u, fx3.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st);
    CHECK(st.last_matched == 1 && st.last_ai_owner_verified == 1);
    CHECK(invoke_5ba0(spu249, 0x1300u, fx2.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st);
    CHECK(st.last_matched == 1 && st.last_ai_owner_verified == 1);

    CHECK(st.ppu_direct_links == 2);
    CHECK(st.spu_img236_links == 2);
    gt6_owner190_shutdown();
    std::printf("[PASS] test_both_producers_and_next_links\n");
}

/* Test 7: Missing GET, duplicate PUT, and ring buffer saturation */
void test_missing_get_dup_put_and_saturation()
{
    gt6_owner190_reset_for_test(nullptr, 32, 8, 4);
    gt6_owner190_set_view_state(7, 1, 0, 0, 0, 0);
    gt6_owner190_sync_entry(7, 0x20600100u, 0x20601000u, 0, 0x20610000u,
                            0x7001u, 0x20620000u, GT6_OWNER_VT_GROVE,
                            0x20630000u, 1, 0, 0, 1);

    const float s_val = 98.0f;
    const uint32_t s_bits = f32_bits(s_val);
    GuestFixture fx = make_fixture(0, 0x21600000u, 0x21601000u, 0x21602000u, 0, s_val, 1.0f, 1.0f, 0.5f);
    spu_context spu = make_spu(0, 249, 0x5BA0);

    // 7a. Missing GET on LS 0x1800
    CHECK(invoke_5ba0(spu, 0x1800u, fx.j, s_val) == s_bits);
    Gt6Owner190Stats st{};
    gt6_owner190_get_stats(&st);
    CHECK(st.last_matched == 0 && st.unmatched == 1);

    // 7b. Duplicate PUT from img236 in same submit_seq/job_seq
    gt6_owner190_begin_car_submit(7, 1, 0x7001u, 0xA000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 120.0f, 2.0f, 7, 7);
    gt6_owner190_note_modelset_submit(0x28000200u, 1, 1, 0x008EB400u, fx.k, 7, 7, 700);
    gt6_owner190_end_car_submit();
    gt6_owner190_note_spu_job_begin(4, 236, 0, 0x10598u, 0x28000200u, 888, 7, 7, 701);
    gt6_owner190_note_spu_put(4, 236, 0, 0x25350u, 0x2F0u, 0x30600000u, 96, fx.j);
    gt6_owner190_note_spu_put(4, 236, 0, 0x25350u, 0x2F0u, 0x30600000u, 96, fx.j);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1000u, 0x30600000u, 96, fx.j);
    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st);
    CHECK(st.last_matched == 0 && st.ambiguous == 1);
    CHECK(std::strcmp(st.last_reject_reason, "ambiguous") == 0);

    // 7c. Ring buffer saturation: max_links=32, push 98 more -> total attempted=100, dropped>0, zero crash
    gt6_owner190_begin_car_submit(7, 1, 0x7001u, 0xA000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 120.0f, 2.0f, 7, 7);
    gt6_owner190_note_ppu_j(0x30610000u, 0, 1, 1, 0x00C2F970u,
                            fx.j, fx.m, fx.k, fx.e, 7, 7, 710);
    gt6_owner190_end_car_submit();
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1100u, 0x30610000u, 96, fx.j);
    for (int i = 0; i < 98; ++i)
        CHECK(invoke_5ba0(spu, 0x1100u, fx.j, s_val) == s_bits);

    Gt6Owner191WindowStats window{};
    gt6_owner191_take_window_stats(&window);
    CHECK(window.source_s_zero == 0 && window.source_s_nonzero == 100);
    const char* hub = std::getenv("GT6_VEHICLE_HUB_0191");
    if (hub && !std::strcmp(hub, "0")) CHECK(window.project_hits == 0 && window.project_misses == 0);
    else CHECK(window.project_hits == 97 && window.project_misses == 1);
    CHECK(window.thinned == 0);
    CHECK(window.source_s_zero_dist_size_pass == 0 && window.source_s_nonzero_dist_size_pass == 98);
    gt6_owner190_window(2000, 7, 7);
    gt6_owner190_get_stats(&st);
    CHECK(st.attempted == 100);
    CHECK(st.recorded == 32);
    CHECK(st.dropped == 68);
    CHECK(st.overflow == 68);
    CHECK(st.ai_owner_verified == 98);

    GuestFixture fx_zero = make_fixture(0, 0x21600000u, 0x21601000u, 0x21602000u,
                                        0, 0.0f, 1.0f, 1.0f, 0.5f);
    gt6_owner190_begin_car_submit(7, 1, 0x7001u, 0xA000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 120.0f, 2.0f, 8, 8);
    gt6_owner190_note_ppu_j(0x30610100u, 0, 1, 1, 0x00C2F970u,
                            fx_zero.j, fx_zero.m, fx_zero.k, fx_zero.e, 8, 8, 711);
    gt6_owner190_end_car_submit();
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1200u, 0x30610100u, 96, fx_zero.j);
    CHECK(invoke_5ba0(spu, 0x1200u, fx_zero.j, 0.0f) == 0);
    CHECK(invoke_5ba0(spu, 0x1800u, fx_zero.j, 0.0f) == 0);
    gt6_owner191_take_window_stats(&window);
    CHECK(window.source_s_zero == 2 && window.source_s_nonzero == 0);
    CHECK(window.source_s_zero_dist_size_pass == 1 && window.source_s_nonzero_dist_size_pass == 0);
    gt6_owner191_take_window_stats(&window);
    CHECK(window.source_s_zero == 0 && window.source_s_zero_dist_size_pass == 0);
    gt6_owner190_shutdown();
    std::printf("[PASS] test_missing_get_dup_put_and_saturation\n");
}

/* Test 8 & 9: Known positive AI WITH and WITHOUT verified geom proof in Mode 2 */
void test_positive_ai_with_and_without_geom_proof(const char* out_dir)
{
    gt6_owner190_reset_for_test(out_dir, 4096, 64, 1);
    gt6_owner190_set_view_state(8, 1, 0, 0, 0, 0);
    gt6_owner190_sync_entry(8, 0x20700100u, 0x20701000u, 0, 0x20710000u,
                            0x8001u, 0x20720000u, GT6_OWNER_VT_GROVE,
                            0x20730000u, 1, 0, 0, 1);

    const float s_val = 98.0f;
    const uint32_t s_bits = f32_bits(s_val);
    GuestFixture fx = make_fixture(0, 0x21700000u, 0x21701000u, 0x21702000u, 0, s_val, 1.0f, 1.0f, 0.5f);
    spu_context spu = make_spu(0, 249, 0x5BA0);

    // 9. Known positive AI WITHOUT verified geom proof -> unverified_geom_error_or_edges
    gt6_owner190_begin_car_submit(8, 1, 0x8001u, 0xB000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 120.0f, 2.0f, 8, 8);
    gt6_owner190_note_ppu_j(0x30700000u, 0, 1, 1, 0x00C2F970u,
                            fx.j, fx.m, fx.k, fx.e, 8, 8, 800);
    gt6_owner190_end_car_submit();
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1000u, 0x30700000u, 96, fx.j);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4E04, 0x21660u, 0x21700000u, 80, fx.k);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4CA4, 0x11C0u, 0x21701000u, 48, fx.m);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4EA4, 0x1200u, 0x21702000u, 8, fx.e);

    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    Gt6Owner190Stats st_no_proof{};
    gt6_owner190_get_stats(&st_no_proof);
    CHECK(st_no_proof.last_matched == 1);
    CHECK(st_no_proof.last_ai_owner_verified == 1);
    CHECK(st_no_proof.last_dist_size_pass == 1);
    CHECK(st_no_proof.last_quality_certified == 0);
    CHECK(st_no_proof.last_applied == 0);
    CHECK(std::strcmp(st_no_proof.last_reject_reason, "unverified_geom_error_or_edges") == 0);

    // Mutating just the K bytes, without changing submit or mapping, must invalidate.
    write_be_f32(fx.k + 0x40, 4.0f);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4E04, 0x21660u, 0x21700000u, 80, fx.k);
    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st_no_proof);
    CHECK(!st_no_proof.last_dist_size_pass && !st_no_proof.last_quality_certified);
    write_be_f32(fx.k + 0x40, 1.0f);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4E04, 0x21660u, 0x21700000u, 80, fx.k);
    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st_no_proof);
    CHECK(st_no_proof.last_dist_size_pass && !st_no_proof.last_quality_certified);

    // 8. Attach verified geom proof (unchanged_edges=1, error_m=0.015f) in Mode 2 -> certified=1, applied=0, r16 unchanged!
    gt6_owner190_set_test_geom_proof(0x30700000u, 1, 0.015f);
    // Attach optional offline replay data for sample output verification
    static const float ctrl16[16 * 3] = {
        0,0,0, 1,0,0, 2,0,0, 3,0,0,
        0,1,0, 1,1,0.02f, 2,1,0.02f, 3,1,0,
        0,2,0, 1,2,0.02f, 2,2,0.02f, 3,2,0,
        0,3,0, 1,3,0, 2,3,0, 3,3,0
    };
    Gt6Owner190SampleReplay replay{};
    replay.num_control_points = 16;
    replay.control_points_xyz = ctrl16;
    replay.original_bin = 7;
    replay.output_capacity = 64;
    replay.patch_type = "bicubic_bezier";
    replay.unchanged_edges = 1;
    replay.shared_subdiv_consistent = 1;
    replay.subdiv_full = 5;
    replay.subdiv_scaled = 5;
    gt6_owner190_attach_sample_replay(0x30700000u, &replay);

    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    for (int lane = 0; lane < 4; ++lane)
        CHECK(spu.gpr[16]._u32[lane] == s_bits);

    Gt6Owner190Stats st_proof{};
    gt6_owner190_get_stats(&st_proof);
    CHECK(st_proof.last_matched == 1);
    CHECK(st_proof.last_ai_owner_verified == 1);
    CHECK(st_proof.last_dist_size_pass == 1);
    CHECK(st_proof.last_quality_certified == 1);
    CHECK(st_proof.last_applied == 0);
    CHECK(st_proof.applied == 0);

    // Threshold rejection checks: unchanged_edges=0, error_m=0.05 (err_px > 0.25), depth=81m (z=79m < 80m)
    gt6_owner190_set_test_geom_proof(0x30700000u, 0, 0.015f);
    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st_proof);
    CHECK(st_proof.last_quality_certified == 0);

    gt6_owner190_set_test_geom_proof(0x30700000u, 1, 0.05f);
    CHECK(invoke_5ba0(spu, 0x1000u, fx.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st_proof);
    CHECK(st_proof.last_quality_certified == 0);

    gt6_owner190_begin_car_submit(8, 1, 0x8001u, 0xB000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 81.0f, 2.0f, 8, 9);
    gt6_owner190_note_ppu_j(0x30700100u, 0, 1, 1, 0x00C2F970u,
                            fx.j, fx.m, fx.k, fx.e, 8, 9, 801);
    gt6_owner190_end_car_submit();
    gt6_owner190_set_test_geom_proof(0x30700100u, 1, 0.005f);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1200u, 0x30700100u, 96, fx.j);
    CHECK(invoke_5ba0(spu, 0x1200u, fx.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st_proof);
    CHECK(st_proof.last_dist_size_pass == 0);
    CHECK(st_proof.last_quality_certified == 0);
    CHECK(std::strcmp(st_proof.last_reject_reason, "dist_lt_80m") == 0);

    // Distance >= 80m (z = 97m), but diameter > 48px (radius = 3.0m -> ~59px) -> diam_gt_48px
    gt6_owner190_begin_car_submit(8, 1, 0x8001u, 0xB000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 100.0f, 3.0f, 8, 9);
    gt6_owner190_note_ppu_j(0x30700200u, 0, 1, 1, 0x00C2F970u,
                            fx.j, fx.m, fx.k, fx.e, 8, 9, 802);
    gt6_owner190_end_car_submit();
    gt6_owner190_set_test_geom_proof(0x30700200u, 1, 0.005f);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1300u, 0x30700200u, 96, fx.j);
    CHECK(invoke_5ba0(spu, 0x1300u, fx.j, s_val) == s_bits);
    gt6_owner190_get_stats(&st_proof);
    CHECK(st_proof.last_dist_size_pass == 0);
    CHECK(st_proof.last_quality_certified == 0);
    CHECK(std::strcmp(st_proof.last_reject_reason, "diam_gt_48px") == 0);

    const auto check_missing_input = [&](uint32_t j_ea, float vw, float vh, float x,
                                         float radius, const char* expected_reason) {
        gt6_owner190_begin_car_submit(8, 1, 0x8001u, 0xB000u, 0, GT6_PASS_MAIN,
                                      0, 0, 0, 0, vw, vh, 1.0f, 1.0f,
                                      0, x, 0.0f, 120.0f, radius, 8, 9);
        gt6_owner190_note_ppu_j(j_ea, 0, 1, 1, 0x00C2F970u,
                                fx.j, fx.m, fx.k, fx.e, 8, 9, 803);
        gt6_owner190_end_car_submit();
        gt6_owner190_set_test_geom_proof(j_ea, 1, 0.005f);
        gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1400u, j_ea, 96, fx.j);
        CHECK(invoke_5ba0(spu, 0x1400u, fx.j, s_val) == s_bits);
        gt6_owner190_get_stats(&st_proof);
        CHECK(st_proof.last_ai_owner_verified == 1);
        CHECK(st_proof.last_dist_size_pass == 0 && st_proof.last_quality_certified == 0);
        CHECK(std::strcmp(st_proof.last_reject_reason, expected_reason) == 0);
    };
    const float missing = std::numeric_limits<float>::quiet_NaN();
    check_missing_input(0x30700300u, 1920.0f, 1080.0f, missing, 2.0f, "missing_sphere");
    check_missing_input(0x30700400u, 1920.0f, 1080.0f, 0.0f, missing, "missing_sphere");
    check_missing_input(0x30700500u, 0.0f, 1080.0f, 0.0f, 2.0f, "unverified_perspective");
    check_missing_input(0x30700600u, 1920.0f, 0.0f, 0.0f, 2.0f, "unverified_perspective");

    gt6_owner190_note_pre_provider_reject(GT6_PRE_REJECT_R16_J3C_MISMATCH);
    gt6_owner190_get_stats(&st_proof);
    CHECK(st_proof.pre_provider_rejected == 1);

    gt6_owner190_window(3000, 9, 8);
    gt6_owner190_shutdown();
    std::printf("[PASS] test_positive_ai_with_and_without_geom_proof\n");
}

/* Test 10: Zero guest memory mutation verified by SHA-256 + memcmp before & after */
void test_zero_guest_memory_mutation()
{
    gt6_owner190_reset_for_test(nullptr, 1024, 16, 16);
    gt6_owner190_set_view_state(9, 1, 0, 0, 0, 0);
    gt6_owner190_sync_entry(9, 0x20800100u, 0x20801000u, 0, 0x20810000u,
                            0x9001u, 0x20820000u, GT6_OWNER_VT_GROVE,
                            0x20830000u, 1, 0, 0, 1);

    const float s_val = 98.0f;
    GuestFixture fx = make_fixture(0, 0x21800000u, 0x21801000u, 0x21802000u, 0, s_val, 1.0f, 1.0f, 0.5f);
    std::vector<uint8_t> guest_mem(4096, 0xA5u);
    std::memcpy(guest_mem.data() + 0x000, fx.j, 96);
    std::memcpy(guest_mem.data() + 0x100, fx.m, 48);
    std::memcpy(guest_mem.data() + 0x200, fx.k, 80);
    std::memcpy(guest_mem.data() + 0x300, fx.e, 8);
    const std::vector<uint8_t> guest_before = guest_mem;
    const auto hash_before = sha256_bytes(guest_mem.data(), guest_mem.size());

    spu_context spu = make_spu(0, 249, 0x5BA0);
    std::memcpy(spu.ls + 0x1000u, guest_mem.data() + 0x000, 96);
    std::vector<uint8_t> ls_before(spu.ls, spu.ls + SPU_LS_SIZE);
    const auto ls_hash_before = sha256_bytes(ls_before.data(), ls_before.size());

    gt6_owner190_begin_car_submit(9, 1, 0x9001u, 0xC000u, 0, GT6_PASS_MAIN,
                                  0, 0, 0, 0, 1920.0f, 1080.0f, 1.0f, 1.0f,
                                  0, 0.0f, 0.0f, 130.0f, 2.0f, 9, 9);
    gt6_owner190_note_ppu_j(0x30800000u, 0, 1, 1, 0x00C2F970u,
                            guest_mem.data() + 0x000,
                            guest_mem.data() + 0x100,
                            guest_mem.data() + 0x200,
                            guest_mem.data() + 0x300, 9, 9, 900);
    gt6_owner190_end_car_submit();
    gt6_owner190_set_test_geom_proof(0x30800000u, 1, 0.01f);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4A54, 0x1000u, 0x30800000u, 96, spu.ls + 0x1000u);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4E04, 0x21660u, 0x21800000u, 80, guest_mem.data() + 0x200);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4CA4, 0x11C0u, 0x21801000u, 48, guest_mem.data() + 0x100);
    gt6_owner190_note_spu_get(0, 249, 0, 0x4EA4, 0x1200u, 0x21802000u, 8, guest_mem.data() + 0x300);

    invoke_5ba0(spu, 0x1000u, spu.ls + 0x1000u, s_val);
    gt6_owner190_window(4000, 9, 9);
    gt6_owner190_shutdown();

    const auto hash_after = sha256_bytes(guest_mem.data(), guest_mem.size());
    const auto ls_hash_after = sha256_bytes(spu.ls, SPU_LS_SIZE);
    CHECK(hash_before == hash_after);
    CHECK(std::memcmp(guest_before.data(), guest_mem.data(), guest_mem.size()) == 0);
    CHECK(ls_hash_before == ls_hash_after);
    CHECK(std::memcmp(ls_before.data(), spu.ls, SPU_LS_SIZE) == 0);
    std::printf("[PASS] test_zero_guest_memory_mutation\n");
}

} // namespace

int main(int argc, char** argv)
{
    _putenv_s("GT6_ADAPTIVE_LOD_0190", "2");
    _putenv_s("GT6_OWNER_WINDOW_0191", "1");
    CHECK(gt6_lod_0190_mode() == GT6_LOD_0190_SHADOW);
    gt6_lod_0190_observe_scene_divisor(1, 1);

    const char* out_dir = (argc >= 2 && argv[1][0]) ? argv[1] : nullptr;
    test_same_model_two_cars(out_dir);
    test_freerun_two_humans();
    test_bspec_player_protected();
    test_slot_and_ls_reuse();
    test_camera_passes_focus_replay();
    test_both_producers_and_next_links();
    test_missing_get_dup_put_and_saturation();
    test_positive_ai_with_and_without_geom_proof(out_dir);
    test_zero_guest_memory_mutation();

    if (out_dir && out_dir[0])
        _putenv_s("GT6_OWNER_TRACE_0190_DIR", out_dir);
    else
        _putenv_s("GT6_OWNER_TRACE_0190_DIR", "");
    CHECK(gt6_owner190_init() == 1);
    Gt6Owner190Stats init_st{};
    gt6_owner190_get_stats(&init_st);
    CHECK(init_st.provider_registered == 1);
    // Unmatched requests still contribute to the full-window counts.
    GuestFixture fx = make_fixture(0, 0x21700000u, 0x21701000u, 0x21702000u, 0, 98.0f, 1.0f, 1.0f, 0.5f);
    spu_context spu = make_spu(0, 249, 0x5BA0);
    for (unsigned i=0; i<1024; ++i)
        CHECK(invoke_5ba0(spu, 0x1000u, fx.j, 98.0f) == f32_bits(98.0f));
    Gt6Owner191WindowStats full{};
    gt6_owner191_take_window_stats(&full);
    CHECK(full.source_s_nonzero == 1024 && full.thinned == 992);
    gt6_owner190_window(4000, 1, 1);
    gt6_owner190_get_stats(&init_st);
    CHECK(init_st.attempted == 1024 && init_st.recorded == 32 && !init_st.dropped);
    std::puts("OWNER191 K_MUTATIONS=2 STRIDE=32 ATTEMPTED=1024 RECORDED=32 THINNED=992");
    gt6_owner190_shutdown();

    std::printf("ALL_OWNER_0190_TESTS_PASSED=9/9 (10/10 criteria)\n");
    return 0;
}
