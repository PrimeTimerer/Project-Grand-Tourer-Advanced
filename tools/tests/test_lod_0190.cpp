#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <stdint.h>
#include <cstdio>
#include <cstring>
#include <limits>

// Minimal generated-callsite fixture. Only the adapter's three inputs are
// present. The generated img249 TU supplies the actual runtime context.
struct spu_context {
    struct { uint32_t _u32[4]; } gpr[128];
    uint8_t* ls;
    int image_id;
};

#define SPU_LS_MASK 0x3ffffu
#define GT6_LOD_0190_SPU_ADAPTER
#include "gt6_lod_0190.h"

// Exercise the unmodified clamp body against a four-byte local scene.
struct Gt6SmoothLodEnv {
    bool has_override;
    float custom_max_y;
    int mode;
};
static Gt6SmoothLodEnv scene_config{true, 0, 2};
static volatile LONG g_gt6_scene_interval_game = 1;
static uint32_t scene_bits;
static const Gt6SmoothLodEnv& gt6_smooth_lod_env() { return scene_config; }
static int gt6_smooth_lod_get_mode() { return scene_config.mode; }
static bool peek_ok(uint32_t ea, unsigned size) { return ea == 4 && size == 4; }
static uint32_t vm_read32(uint32_t ea) { assert(ea == 4); return scene_bits; }
static void vm_write32(uint32_t ea, uint32_t bits) { assert(ea == 4); scene_bits = bits; }
#include "scene_0190.inc"

namespace {
const spu_context* observed_context;
uint32_t baseline_bits;
unsigned provider_calls;
int certify;

int provide(const Gt6Lod0190Link* request, Gt6Lod0190View* proof)
{
    ++provider_calls;
    assert(request->context == observed_context && request->image_id == 249);
    assert(request->ls_address == 0x100 && request->source_s_bits == baseline_bits);
    assert(request->link[0] == 0xa5 && request->link[95] == 0x5a);
    *proof = {1, 1, 1, 1, 0, 0, 102, 2, 900, 900, 0.013f};
    if (certify == 2) {
        gt6_lod_0190_observe_scene_divisor(0, 1);
        gt6_lod_0190_observe_scene_divisor(1, 1);
        return 1;
    }
    return certify;
}

void test_adapter(int mode, float baseline)
{
    std::memcpy(&baseline_bits, &baseline, sizeof baseline_bits);
    const float candidate = baseline * 0.8f;
    uint32_t candidate_bits;
    std::memcpy(&candidate_bits, &candidate, sizeof candidate_bits);
    uint8_t ls[0x200]{};
    auto* j = ls + 0x100;
    j[0] = 0xa5;
    j[95] = 0x5a;
    for (unsigned i = 0; i < 4; ++i)
        j[0x3c + i] = static_cast<uint8_t>(baseline_bits >> (24 - 8 * i));
    spu_context ctx{};
    ctx.ls = ls;
    ctx.image_id = 249;
    ctx.gpr[85]._u32[0] = 0x100;
    observed_context = &ctx;
    const auto reset = [&] { std::fill_n(ctx.gpr[16]._u32, 4, baseline_bits); };
    const auto expect = [&](uint32_t bits) {
        for (auto lane : ctx.gpr[16]._u32)
            assert(lane == bits);
    };
    reset();
    gt6_lod_link190(&ctx);
    expect(baseline_bits);
    gt6_lod_0190_set_provider(provide);
    certify = 1;
    g_gt6_scene_interval_game = 2;
    scene_bits = 0x40c00000u;
    gt6_smooth_lod_clamp(4, 1);
    assert(scene_bits == 0x3f800000u);
    gt6_lod_link190(&ctx);
    expect(baseline_bits);
    g_gt6_scene_interval_game = 1;
    scene_config.mode = 3;
    gt6_smooth_lod_clamp(4, 1);
    assert(scene_bits == 0x41200000u);
    gt6_lod_link190(&ctx);
    expect(baseline_bits);
    scene_config.mode = 2;
    gt6_smooth_lod_clamp(4, 1);
    assert(scene_bits == 0x3f800000u);
    gt6_smooth_lod_clamp(0, 1);
    gt6_lod_link190(&ctx);
    expect(baseline_bits);
    gt6_smooth_lod_clamp(4, 1);
    certify = 2;
    gt6_lod_link190(&ctx);
    expect(baseline_bits);
    certify = 1;
    gt6_lod_link190(&ctx);
    expect(mode == 1 ? candidate_bits : baseline_bits);
    reset();
    certify = 0;
    gt6_lod_link190(&ctx);
    expect(baseline_bits);
    certify = 1;
    ctx.gpr[16]._u32[2] ^= 1;
    gt6_lod_link190(&ctx);
    assert(ctx.gpr[16]._u32[2] == (baseline_bits ^ 1));
    reset();
    j[0x3f] ^= 1;
    gt6_lod_link190(&ctx);
    expect(baseline_bits);
    gt6_lod_0190_set_provider(nullptr);
    assert(provider_calls == (mode == 0 ? 0u : 3u));
}

// Positive normal-input model of ECC8/FAE0 before the native bin conversion.
// These inputs avoid integer boundaries and do not emulate FREST/FI rounding.
int edge_bin(float s)
{
    const float cap = 10.0f;
    const float weight = 192.0f / 256.0f;
    const float left = std::min(s / 10.0f, cap) * weight;
    const float right = std::min(s / 10.0f, cap) * weight;
    return static_cast<int>(std::clamp(std::min(left, right), 0.0f, 7.9999995f));
}

// One isolated curved silhouette in screen coordinates. Equal endpoint
// positions and a common base bound the coverage comparison.
double height(double x)
{
    return 8.0 + x * (32.0 - x) / 64.0;
}

double polyline_height(double x, int segments)
{
    const double step = 32.0 / segments;
    const double left = std::min(int(x / step), segments - 1) * step;
    return height(left) + (x - left) / step * (height(left + step) - height(left));
}

int coverage(int x, int y, int segments)
{
    int covered = 0;
    for (int sy = 0; sy < 8; ++sy) {
        for (int sx = 0; sx < 8; ++sx) {
            const double px = x + (sx + 0.5) / 8.0;
            const double py = y + (sy + 0.5) / 8.0;
            covered += py < polyline_height(px, segments);
        }
    }
    return covered;
}
}

int main(int argc, char** argv)
{
    const int mode = gt6_lod_0190_mode();
    if (argc == 2)
        assert(argv[1][0] == '0' + mode && argv[1][1] == '\0');
    const float baseline = 98.0f;
    test_adapter(mode, baseline);
    Gt6Lod0190View sample{1, 1, 1, 1, 0, 0, 102, 2, 900, 900, 0.013f};
    Gt6Lod0190Proof envelope{};
    assert(gt6_lod_0190_project(&sample, &envelope));
    assert(envelope.diameter_upper_bound_px > 36 && envelope.diameter_upper_bound_px < 37);
    assert(envelope.geometric_error_upper_bound_px > 0.112f);
    for (int i = 0; i < 7; ++i) {
        auto bad = sample;
        if (i == 0) bad.x_m = 400;
        if (i == 1) bad.focal_y_px = 1600;
        if (i == 2) bad.depth_m = 81;
        if (i == 3) bad.error_m = 0.04f;
        if (i == 4) bad.perspective_verified = 0;
        if (i == 5) bad.depth_m = std::numeric_limits<float>::infinity();
        if (i == 6) bad.x_m = std::numeric_limits<float>::quiet_NaN();
        assert(!gt6_lod_0190_project(&bad, &envelope));
        assert(!envelope.ai_owner_verified);
    }
    Gt6Lod0190Proof proof{1, 1, 1, 90.0f, 36.0f, 0.112f};
    int eligible = -1;
    assert(gt6_lod_0190_scale_s(0, 1, baseline, &proof, &eligible) == baseline && !eligible);
    assert(gt6_lod_0190_scale_s(1, 1, baseline, nullptr, &eligible) == baseline && !eligible);
    assert(gt6_lod_0190_scale_s(1, 0, baseline, &proof, &eligible) == baseline && !eligible);
    assert(gt6_lod_0190_scale_s(2, 1, baseline, &proof, &eligible) == baseline && eligible);
    const float candidate = gt6_lod_0190_scale_s(1, 1, baseline, &proof, &eligible);
    assert(eligible && candidate == baseline * 0.8f);
    Gt6Lod0190Proof protected_cases[] = {
        {0, 1, 1, 90.0f, 36.0f, 0.112f}, // player or unknown owner
        {1, 0, 1, 90.0f, 36.0f, 0.112f}, // replay, focus, or unknown view
        {1, 1, 0, 90.0f, 36.0f, 0.112f}, // shared boundaries unverified
        {1, 1, 1, 79.0f, 36.0f, 0.112f},
        {1, 1, 1, 90.0f, 49.0f, 0.112f},
        {1, 1, 1, 90.0f, 36.0f, 0.251f},
        {1, 1, 1, std::numeric_limits<float>::infinity(), 36.0f, 0.112f},
        {1, 1, 1, 90.0f, 36.0f, std::numeric_limits<float>::quiet_NaN()}
    };
    for (const auto& protected_proof : protected_cases)
        assert(gt6_lod_0190_scale_s(1, 1, baseline, &protected_proof, &eligible) == baseline && !eligible);
    assert(gt6_lod_0190_scale_s(1, 1, 0.0f, &proof, &eligible) == 0.0f && !eligible);

    // The isolated fixture maps bin b to b+1 polyline segments. Game topology
    // is table-driven and is outside this fixture's pixel coverage claims.
    const int full_segments = edge_bin(baseline) + 1;
    const int adapted_segments = edge_bin(candidate) + 1;
    assert(full_segments == 8 && adapted_segments == 6);
    double max_error = 0.0;
    // The difference is linear between adjacent knots from the two meshes.
    for (int segments : {full_segments, adapted_segments}) {
        for (int i = 0; i <= segments; ++i) {
            const double x = i * (32.0 / segments);
            max_error = std::max(max_error, std::abs(polyline_height(x, full_segments) -
                                                     polyline_height(x, adapted_segments)));
        }
    }
    assert(max_error <= proof.geometric_error_upper_bound_px);
    assert(polyline_height(0.0, adapted_segments) == polyline_height(0.0, full_segments));
    assert(polyline_height(32.0, adapted_segments) == polyline_height(32.0, full_segments));

    int changed_pixels = 0;
    int max_coverage_delta = 0;
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 32; ++x) {
            const int delta = std::abs(coverage(x, y, adapted_segments) - coverage(x, y, full_segments));
            max_coverage_delta = std::max(max_coverage_delta, delta);
            changed_pixels += delta != 0;
        }
    }
    assert(changed_pixels == 34 && max_coverage_delta == 7);
    std::printf("fixture bins=%d/%d max_error_px=%.6f changed_pixels=%d/512 max_coverage_delta=%d/64\n",
                full_segments - 1, adapted_segments - 1, max_error, changed_pixels,
                max_coverage_delta);
}
