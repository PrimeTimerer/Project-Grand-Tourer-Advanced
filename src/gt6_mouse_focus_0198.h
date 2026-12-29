#pragma once
#include <cmath>
#include <stdint.h>

namespace gt6_mouse_focus {

inline uint32_t pad_report_length(uint16_t reserved, uint16_t header) {
    if (reserved != 0u) return 0u;
    switch (header) {
    case 0x74u: return 8u;
    case 0x7Au: return 20u;
    case 0x7Cu: return 24u;
    default: return 0u;
    }
}

struct ClientToUiResult {
    float ux;
    float uy;
    float pic_x;
    float pic_y;
    float pic_w;
    float pic_h;
    bool inside_picture;
};

// Map client window coordinates (client_x, client_y) in a client_w x client_h
// window into GT6's active UI canvas space (ui_w x ui_h), matching
// rsx_present_plan_fit letterboxing/pillarboxing for aspect_milli
// (-1 = fill client edge-to-edge, 0 = 16:9, >0 = aspect_milli / 1000.0).
inline ClientToUiResult gt6_mouse_map_client_to_ui(
    float client_x, float client_y,
    int client_w, int client_h,
    float ui_w, float ui_h,
    int aspect_milli)
{
    if (!std::isfinite(ui_w) || !std::isfinite(ui_h) ||
        ui_w < 640.f || ui_w > 3840.f || ui_h < 360.f || ui_h > 2160.f) {
        ui_w = 1920.f;
        ui_h = 1080.f;
    }
    if (client_w <= 0 || client_h <= 0) {
        return {ui_w * 0.5f, ui_h * 0.5f, 0.f, 0.f, 0.f, 0.f, false};
    }

    const double cw = static_cast<double>(client_w);
    const double ch = static_cast<double>(client_h);
    const double ca = cw / ch;
    double pa = 16.0 / 9.0;
    if (aspect_milli < 0) {
        pa = ca;
    } else if (aspect_milli > 0) {
        pa = static_cast<double>(aspect_milli) / 1000.0;
        if (aspect_milli == 2333 && ca >= 2.32 && ca <= 2.42)
            pa = ca;
        else if (aspect_milli == 3556 && ca >= 3.50 && ca <= 3.60)
            pa = ca;
    }

    double pic_x = 0.0, pic_y = 0.0, pic_w = cw, pic_h = ch;
    if (cw >= 16.0 && ch >= 16.0 && std::fabs(ca / pa - 1.0) > 0.005) {
        if (ca > pa) pic_w = ch * pa;
        else         pic_h = cw / pa;
        pic_x = (cw - pic_w) * 0.5;
        pic_y = (ch - pic_h) * 0.5;
    }

    const float fx = static_cast<float>(pic_x);
    const float fy = static_cast<float>(pic_y);
    const float fw = static_cast<float>(pic_w);
    const float fh = static_cast<float>(pic_h);
    const bool inside_picture =
        client_x >= fx && client_x < fx + fw &&
        client_y >= fy && client_y < fy + fh;

    float ux = static_cast<float>((static_cast<double>(client_x) - pic_x) * (static_cast<double>(ui_w) / pic_w));
    float uy = static_cast<float>((static_cast<double>(client_y) - pic_y) * (static_cast<double>(ui_h) / pic_h));
    if (ux < 0.f) ux = 0.f;
    else if (ux > ui_w) ux = ui_w;
    if (uy < 0.f) uy = 0.f;
    else if (uy > ui_h) uy = ui_h;

    return {ux, uy, fx, fy, fw, fh, inside_picture};
}

inline uint32_t physical_buttons(bool enabled, int32_t report_len, uint32_t raw,
                                 uint32_t previous) {
    if (report_len > 0) return raw;
    return enabled ? previous : 0u;
}

inline bool physical_controls_focus(bool enabled, bool mouse_owns_focus, uint32_t physical) {
    return (enabled || mouse_owns_focus) && (physical & 0xFFFFu) != 0;
}

// My Home exposes a 60x60 icon, not the text button. Match only the six
// icon slots. Coordinates here are in the 1920x1080 menu's design space.
constexpr bool myhome_icon226(float x0, float y0, float x1, float y1, float w, float h) {
    if (!(w >= 640.f && w <= 3840.f && h >= 360.f && h <= 2160.f)) return false;
    const float sx = 1920.f / w, sy = 1080.f / h;
    if (!(x0*sx >= 156.f && x0*sx <= 160.f && x1*sx >= 216.f && x1*sx <= 220.f &&
          (y1-y0)*sy >= 58.f && (y1-y0)*sy <= 62.f)) return false;
    for (int row = 0; row < 6; ++row) {
        const float top = 246.f + 108.f * row;
        if (y0*sy >= top-2.f && y0*sy <= top+2.f) return true;
    }
    return false;
}

constexpr float myhome_right226(float x0, float y0, float x1, float y1,
                             float w, float h, bool enabled) {
    // Label ends at 546. Hold focus in the gutter until the pointer
    // approaches the Online column (678), accounting for the 24px band.
    return enabled && myhome_icon226(x0,y0,x1,y1,w,h) ? 654.f * w / 1920.f - 24.f : x1;
}

struct FocusBounds0229 {
    float x0, y0, x1, y1;
};

// Keep a small movement-axis gutter, then allow the next adjacent step.
// Across that axis a label can be much wider than the focus icon. No
// extension is used for click hit testing, controller snap-back or My Home.
inline FocusBounds0229 general_focus_bounds0229(float x0, float y0, float x1, float y1,
                                                 float w, float h, float mx, float my, bool enabled) {
    const FocusBounds0229 raw{x0,y0,x1,y1};
    if (!enabled || !std::isfinite(w) || !std::isfinite(h) || w < 640.f || w > 3840.f ||
        h < 360.f || h > 2160.f || !std::isfinite(x0) || !std::isfinite(y0) ||
        !std::isfinite(x1) || !std::isfinite(y1) || x1 <= x0 + 2.f || y1 <= y0 + 2.f ||
        !std::isfinite(mx) || !std::isfinite(my) || (mx == 0.f && my == 0.f)) return raw;
    const float sx = w / 1920.f, sy = h / 1080.f;
    const float rw = (x1 - x0) / sx, rh = (y1 - y0) / sy;
    if (rw > 96.f || rh > 96.f || x0 < 0.f || y0 < 0.f || x1 > w || y1 > h) return raw;
    const float ax = std::fabs(mx), ay = std::fabs(my);
    const float gutter = std::fmin(18.f, std::fmin(rw,rh) * 0.3f);
    float left = mx < 0.f ? gutter : 0.f, right = mx > 0.f ? gutter : 0.f;
    float top = my < 0.f ? gutter : 0.f, bottom = my > 0.f ? gutter : 0.f;
    if (ax > ay * 1.5f) top = bottom = std::fmin(48.f,rh * 0.75f);
    if (ay > ax * 1.5f) {
        left = std::fmin(48.f,rw * 0.75f);
        right = std::fmin(168.f,rw * 2.5f);
    }
    return {std::fmax(0.f,x0-left*sx),std::fmax(0.f,y0-top*sy),
            std::fmin(w,x1+right*sx),std::fmin(h,y1+bottom*sy)};
}

inline bool hold_blocked_vertical229(bool enabled, int dir, float mx, float my, bool clicking) {
    return enabled && !clicking && (dir == 2 || dir == -2) &&
           my * static_cast<float>(dir) > 0.f && std::fabs(my) > std::fabs(mx);
}

// Choose the D-pad direction from focused widget rect (x0,y0)-(x1,y1) toward
// pointer (ux,uy). When outside on both axes, prefer vertical if the user's
// pointer motion is predominantly vertical so moving up/down along a column
// edge or gap does not jump focus into a neighboring column.
inline int choose_step_dir(float x0, float y0, float x1, float y1,
                           float ux, float uy, float band,
                           float move_dx, float move_dy, bool horizontal = false) {
    const float dx = ux < x0 - band ? ux - x0 : ux > x1 + band ? ux - x1 : 0.f;
    const float dy = uy < y0 - band ? uy - y0 : uy > y1 + band ? uy - y1 : 0.f;
    if (dx == 0.f && dy == 0.f) return 0;
    if (dx != 0.f && dy != 0.f && std::fabs(move_dy) > std::fabs(move_dx)) {
        return dy > 0.f ? 2 : -2;
    }
    // In a row gap, prefer an intentional sweep towards the next column.
    // Keep the existing distance rule for ties, stops and reverse motion.
    if (horizontal && dx * move_dx > 0.f && dy != 0.f &&
        std::fabs(move_dx) > std::fabs(move_dy)) return dx > 0.f ? 1 : -1;
    if (std::fabs(dx) >= std::fabs(dy)) return dx > 0.f ? 1 : -1;
    return dy > 0.f ? 2 : -2;
}

inline bool hold_blocked_horizontal(bool enabled, int dir, float mx, float my, bool clicking) {
    return enabled && !clicking && (dir == 1 || dir == -1) &&
           mx * static_cast<float>(dir) > 0.f && std::fabs(mx) > std::fabs(my);
}

struct MotionIntent0232 {
    float vx;
    float vy;
};

// Smooth recent pointer motion into a short-window intent vector so a
// single-frame 2px hand tremor cannot flip a vertical sweep into a
// horizontal column jump or collapse compact-focus bounds mid-motion.
inline MotionIntent0232 update_motion_intent0232(
    MotionIntent0232 cur, float step_dx, float step_dy,
    uint64_t dt_ms, bool enabled) {
    if (!enabled) return {step_dx, step_dy};
    if (!std::isfinite(step_dx)) step_dx = 0.f;
    if (!std::isfinite(step_dy)) step_dy = 0.f;
    if (!std::isfinite(cur.vx)) cur.vx = 0.f;
    if (!std::isfinite(cur.vy)) cur.vy = 0.f;
    if (dt_ms > 250u) return {step_dx, step_dy};
    constexpr float kDecay = 0.65f;
    constexpr float kCap = 256.f;
    float vx = cur.vx * kDecay + step_dx;
    float vy = cur.vy * kDecay + step_dy;
    if (vx > kCap) vx = kCap;
    else if (vx < -kCap) vx = -kCap;
    if (vy > kCap) vy = kCap;
    else if (vy < -kCap) vy = -kCap;
    return {vx, vy};
}

// When a vertical step is blocked (e.g. top/bottom of a category column or an
// offset tile boundary), do not silently fall back onto the horizontal axis
// unless the user is actively moving horizontally in that direction or clicking.
inline bool allow_blocked_perp_fallback0232(
    bool enabled, int blocked_dir, int perp_dir,
    float vx, float vy, bool clicking) {
    if (!enabled || clicking) return true;
    if ((blocked_dir == 2 || blocked_dir == -2) &&
        (perp_dir == 1 || perp_dir == -1)) {
        return vx * static_cast<float>(perp_dir) > 0.f &&
               std::fabs(vx) > std::fabs(vy);
    }
    return true;
}

// During an active predominantly single-axis sweep across differently shaped or
// vertically offset tiles (Car Settings, Car List, License), hold focus instead
// of firing a cross-axis jump for moderate offsets until the pointer moves
// toward that axis, pauses briefly, or clicks.
inline bool suppress_cross_axis_sweep0232(
    bool enabled, bool clicking, uint64_t idle_ms,
    float x0, float y0, float x1, float y1,
    float ux, float uy, float band,
    int dir, float vx, float vy) {
    if (!enabled || clicking || idle_ms > 150u || dir == 0) return false;
    const float ax = std::fabs(vx), ay = std::fabs(vy);
    if (dir == 1 || dir == -1) {
        const float dy = uy < y0 - band ? uy - y0 : uy > y1 + band ? uy - y1 : 0.f;
        if (dy != 0.f) return false;
        const float dx = ux < x0 ? x0 - ux : ux > x1 ? ux - x1 : 0.f;
        if (dx <= 0.f || dx > 120.f) return false;
        const float toward = vx * static_cast<float>(dir);
        return ay >= 10.f && ay > ax * 2.0f && toward <= 4.f;
    }
    if (dir == 2 || dir == -2) {
        const float dx = ux < x0 - band ? ux - x0 : ux > x1 + band ? ux - x1 : 0.f;
        if (dx != 0.f) return false;
        const float dy = uy < y0 ? y0 - uy : uy > y1 ? uy - y1 : 0.f;
        if (dy <= 0.f || dy > 96.f) return false;
        const float toward = vy * static_cast<float>(dir / 2);
        return ax >= 10.f && ax > ay * 2.0f && toward <= 4.f;
    }
    return false;
}

}  // namespace gt6_mouse_focus
