#include "gt6_lod_0190.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
// Generation and eligibility in one sample. A mode/scene update during
// certification invalidates the callback result, even on an ABA transition.
std::atomic<unsigned long long> scene{0};
std::atomic<unsigned long long> full_scene_updates{0};
std::atomic<unsigned long long> protected_scene_updates{0};
std::atomic<unsigned long long> protected_links{0};
std::atomic<unsigned long long> certified_links{0};
std::atomic<unsigned long long> applied_links{0};
std::atomic<Gt6Lod0190ProofProvider> proof_provider{nullptr};
std::atomic<Gt6Lod0190PreRejectSink> pre_reject_sink{nullptr};
std::atomic<bool> graph_provenance210{false};
inline void note_pre_reject(uint32_t reason)
{
    const auto sink = pre_reject_sink.load(std::memory_order_relaxed);
    if (sink) sink(reason);
}

void report()
{
    std::fprintf(stderr, "[gt6-adaptive-lod-0190] mode=%d "
                 "full_race_interval_updates=%llu protected_scene_updates=%llu "
                 "runtime_protected=%llu runtime_certified=%llu runtime_applied=%llu\n",
                 gt6_lod_0190_mode(),
                 full_scene_updates.load(std::memory_order_relaxed),
                 protected_scene_updates.load(std::memory_order_relaxed),
                 protected_links.load(std::memory_order_relaxed),
                 certified_links.load(std::memory_order_relaxed),
                 applied_links.load(std::memory_order_relaxed));
}

int read_mode()
{
    const char* value = std::getenv("GT6_ADAPTIVE_LOD_0190");
    if (!value || (value[0] != '1' && value[0] != '2') || value[1])
        return GT6_LOD_0190_OFF;
    std::atexit(report);
    return value[0] - '0';
}
}

int gt6_lod_0190_mode(void)
{
    static const int mode = read_mode();
    return mode;
}

float gt6_lod_0190_scale_s(int mode, int full_selected, float source_s,
                           const Gt6Lod0190Proof* proof, int* eligible)
{
    const bool qualified =
        (mode == GT6_LOD_0190_APPLY || mode == GT6_LOD_0190_SHADOW) &&
        full_selected == 1 && proof &&
        std::isnormal(source_s) &&
        source_s >= 2.0f * std::numeric_limits<float>::min() &&
        proof->ai_owner_verified == 1 && proof->live_unfocused_view_verified == 1 &&
        proof->unchanged_edges == 1 &&
        std::isfinite(proof->distance_lower_bound_m) &&
        proof->distance_lower_bound_m >= 80.0f &&
        proof->diameter_upper_bound_px > 0.0f && proof->diameter_upper_bound_px <= 48.0f &&
        proof->geometric_error_upper_bound_px >= 0.0f &&
        proof->geometric_error_upper_bound_px <= 0.25f;
    if (eligible)
        *eligible = qualified;
    return qualified && mode == GT6_LOD_0190_APPLY ? source_s * 0.8f : source_s;
}

float gt6_lod_0190_runtime_scale_s(int full_selected, float source_s,
                                   const Gt6Lod0190Proof* proof)
{
    const int mode = gt6_lod_0190_mode();
    if (mode == GT6_LOD_0190_OFF)
        return source_s;
    int eligible = 0;
    const float result = gt6_lod_0190_scale_s(mode, full_selected, source_s, proof, &eligible);
    auto& count = eligible ? certified_links : protected_links;
    count.fetch_add(1, std::memory_order_relaxed);
    if (eligible && mode == GT6_LOD_0190_APPLY)
        applied_links.fetch_add(1, std::memory_order_relaxed);
    return result;
}

int gt6_lod_0190_project(const Gt6Lod0190View* view, Gt6Lod0190Proof* proof)
{
    if (!proof) return 0;
    *proof = {};
    if (!view || view->perspective_verified != 1 ||
        !(view->radius_m > 0 && view->depth_m > view->radius_m &&
          view->focal_x_px > 0 && view->focal_y_px > 0 && view->error_m >= 0) ||
        !std::isfinite(view->depth_m)) return 0;
    // Bound the projection Jacobian everywhere in the sphere, including
    // off-axis objects. Inflate upper bounds and round depth down.
    const double z = double(view->depth_m) - view->radius_m;
    const double radial = std::hypot(double(view->x_m), double(view->y_m)) + view->radius_m;
    const double f = std::fmax(double(view->focal_x_px), double(view->focal_y_px));
    const double px_per_m = (f / z) * std::hypot(1.0, radial / z);
    const double size = 2.0 * view->radius_m * px_per_m;
    const double error = view->error_m * px_per_m;
    if (!std::isfinite(size) || !std::isfinite(error) ||
        size > 48.0 || error > 0.25 || z < 80.0) return 0;
    const float up = std::numeric_limits<float>::infinity();
    *proof = {view->ai_owner_verified, view->live_unfocused_view_verified,
              view->unchanged_edges, std::nextafter(float(z), 0.0f),
              std::nextafter(float(size), up), std::nextafter(float(error), up)};
    return 1;
}

void gt6_lod_0190_set_provider(Gt6Lod0190ProofProvider provider)
{
    proof_provider.store(provider, std::memory_order_release);
}

void gt6_lod_0190_set_graph210(int enabled)
{
    graph_provenance210.store(enabled != 0, std::memory_order_release);
}

int gt6_lod_0190_graph210_enabled(void)
{
    return graph_provenance210.load(std::memory_order_acquire);
}

void gt6_lod_0190_set_pre_reject_sink(Gt6Lod0190PreRejectSink sink)
{
    pre_reject_sink.store(sink, std::memory_order_release);
}

uint32_t gt6_lod_0190_link_bits(const struct spu_context* context, uint32_t image_id,
                                uint32_t address, uint32_t source_bits,
                                const uint8_t* record)
{
    const bool lod_active = gt6_lod_0190_mode() != GT6_LOD_0190_OFF;
    if (!lod_active && !gt6_lod_0190_graph210_enabled())
        return source_bits;
    const auto provider = proof_provider.load(std::memory_order_acquire);
    const auto sample = lod_active ? scene.load(std::memory_order_acquire) : 0u;
    if ((lod_active && !(sample & 1u)) || !context || !provider || !record) {
        if (lod_active) {
            note_pre_reject(!provider ? 7u : !(sample & 1u) ? 2u : 4u);
            protected_links.fetch_add(1, std::memory_order_relaxed);
        }
        return source_bits;
    }
    const uint32_t recorded_s = (uint32_t(record[0x3c]) << 24) | (uint32_t(record[0x3d]) << 16) |
                                (uint32_t(record[0x3e]) << 8) | uint32_t(record[0x3f]);
    if (recorded_s != source_bits) {
        if (lod_active) {
            note_pre_reject(6u);
            protected_links.fetch_add(1, std::memory_order_relaxed);
        }
        return source_bits;
    }
    Gt6Lod0190Link request{context, image_id, address, source_bits, {}};
    std::memcpy(request.link, record, sizeof request.link);
    Gt6Lod0190View view{};
    const int full_selected = provider(&request, &view);
    if (!lod_active) return source_bits;
    Gt6Lod0190Proof proof{};
    if (full_selected != 1 || !gt6_lod_0190_project(&view, &proof) ||
        sample != scene.load(std::memory_order_acquire) ||
        provider != proof_provider.load(std::memory_order_acquire)) {
        if (full_selected == 1 && (sample != scene.load(std::memory_order_acquire) ||
                                   provider != proof_provider.load(std::memory_order_acquire))) {
            note_pre_reject(3u);
        }
        protected_links.fetch_add(1, std::memory_order_relaxed);
        return source_bits;
    }
    float source;
    std::memcpy(&source, &source_bits, sizeof source);
    const float candidate = gt6_lod_0190_runtime_scale_s(full_selected, source, &proof);
    uint32_t result;
    std::memcpy(&result, &candidate, sizeof result);
    return result;
}

void gt6_lod_0190_observe_scene_divisor(int full_selected, int live_race_interval)
{
    if (gt6_lod_0190_mode() == GT6_LOD_0190_OFF)
        return;
    auto expected = scene.load(std::memory_order_relaxed);
    const auto live = full_selected == 1 && live_race_interval == 1 ? 1ull : 0ull;
    while (!scene.compare_exchange_weak(expected, ((expected + 2) & ~1ull) | live,
                                        std::memory_order_release, std::memory_order_relaxed)) {}
    auto& count = full_selected && live_race_interval
        ? full_scene_updates : protected_scene_updates;
    count.fetch_add(1, std::memory_order_relaxed);
}
