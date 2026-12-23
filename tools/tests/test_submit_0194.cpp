/* Exercise the actual PPU -> entry table -> J -> GET -> owner provider.
 * Standalone fixture, no guest image, database, or game process. */
#include "gt6_owner_trace_0190.cpp"
#define main owner190_suite
#include "test_owner_0190.cpp"
#undef main

struct ppu_context { uint64_t gpr[32]; };
static uint8_t* vm_base;
static uint32_t vm_read32(uint32_t ea) { return read_be32(vm_base + ea); }
static uint32_t vm_read16(uint32_t ea) { return read_be16(vm_base + ea); }
static uint32_t vm_read8(uint32_t ea) { return vm_base[ea]; }
extern "C" uint32_t cellGcm_flip_request_count() { return 7u; }
extern "C" uint32_t rsx_live_draw_get_frames() { return 7u; }
extern "C" int gt6_scene_interval_game() { return 0; }
#include "gt6_ppu_hooks_0190.h"

int main()
{
    _putenv_s("GT6_ADAPTIVE_LOD_0190", "2");
    gt6_lod_0190_observe_scene_divisor(1, 1);
    gt6_owner190_reset_for_test(nullptr, 512, 64, 1);
    gt6_owner190_set_view_state(1, 1, 0, 0, 0, 0);
    vm_base = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x1800000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(vm_base);
    constexpr uint32_t wrap = 0x10000, im = 0x20000, handle = 0x30000;
    constexpr uint32_t primary = 0x40000, alt = 0x50000, j = 0x60000;
    const auto set = [](uint32_t address, uint32_t value) { write_be32(vm_base + address, value); };
    set(wrap + 4, im);
    set(im + 0x48, handle);
    set(handle + 8, primary);
    set(im + 0x1b6c, 4);
    set(primary + 0x68, 0x80000);
    set(primary + 0xd0, 0x4242);
    set(0x017e5e28, 1920);
    set(0x017e5e2c, 1080);
    gt6_owner190_sync_entry(1, 0x20000200u, 0x20002000u, 4, 0x20011000u,
                            0, 0x20021000u, GT6_OWNER_VT_GROVE, 0x20031000u, 1, 0, 0, 1);
    auto f = make_fixture(0, 0x21000000, 0x21001000, 0x21002000, 0, 98.f, 1.f, 1.f, .5f);
    bool primary_ok;
    {
        Gt6CarSubmitGuard190 g(wrap, 0x90000, 1);
        primary_ok = g.active && t_submit.render_instance_id == im && t_submit.role == OWNER_ROLE_AI &&
                     t_submit.owner_id && t_submit.modelset_id == 0x4242;
        gt6_owner190_note_ppu_j(j, 0, 7, 11, 0xc2f970, f.j, nullptr, f.k, nullptr, 7, 7, 100);
    }
    auto ctx = make_spu(1, 249, 0x5ba0);
    ctx.ls = ctx.ls_store;
    std::memcpy(ctx.ls + 0x1000, f.j, 96);
    gt6_owner190_note_spu_get(1, 249, 0, ctx.pc, 0x1000, j, 96, ctx.ls + 0x1000);
    CHECK(invoke_5ba0(ctx, 0x1000, f.j, 98.f) == f32_bits(98.f));
    const bool ai = g_ai_owner_verified.load() == 1;
    CHECK(!g_applied.load() && !g_quality_certified.load());
    vm_base[wrap + 8] = 1;
    bool rejected;
    {
        Gt6CarSubmitGuard190 g(wrap, 0x90000, 1);
        rejected = !t_submit.owner_id && !t_submit.render_instance_id && t_submit.focus_flag;
    }
    set(im + 0x74, alt);
    set(alt + 0x68, 0xa0000);
    bool alternate_ok;
    {
        Gt6CarSubmitGuard190 g(wrap, 0x90000, 1);
        alternate_ok = t_submit.owner_id && t_submit.render_instance_id == im && !t_submit.modelset_id;
    }
    unsigned recovered = 0, false_accept = 0;
    for (unsigned n = 0; n < 256; ++n) {
        vm_base[wrap+8] = static_cast<uint8_t>(n);
        Gt6CarSubmitGuard190 g(wrap, 0x90000, 1);
        if (t_submit.owner_id && t_submit.modelset_id == (n ? 0u : 0x4242u)) ++recovered;
        if (t_submit.pass_kind == GT6_PASS_MAIN || std::isfinite(t_submit.sphere_radius_m)) ++false_accept;
    }
    vm_base[wrap+8] = 0;
    set(0x017e5e28, 0);
    bool protected_id;
    {
        Gt6CarSubmitGuard190 g(wrap, 0x90000, 1);
        protected_id = t_submit.owner_id && t_submit.render_instance_id == im && t_submit.focus_flag &&
            t_submit.pass_kind == GT6_PASS_OTHER && !t_submit.viewport_w && !t_submit.modelset_id;
    }
    set(0x017e5e28, 1920);
    unsigned nested = 0;
    {
        Gt6CarSubmitGuard190 g(wrap, 0x90000, 1);
        const auto before = t_submit.submit_seq;
        { Gt6CarSubmitGuard190 inner(0u, 0, 1); CHECK(!t_submit.owner_id); }
        nested = t_submit.active && t_submit.submit_seq == before && t_submit.render_instance_id == im;
    }
    CHECK(!t_submit.active);
    if (gt6_owner_select194_on()) {
        // Two live entries now claim slot 4. The previous render binding
        // must not be inherited by a new submission through that slot.
        gt6_owner190_sync_entry(1, 0x20000300u, 0x20003000u, 4, 0x20013000u,
                                0, 0x20023000u, GT6_OWNER_VT_HUMAN, 0x20031000u, 0, 0, 1, 1);
        Gt6CarSubmitGuard190 uncertain(wrap, 0x90000, 1);
        CHECK(!t_submit.owner_id && !t_submit.render_instance_id && t_submit.focus_flag);
        puts("SUBMIT194 AMBIGUOUS_REUSE=0");
    }
    const bool ok = primary_ok && ai && rejected && alternate_ok && recovered == 256 && !false_accept && protected_id && nested;
    printf("SUBMIT194 PRIMARY=%d AI_LINK=%d INVALID_ALT_REJECTED=%d ALTERNATE=%d SELECTORS=%u/256 FALSE_LOD=%u ID_ONLY=%d NESTED=%u\n",
           int(primary_ok), int(ai), int(rejected), int(alternate_ok), recovered, false_accept, int(protected_id), nested);
    gt6_owner190_shutdown();
    CHECK(VirtualFree(vm_base, 0, MEM_RELEASE));
    return ok ? 0 : 3;
}
