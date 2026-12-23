/* Same job as the real J producer and consumer, after the sample budget
 * has been used. No test geometry proof, camera shortcut, or LS mutation. */
#include "gt6_owner_trace_0190.cpp"
#define main old_owner194
#include "test_owner_0190.cpp"
#undef main

static void make_owner194(bool human, bool bspec, uint32_t slot = 1)
{
    gt6_owner190_sync_entry(1, 0x20000200u + slot, 0x20002000u + slot, slot, 0x20011000u,
        0x1001 + slot, 0x20021000u, human ? GT6_OWNER_VT_HUMAN : GT6_OWNER_VT_GROVE,
        0x20031000u, 1, bspec, 0, 1);
}
static void trial194(unsigned kind)
{
    constexpr uint32_t M = 0x21001000, E = 0x21002000, L = 0x13e0;
    const uint32_t J = 0x30001000 + 128u * kind;
    const float s = kind ? 98.f : 0.f;
    const uint32_t slot = kind + 1;
    make_owner194(kind == 2, kind == 3, slot);
    gt6_owner190_set_view_state(1, 1, 0, 0, 0, 0);
    auto f = make_fixture(0, 0x21000000, M, E, 1, s, 1, 1, 0.5f);
    gt6_owner190_begin_car_submit(1, 1, 0x1001 + slot, 0x4242, 17, kind ? GT6_PASS_MAIN : GT6_PASS_OTHER,
        0, 0, 0, 0, 1920, 1080, 1, 1, 0, 0, 0, 120.f, 2, 1, 1);
    gt6_owner190_note_ppu_j(J, 0, 7, 11, 0xc2f970, f.j, nullptr, f.k, nullptr, 1, 1, 100);
    gt6_owner190_end_car_submit();
    auto ctx = make_spu(1, 249, 0x5ba0);
    ctx.ls = ctx.ls_store;
    const auto dma = [&](uint32_t addr, uint32_t ea, uint32_t n, const uint8_t* data) {
        std::memcpy(ctx.ls + addr, data, n);
        gt6_owner190_note_spu_get(1, 249, 0, ctx.pc, addr, ea, n, ctx.ls + addr);
    };
    gt6_owner191_job_scope(1, 249, 0, 249, 1);
    dma(L, J, 96, f.j);
    dma(0x2000, M, 48, f.m);
    dma(0x3000, kind == 4 ? E : E+8, 8, f.e);
    if (kind == 5) dma(0x3010, E+8, 8, f.e);
    if (kind == 6) ++pending192.gen;
    if (kind == 7) ctx.ls[0x2000] ^= 1;
    if (kind == 8) ctx.ls[0x3001] ^= 1;
    CHECK(invoke_5ba0(ctx, L, f.j, s) == f32_bits(s));
    ctx.gpr[26]._u32[0] = 0x30000;
    ctx.gpr[30]._u32[0] = 8;
    ctx.gpr[100]._u32[0] = 12;
    gt6_owner192_eval(&ctx, 1);
    if (kind == 9) ctx.ls[0x3000] ^= 1;
    if (kind == 10) make_owner194(false, true, slot);
    if (kind == 11) gt6_owner190_set_view_state(1, 2, 0, 0, 0, 0);
    if (kind == 12) ctx.ls[L+80] ^= 1;
    if (kind == 13) ++ctx.gpr[100]._u32[0];
    if (kind == 14) ctx.ls[0x2000] ^= 1;
    if (kind == 15) ++ctx.resident_ovl;
    if (kind == 16) make_owner194(true, false, slot);
    ctx.gpr[30]._u32[0] = 0;
    const auto prior = paired194.load();
    gt6_owner192_eval(&ctx, 0);
    const bool valid = pair194 && kind < 2;
    CHECK((paired194.load() - prior) == unsigned(valid));
    if (valid) {
        const auto& v = evaluation192;
        CHECK(v.edge == E+8 && v.index == 1 && v.link.source_s_bits == f32_bits(s));
        CHECK(v.link.ai_owner_verified && !std::memcmp(v.bytes, f.e, sizeof v.bytes));
        CHECK(v.link.dma_seq < v.matrix_dma && v.matrix_dma < v.edge_dma);
        ctx.gpr[30]._u32[0] = 8;
        gt6_owner192_eval(&ctx, 1);
        ctx.gpr[30]._u32[0] = 0;
        gt6_owner192_eval(&ctx, 0);
        CHECK(paired194.load() == prior + 1);
    }
    gt6_owner191_job_scope(1, 249, 0, 249, 0);
}

int main()
{
    _putenv_s("GT6_ADAPTIVE_LOD_0190", "2");
    _putenv_s("GT6_R26_TRACE_0192", "1");
    _putenv_s("GT6_OWNER_WINDOW_0191", "1");
    gt6_lod_0190_observe_scene_divisor(1, 1);
    gt6_owner190_reset_for_test(nullptr, 512, 64, 1);
    g_sampled_queued = g_max_samples;
    generic194 = 8;
    for (unsigned i = 0; i <= 16; ++i) trial194(i);
    // Human -> driver swap -> transient loss of the B-Spec bit. The same
    // player car stays protected, a neighboring AI is still identifiable.
    make_owner194(true, false, 20);
    make_owner194(false, true, 20);
    make_owner194(false, false, 20);
    make_owner194(false, false, 21);
    EntryRecord player{}, opponent{};
    CHECK(lookup_entry_by_render_instance(0x1001+20, player));
    CHECK(lookup_entry_by_render_instance(0x1001+21, opponent));
    CHECK(opponent.role == OWNER_ROLE_AI);
    if (player.role != OWNER_ROLE_BSPEC_PLAYER) {
        std::fprintf(stderr, "TESS194 PLAYER_AFTER_SWAP=UNPROTECTED\n");
        return 4;
    }
    gt6_owner190_sync_entry(2, 0x20000200u + 20u, 0x20002000u + 20u, 20, 0x20011000u,
        0x1001+20, 0x20021000u, GT6_OWNER_VT_GROVE, 0x20031000u, 1, 0, 0, 1);
    EntryRecord next{};
    CHECK(lookup_entry_by_render_instance(0x1001+20, next));
    CHECK(next.role == OWNER_ROLE_AI && next.owner_gen != player.owner_gen);
    puts("TESS194 PLAYER_AFTER_SWAP=PROTECTED OPPONENT=AI NEW_RACE=RESET");
    CHECK(!g_applied.load() && !g_quality_certified.load());
    CHECK(paired194.load() == (pair194 ? 2u : 0u));
    if (pair194) CHECK(eval_count192.load() == 2);
    gt6_owner190_shutdown();
    printf("TESS194 CASES=17 JOINT=%u FALSE_PAIR=0 LOD_CHANGES=0\n", paired194.load());
    return pair194 ? 0 : 3;
}
