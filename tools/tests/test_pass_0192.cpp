// clang++ -std=c++17 -O2 -Wall -Wextra -Werror tools/tests/test_pass_0192.cpp
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <utility>

struct ppu_context { uint64_t gpr[32]; };
static uint8_t base_byte;
static const uint8_t* vm_base = &base_byte;
static std::map<std::pair<uint32_t, uint32_t>, uint32_t> words;
static uint32_t unstable_ea, unstable_size, unstable_value, reads;

static uint32_t read_word(uint32_t ea, uint32_t size)
{
    if (ea == unstable_ea && size == unstable_size && ++reads >= 2u)
        return unstable_value;
    return words.at({ea, size});
}
static uint32_t vm_read8(uint32_t ea) { return read_word(ea, 1); }
static uint32_t vm_read16(uint32_t ea) { return read_word(ea, 2); }
static uint32_t vm_read32(uint32_t ea) { return read_word(ea, 4); }

#include "../../src/gt6_ppu_hooks_0190.h"

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "pass line %d: %s\n", __LINE__, #expr); std::exit(1); } } while (0)
static constexpr uint32_t wrapper = 0x10000, im = 0x20000, handle = 0x30000;
static constexpr uint32_t primary = 0x40000, alternate = 0x50000;
struct Submit { uint32_t im, modelset, pass, focus; float width, height, radius; };
static Submit latest;
static unsigned began, ended, bound;
static int scene;
static uint32_t view_gen, gen_calls;
static bool unstable_gen;
extern "C" uint32_t cellGcm_flip_request_count() { return 0; }
extern "C" uint32_t rsx_live_draw_get_frames() { return 0; }
extern "C" int gt6_scene_interval_game() { return scene; }
extern "C" int gt6_owner190_is_active() { return 1; }
extern "C" uint32_t gt6_owner190_current_race_gen() { return 1; }
extern "C" uint32_t gt6_owner190_current_view_gen() {
    return view_gen + (unstable_gen && ++gen_calls > 1u);
}
extern "C" int gt6_owner190_vm_readable(const uint8_t*, uint32_t ea, uint32_t len) {
    return words.count({ea, len}) != 0;
}
extern "C" void gt6_owner190_bind_render_instance(uint32_t, uint32_t, uint32_t) { ++bound; }
extern "C" int gt6_owner194_bind_unique(uint32_t, uint32_t, uint32_t) { ++bound; return 1; }
extern "C" uint64_t gt6_owner190_begin_car_submit(uint32_t, uint32_t, uint32_t instance,
    uint32_t modelset, uint32_t, uint32_t pass, uint32_t focus, uint32_t, uint32_t,
    uint32_t, float width, float height, float, float, int, float, float, float,
    float radius, uint32_t, uint32_t)
{
    latest = {instance, modelset, pass, focus, width, height, radius};
    return ++began;
}
extern "C" void gt6_owner190_end_car_submit() { ++ended; }

static void seed_fixture()
{
    words = {
        {{wrapper + 4u, 4u}, im}, {{wrapper + 8u, 1u}, 1u},
        {{im + 0x48u, 4u}, handle}, {{handle + 8u, 4u}, primary},
        {{im + 0x74u, 4u}, alternate}, {{primary + 0x68u, 4u}, 0x60000u},
        {{alternate + 0x68u, 4u}, 0x70000u}, {{primary + 0xD0u, 4u}, 12u},
        {{im + 0x1900u, 1u}, 0u}, {{im + 0x1900u, 4u}, 0u},
        {{im + 0x1B6Cu, 4u}, 4u}, {{0x017E62A0u, 4u}, 2u},
        {{0x017E5F60u, 4u}, 80u}, {{0x017E5F64u, 4u}, 20u},
        {{0x017E5F68u, 4u}, 520u}, {{0x017E5F6Cu, 4u}, 180u},
        {{0x01710830u, 2u}, 0x1700u}, {{0x01710824u, 2u}, 0u},
        {{0x017E7A14u, 4u}, 1920u}, {{0x017E7A18u, 4u}, 1080u}
    };
    unstable_ea = unstable_size = unstable_value = reads = 0;
    began = ended = bound = gen_calls = 0;
    scene = 0;
    view_gen = 2;
    unstable_gen = false;
}

static void submit(uint32_t address = wrapper, bool wrapped = true)
{
    const unsigned before = ended;
    { Gt6CarSubmitGuard190 guard(address, 0x80000, wrapped); CHECK(guard.active); }
    CHECK(ended == before + 1u && ended == began);
}

static void protected_submit(uint32_t address = wrapper)
{
    submit(address);
    CHECK(latest.pass == GT6_PASS_OTHER && latest.focus == 1u);
    CHECK(latest.im == 0u && latest.modelset == 0u && latest.width == 0.0f);
    CHECK(!bound);
}

int main()
{
    seed_fixture();
    if (!gt6_pass_view_0192_on()) {
        submit();
        CHECK(latest.pass == GT6_PASS_MAIN && latest.modelset == 12u);
        CHECK(latest.width == 1920.0f && latest.height == 1080.0f);
        std::puts("PASS192 legacy=1");
        return 0;
    }

    const bool fixed = gt6_owner_select194_on();
    words.at({wrapper + 8u, 1u}) = fixed ? 0u : 1u;
    submit();
    CHECK(latest.im == im && latest.modelset == 12u && bound == 1u);
    CHECK(latest.pass == GT6_PASS_OTHER && latest.width == 520.0f && latest.height == 180.0f);
    CHECK(latest.radius != latest.radius);
    words.at({wrapper + 8u, 1u}) = 2u;
    submit();
    CHECK(latest.modelset == (fixed ? 0u : 12u));
    words.at({wrapper + 8u, 1u}) = fixed ? 1u : 0u;
    submit();
    CHECK(latest.modelset == 0u && latest.im == im);
    auto read = [](uint32_t ea, uint32_t size, uint32_t& value) {
        if (!gt6_owner190_vm_readable(vm_base, ea, size)) return false;
        value = read_word(ea, size);
        return true;
    };
    Gt6SubmitModel192 model{};
    Gt6Viewport192 view{};
    CHECK(gt6_submit_read192(read, wrapper, true, view, model));
    CHECK(model.selected_model == alternate && model.selected_instance == 0x70000u);
    CHECK(view.index == 2u && view.x == 80u && view.y == 20u);

    words.at({0x01710830u, 2u}) = 0x1703u;
    submit();
    CHECK(latest.pass == GT6_PASS_ALT_1703);
    words.at({0x01710830u, 2u}) = 0x1700u;
    words.at({0x01710824u, 2u}) = 1u;
    submit();
    CHECK(latest.pass == GT6_PASS_SHADOW);
    scene = 2;
    submit();
    CHECK(latest.pass == GT6_PASS_REPLAY);

    seed_fixture();
    words.erase({wrapper + 4u, 4u});
    protected_submit();
    seed_fixture();
    words.at({wrapper + 8u, 1u}) = fixed ? 1u : 0u;
    words.erase({alternate + 0x68u, 4u});
    protected_submit();
    seed_fixture();
    protected_submit(0xfffffffcu);
    seed_fixture();
    words.at({0x017E62A0u, 4u}) = 8u;
    if (fixed) {
        submit();
        CHECK(latest.im == im && bound == 1 && latest.pass == GT6_PASS_OTHER &&
              latest.focus && !latest.width && !latest.modelset);
    } else protected_submit();
    seed_fixture();
    words.at({0x017E5F68u, 4u}) = 0u;
    if (fixed) {
        submit();
        CHECK(latest.im == im && bound == 1 && latest.pass == GT6_PASS_OTHER &&
              latest.focus && !latest.width && !latest.modelset);
    } else protected_submit();
    seed_fixture();
    unstable_ea = 0x017E5F68u; unstable_size = 4u; unstable_value = 1920u;
    protected_submit();
    seed_fixture();
    unstable_ea = 0x017E62A0u; unstable_size = 4u; unstable_value = 3u;
    protected_submit();
    seed_fixture();
    unstable_ea = wrapper + 8u; unstable_size = 1u; unstable_value = 0u;
    protected_submit();
    seed_fixture();
    unstable_gen = true;
    protected_submit();
    if (fixed) {
        seed_fixture();
        words.emplace(std::make_pair(im + 0x23e0u, 4u), 0x99000u);
        words.erase({im + 0x48u, 4u});
        submit(im, false);
        CHECK(latest.im == im && !latest.modelset && bound == 1 && latest.pass == GT6_PASS_OTHER);
        seed_fixture();
        words.at({im + 0x1b6cu, 4u}) = 32u;
        protected_submit();
        seed_fixture();
        unstable_ea = im + 0x1b6cu; unstable_size = 4u; unstable_value = 5u;
        protected_submit();
    }
    std::puts("PASS192 strict=1");
    return 0;
}
