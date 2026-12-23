#ifndef GT6_PASS_0192_H
#define GT6_PASS_0192_H

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "gt6_owner_trace_0190.h"

static inline bool gt6_pass_view_0192_on()
{
    static const bool enabled = [] {
        const char* e = std::getenv("GT6_PASS_VIEW_0192");
        return !(e && !std::strcmp(e, "0"));
    }();
    return enabled;
}

struct Gt6Viewport192 {
    uint32_t index, x, y, width, height, slot, submode;
};

struct Gt6SubmitModel192 {
    uint32_t im, selector, primary_handle, primary_model, primary_instance;
    uint32_t selected_model, selected_instance, modelset_id, focus, owner_slot;
};

static inline bool gt6_owner_select194_on()
{
    static const bool on = [] {
        const char* e = std::getenv("GT6_OWNER_SELECT_0194");
        return !(e && !std::strcmp(e, "0"));
    }();
    return on;
}

enum Gt6Submit194 { SUBMIT194_UNKNOWN, SUBMIT194_ID_ONLY, SUBMIT194_VIEW };
struct Gt6SubmitStats194 {
    std::atomic<uint64_t> primary{}, alternate{}, direct{}, id_only{}, rejected{};
};
inline Gt6SubmitStats194 gt6_submit_stats194;

template<class Reader>
static inline bool gt6_pass_read192(Reader& read, uint32_t base, uint32_t offset,
                                    uint32_t size, uint32_t& value)
{
    const uint64_t address = uint64_t(base) + offset;
    return base && address + size <= UINT64_C(0x100000000) &&
        (address & (size - 1u)) == 0 && read(uint32_t(address), size, value);
}

template<class Reader>
static inline bool gt6_viewport_read192(Reader& read, Gt6Viewport192& view)
{
    // 00C41100 reads the active index and emits +0x20/+0x24/+0x28/+0x2C
    // from 0x017E5E00 + 0xA0 * index. Bound the fields before the index word.
    constexpr uint32_t index_ea = 0x017E62A0u;
    constexpr uint32_t fields = 0x017E5E20u;
    constexpr uint32_t stride = 0xA0u;
    if (!read(index_ea, 4u, view.index) ||
        view.index > (index_ea - fields - 16u) / stride)
        return false;
    const uint32_t row = fields + stride * view.index;
    if (!read(row, 4u, view.x) || !read(row + 4u, 4u, view.y) ||
        !read(row + 8u, 4u, view.width) || !read(row + 12u, 4u, view.height) ||
        !read(0x01710830u, 2u, view.slot) || !read(0x01710824u, 2u, view.submode))
        return false;
    return view.width && view.height && view.width <= UINT16_MAX && view.height <= UINT16_MAX &&
        uint64_t(view.x) + view.width <= UINT16_MAX + 1u &&
        uint64_t(view.y) + view.height <= UINT16_MAX + 1u;
}

template<class Reader>
static inline bool gt6_model_read192(Reader& read, uint32_t ea, bool wrapper,
                                     Gt6SubmitModel192& model)
{
    model.im = ea;
    if (wrapper && (!gt6_pass_read192(read, ea, 4u, 4u, model.im) ||
                    !gt6_pass_read192(read, ea, 8u, 1u, model.selector)))
        return false;
    // 003ECB60..74: r27 starts at r22 (+0x74). A zero selector
    // replaces it with r11 (primary). Both r27 and r11 must be live.
    if (!gt6_pass_read192(read, model.im, 0x48u, 4u, model.primary_handle) ||
        !gt6_pass_read192(read, model.primary_handle, 8u, 4u, model.primary_model) ||
        !gt6_pass_read192(read, model.primary_model, 0x68u, 4u, model.primary_instance) ||
        !model.primary_instance)
        return false;
    model.selected_model = model.primary_model;
    model.selected_instance = model.primary_instance;
    if (wrapper && (gt6_owner_select194_on() ? model.selector != 0 : model.selector == 0)) {
        if (!gt6_pass_read192(read, model.im, 0x74u, 4u, model.selected_model) ||
            !gt6_pass_read192(read, model.selected_model, 0x68u, 4u, model.selected_instance) ||
            !model.selected_instance)
            return false;
        // The alternate model's +0xD0 metadata is unverified.
    } else if (!gt6_pass_read192(read, model.selected_model, 0xD0u, 4u, model.modelset_id)) {
        return false;
    }
    return gt6_pass_read192(read, model.im, 0x1900u, 1u, model.focus) &&
           gt6_pass_read192(read, model.im, 0x1B6Cu, 4u, model.owner_slot);
}

// The view is separate evidence. Missing projection data can never
// authorize a lower tessellation level, even with a stable owner.
template<class Reader>
static inline Gt6Submit194 gt6_submit_read194(Reader& read, uint32_t ea, bool wrapper,
                                             Gt6Viewport192& view, Gt6SubmitModel192& model)
{
    view = {};
    model = {};
    auto identity = [&](Gt6SubmitModel192& out) {
        if (wrapper) return gt6_model_read192(read, ea, true, out);
        // 003EAAD8 and 003EE290 receive the instance directly.
        // Neither requires the wrapper's primary-model chain.
        out.im = ea;
        return gt6_pass_read192(read, ea, 0x23e0u, 4u, out.selected_instance) &&
            out.selected_instance && gt6_pass_read192(read, ea, 0x1900u, 1u, out.focus) &&
            gt6_pass_read192(read, ea, 0x1b6cu, 4u, out.owner_slot);
    };
    Gt6SubmitModel192 check{};
    Gt6Viewport192 other{};
    if (!identity(model) || model.owner_slot >= 32u) return SUBMIT194_UNKNOWN;
    const bool first = gt6_viewport_read192(read, view);
    std::atomic_signal_fence(std::memory_order_seq_cst);
    const bool second = gt6_viewport_read192(read, other);
    if (!identity(check) || std::memcmp(&model, &check, sizeof check) ||
        first != second || std::memcmp(&view, &other, sizeof other)) return SUBMIT194_UNKNOWN;
    return first ? SUBMIT194_VIEW : SUBMIT194_ID_ONLY;
}

template<class Reader>
static inline bool gt6_submit_read192(Reader& read, uint32_t ea, bool wrapper,
                                      Gt6Viewport192& view, Gt6SubmitModel192& model)
{
    view = {};
    model = {};
    Gt6Viewport192 second_view{};
    Gt6SubmitModel192 second_model{};
    if (!gt6_viewport_read192(read, view) || !gt6_model_read192(read, ea, wrapper, model))
        return false;
    std::atomic_signal_fence(std::memory_order_seq_cst);
    return gt6_viewport_read192(read, second_view) && gt6_model_read192(read, ea, wrapper, second_model) &&
        std::memcmp(&view, &second_view, sizeof(view)) == 0 &&
        std::memcmp(&model, &second_model, sizeof(model)) == 0;
}

static inline uint32_t gt6_pass_kind192(bool stable, const Gt6Viewport192& view, bool replay)
{
    if (!stable) return GT6_PASS_OTHER;
    if (replay) return GT6_PASS_REPLAY;
    if (view.slot == 0x1703u) return GT6_PASS_ALT_1703;
    if (view.submode == 1u) return GT6_PASS_SHADOW;
    // The indexed rectangle is diagnostic. Its size, origin and index
    // cannot establish MAIN or MIRROR without a pass-to-view identity proof.
    return GT6_PASS_OTHER;
}

#endif
