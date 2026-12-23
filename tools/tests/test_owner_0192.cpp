/* Use the producer, GET hook, real provider, and bounded sample ring in one TU. */
#include "../../src/gt6_owner_trace_0190.cpp"
#define main owner190_suite
#include "test_owner_0190.cpp"
#undef main

static void sample192(unsigned kind)
{
    constexpr uint32_t K = 0x21000000u, M = 0x21001000u, E = 0x21002000u;
    constexpr uint32_t J = 0x30001000u, L = 0x13e0u;
    const uint16_t idx = static_cast<uint16_t>(kind & 1u);
    auto f = make_fixture(0, K, M, kind == 11 ? 0xfffffff8u : E, idx, 98.f, 1.f, 1.f, 0.5f);
    write_be32(f.j + 12, 0x100cu);
    gt6_owner190_begin_car_submit(1, 1, 0x1001u, 0x4242u, 0, GT6_PASS_MAIN,
                                 0, 0, 0, 0, 1920.f, 1080.f, 1.f, 1.f,
                                 0, 0.f, 0.f, 120.f, 2.f, 1, 1);
    gt6_owner190_note_ppu_j(J, 0, 7, 11, 0x00c2f970u, f.j, nullptr, f.k, nullptr, 1, 1, 100);
    gt6_owner190_end_car_submit();
    auto ctx = make_spu(1, 249, 0x5ba0);
    ctx.ls = ctx.ls_store;
    uint8_t row[16]{};
    for (unsigned n = 0; n < 16; ++n) row[n] = uint8_t(0x80 + n);
    auto note = [&](uint32_t ls, uint32_t ea, uint32_t size, const uint8_t* bytes, uint32_t ov = 0) {
        std::memcpy(ctx.ls + ls, bytes, size);
        gt6_owner190_note_spu_get(1, 249, ov, ctx.pc, ls, ea, size, ctx.ls + ls);
    };
    gt6_owner191_job_scope(1, 249, 0, 249, 1);
    note(L, J, 96, f.j);
    LsGetSlot key{};
    CHECK(lookup_ls_get(1, L, key) && !lookup_ls_get(65, L, key));
    note(0x2000, M, 48, f.m);
    if (kind == 2) note(0x3000, E, 8, row);
    else note(0x3000, E + (kind == 3 ? 16u : 0u), 16, row, kind == 4 ? 1u : 0u);
    if (kind == 5) ctx.ls[0x3008] ^= 1;
    if (kind == 6) note(0x3010, E, 16, row);
    if (kind == 7) note(0x300f, E + 80, 1, row);
    if (kind == 8) ctx.ls[0x2000] ^= 1;
    if (kind == 9) note(L + 95, E, 1, row);
    if (kind == 10) note(L + 80, J + 128, 96, f.j);
    if (kind == 12) pending192.get++;
    if (kind == 13) pending192.run++;
    if (kind == 14) pending192.gen++;
    if (kind == 15) pending192.e_seq = pending192.m_seq;
    if (kind == 16) note(0x3000, E, 16, row);
    if (kind == 17) gt6_owner191_job_scope(1, 249, 0, 249, 0);
    const bool invalid = kind == 9 || kind == 10;
    CHECK(lookup_ls_get(1, L, key) != invalid);
    gt6_owner192_stage(&ctx, 2);
    CHECK(invoke_5ba0(ctx, L, f.j, 98.f) == f32_bits(98.f));
    OwnerSampleRecord sample{};
    CHECK(g_sample_ring.pop(sample));
    CHECK(bool(sample.link.matched) != invalid);
    CHECK(bool(sample.has_e) == (kind < 3));
    if (kind < 3) {
        CHECK(sample.e_ea == E + 8u * idx && !std::memcmp(row + 8u * idx, sample.e_bytes, 8));
        CHECK(gcm_tls192.address == 0x100c && gcm_tls192.dma == key.dma_seq);
        for (uint32_t phase = 4; phase < 8; ++phase) gt6_owner192_stage(&ctx, phase);
        CHECK(gcm_tls192.tick[7] >= gcm_tls192.tick[4] && gcm_tls192.tick[4] > 0);
        for (unsigned i = 0; i < 960; ++i) ctx.ls[0x30000u + i] = uint8_t(13u * i);
        ctx.gpr[26]._u32[0] = 0x30000;
        ctx.gpr[30]._u32[0] = 32;
        ctx.gpr[100]._u32[0] = 4;
        gt6_owner192_eval(&ctx, 1);
        ctx.gpr[26]._u32[0] = 0; // consumed by the lift; the pre-call address is authoritative
        ctx.gpr[30]._u32[0] = 0;
        if (kind == 1) ctx.gpr[100]._u32[0] = 8;
        if (kind == 2) ctx.ls[L + 91] ^= 1;
        gt6_owner192_eval(&ctx, 0);
        Eval192 result{};
        CHECK(eval_ring192.pop(result) == (kind == 0));
        if (!kind) CHECK(!std::memcmp(result.result, ctx.ls + 0x30000, 960));
        gt6_owner192_eval(&ctx, 0);
        CHECK(!eval_ring192.pop(result));
    }
    gt6_owner191_job_scope(1, 249, 0, 249, 0);
    CHECK(!gcm_tls192.address && !pending192.run);
}

int main()
{
    _putenv_s("GT6_ADAPTIVE_LOD_0190", "2");
    _putenv_s("GT6_OWNER_WINDOW_0191", "1");
    _putenv_s("GT6_R26_TRACE_0192", "1");
    CHECK(gt6_lod_0190_mode() == GT6_LOD_0190_SHADOW);
    gt6_lod_0190_observe_scene_divisor(1, 1);
    gt6_owner190_reset_for_test(nullptr, 1024, 64, 1);
    gt6_owner190_set_view_state(1, 1, 0x1001u, 0, 0, 0);
    gcm_trace192 = 1;
    for (unsigned k = 0; k < 18; ++k) sample192(k);
    uint8_t a[80]{}, b[80]{};
    for (unsigned n = 0; n < 80; ++n) {
        b[n] = 1;
        CHECK(same_projection192(a, b, true) == (n >= 76 || (n < 64 && (n & 12u) == 8)));
        CHECK(same_projection192(a, b, false) == (n < 64 || n >= 76));
        b[n] = 0;
    }
    gt6_owner190_shutdown();
    puts("OWNER192 E_CASES=18 VALID=3 FALSE_ACCEPTS=0 OVERLAP=2 PROJECTION_BYTE_MUTATIONS=160 R26_VALID=1 R26_FALSE=0 LOD_APPLIED=0");
    return 0;
}
