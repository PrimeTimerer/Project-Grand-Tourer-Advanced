/* gt6_mouse.cpp - [GT6 0279] PC mouse as GT6's menu pointer (Private & Public).
 *
 * Navigation state machine adapted from Project Tourline 5 (MIT License, src/gt5p_mouse.cpp,
 * Copyright (c) 2026 Ned Heller / sp00nznet), re-engineered natively for Gran Turismo 6 (1.22 EU):
 *   - Direct PPU hook at 0x0068A334 (func_0068A334, mRenderContextPS3 pointer update/draw):
 *     zero background heap scanning, zero freed-memory races, zero frame flicker.
 *   - Direct PPU hook at 0x00AFA9F0 (right after cellPadGetData in func_00AFA7C4):
 *     observes physical buttons before injection and injects D-pad / Cross / Circle + pressure
 *     on port 0 without modifying ps3recomp/libs/input/cellPad.c.
 *
 * Verified GT6 1.22 EU mRenderContextPS3 layout (vtable 0x015B54A8 / base 0x015B19C0):
 *   +0x1AC / +0x1B8   drawn pointer x/y (inside spring X @ +0x1A4, spring Y @ +0x1B0)
 *   +0x2D8 .. +0x2E4  focused widget rect x0, y0, x1, y1 (UI pixels, 1920x1080)
 *   +0x2E8 / +0x2EC   target point ratios rx, ry inside the focused rect
 *   +0x2F4 / +0x2F8   pointer target x/y (UI pixels, written by setMousePosition func_00670354)
 *   +0x2FC / +0x2FD   follow_cursor_x / follow_cursor_y
 *   +0x2FE            spring-active flag
 *   +0x2FF / +0x300   pointer-shown flags (both nonzero when the menu arrow is shown)
 *
 * Env switches:
 *   GT6_MOUSE_POINTER=0      force-disable PC mouse menu pointer
 *   GT6_MOUSE_HIDE_CURSOR=0  keep the Windows arrow cursor visible over the game
 *   GT6_MOUSE_FOCUS_0198=0   restore fixed-duration direction taps after focus arrives
 *   GT6_MOUSE_PAD_ARBITRATION=1  yield to real pad buttons before arming mouse navigation
 *   GT6_MOUSE_REPORT_0198=0     restore legacy synthesized pad packets
 *   GT6_MOUSE_MYHOME_0226=0  use the original icon-only bounds for My Home
 *   GT6_MOUSE_GENERAL_0229=0 restore icon-sized navigation bounds elsewhere
 *   GT6_MOUSE_SUBMENU_0232=0 disable 0232 raw tap-compare, EMA motion intent & cross-axis hold
 *   GT6_MOUSE_POINTER_DBG=1  log transitions and taps (2 also traces the first 128 focus rectangles)
 */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "gt6_mouse.h"
#include "gt6_mouse_focus_0198.h"

#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <atomic>

extern "C" uint8_t* vm_base;
extern "C" int rsx_live_draw_present_aspect_milli;

namespace {

constexpr uint32_t kRcVtablePs3  = 0x015B54A8u;
constexpr uint32_t kRcVtableBase = 0x015B19C0u;

constexpr uint32_t kOffDrawnX = 0x1ACu;
constexpr uint32_t kOffDrawnY = 0x1B8u;
constexpr uint32_t kOffRectX0 = 0x2D8u;
constexpr uint32_t kOffRectY0 = 0x2DCu;
constexpr uint32_t kOffRectX1 = 0x2E0u;
constexpr uint32_t kOffRectY1 = 0x2E4u;
constexpr uint32_t kOffRatioX = 0x2E8u;
constexpr uint32_t kOffRatioY = 0x2ECu;
constexpr uint32_t kOffTgtX   = 0x2F4u;
constexpr uint32_t kOffTgtY   = 0x2F8u;
constexpr uint32_t kOffSpring = 0x2FEu;
constexpr uint32_t kOffShown0 = 0x2FFu;
constexpr uint32_t kOffShown1 = 0x300u;

constexpr uint32_t kUp     = 1u << 4;
constexpr uint32_t kRight  = 1u << 5;
constexpr uint32_t kDown   = 1u << 6;
constexpr uint32_t kLeft   = 1u << 7;
constexpr uint32_t kCircle = 1u << 13;
constexpr uint32_t kCross  = 1u << 14;

inline uint16_t be16(const uint8_t* p) {
    uint16_t w;
    memcpy(&w, p, 2);
    return (uint16_t)((w >> 8) | (w << 8));
}
inline void wbe16(uint8_t* p, uint16_t v) {
    uint16_t w = (uint16_t)((v >> 8) | (v << 8));
    memcpy(p, &w, 2);
}
inline uint32_t be32(const uint8_t* p) {
    uint32_t w;
    memcpy(&w, p, 4);
    return _byteswap_ulong(w);
}
inline void wbe32(uint8_t* p, uint32_t v) {
    uint32_t w = _byteswap_ulong(v);
    memcpy(p, &w, 4);
}
inline float bef(const uint8_t* p) {
    uint32_t w = be32(p);
    float f;
    memcpy(&f, &w, 4);
    return f;
}
inline void wbef(uint8_t* p, float f) {
    uint32_t w;
    memcpy(&w, &f, 4);
    w = _byteswap_ulong(w);
    memcpy(p, &w, 4);
}

bool probe_rw(uint32_t a, uint32_t n) {
    if (!vm_base || a < 0x10000u || (uint64_t)a + n > 0x100000000ull) return false;
    uint8_t b0, b1;
    SIZE_T got = 0;
    HANDLE me = GetCurrentProcess();
    return ReadProcessMemory(me, vm_base + a, &b0, 1, &got) && got == 1 &&
           ReadProcessMemory(me, vm_base + a + n - 1u, &b1, 1, &got) && got == 1;
}

int env_int(const char* name, int def) {
    const char* e = getenv(name);
    return (e && *e) ? atoi(e) : def;
}

bool mouse_pad_arbitration_on() {
    static const bool enabled = env_int("GT6_MOUSE_PAD_ARBITRATION", 0) != 0;
    return enabled;
}

constexpr uint32_t kGuestUiHeightAddr = 0x0166D380u;
constexpr uint32_t kGuestUiWidthAddr  = 0x0166D384u;

void read_ui_canvas(float& ui_w, float& ui_h) {
    ui_w = 1920.f;
    ui_h = 1080.f;
    if (probe_rw(kGuestUiHeightAddr, 8u)) {
        const float gh = bef(vm_base + kGuestUiHeightAddr);
        const float gw = bef(vm_base + kGuestUiWidthAddr);
        if (isfinite(gw) && isfinite(gh) &&
            gw >= 640.f && gw <= 3840.f && gh >= 360.f && gh <= 2160.f) {
            ui_w = gw;
            ui_h = gh;
        }
    }
}

struct Rect { float x0, y0, x1, y1; };

Rect read_rect(const uint8_t* p) {
    return { bef(p + kOffRectX0), bef(p + kOffRectY0), bef(p + kOffRectX1), bef(p + kOffRectY1) };
}
// Used only for mouse navigation, including tap release and settling.
// The guest rectangle and the controller's snap-back point stay unchanged.
bool general_mouse229() {
    static const bool general = env_int("GT6_MOUSE_GENERAL_0229", 1) != 0;
    return general;
}
bool submenu_mouse232() {
    return env_int("GT6_MOUSE_SUBMENU_0232", 1) != 0;
}
Rect navigation_rect(const uint8_t* p, float w, float h, float mx, float my, bool* extended = nullptr) {
    static const bool labels = env_int("GT6_MOUSE_MYHOME_0226", 1) != 0;
    Rect r = read_rect(p);
    const bool home = gt6_mouse_focus::myhome_icon226(r.x0,r.y0,r.x1,r.y1,w,h);
    if (extended) *extended = home && labels;
    if (home) r.x1 = gt6_mouse_focus::myhome_right226(r.x0,r.y0,r.x1,r.y1,w,h,labels);
    else if (general_mouse229()) {
        const auto b = gt6_mouse_focus::general_focus_bounds0229(r.x0,r.y0,r.x1,r.y1,w,h,mx,my,true);
        r = {b.x0,b.y0,b.x1,b.y1};
    }
    return r;
}
bool rect_valid(const Rect& r, float ui_w = 3840.f, float ui_h = 2160.f) {
    return isfinite(r.x0) && isfinite(r.y0) && isfinite(r.x1) && isfinite(r.y1) &&
           r.x1 > r.x0 + 2.f && r.y1 > r.y0 + 2.f &&
           r.x0 >= -200.f && r.x1 <= ui_w + 200.f && r.y0 >= -200.f && r.y1 <= ui_h + 200.f;
}
bool rect_same(const Rect& a, const Rect& b) {
    return fabsf(a.x0 - b.x0) < 1.f && fabsf(a.y0 - b.y0) < 1.f &&
           fabsf(a.x1 - b.x1) < 1.f && fabsf(a.y1 - b.y1) < 1.f;
}
int want_dir(const Rect& r, float x, float y, float band) {
    const float dx = x < r.x0 - band ? x - r.x0 : x > r.x1 + band ? x - r.x1 : 0.f;
    const float dy = y < r.y0 - band ? y - r.y0 : y > r.y1 + band ? y - r.y1 : 0.f;
    if (dx == 0.f && dy == 0.f) return 0;
    if (fabsf(dx) >= fabsf(dy)) return dx > 0.f ? 1 : -1;
    return dy > 0.f ? 2 : -2;
}
float rect_dist(const Rect& r, float x, float y) {
    const float dx = x < r.x0 ? r.x0 - x : x > r.x1 ? x - r.x1 : 0.f;
    const float dy = y < r.y0 ? r.y0 - y : y > r.y1 ? y - r.y1 : 0.f;
    return sqrtf(dx * dx + dy * dy);
}
int want_dir_axis(const Rect& r, float x, float y, float band, int axis) {
    if (axis == 1) return x < r.x0 - band ? -1 : x > r.x1 + band ? 1 : 0;
    return y < r.y0 - band ? -2 : y > r.y1 + band ? 2 : 0;
}
unsigned dir_bit(int d) { return d == 1 ? 1u : d == -1 ? 2u : d == 2 ? 4u : 8u; }
uint32_t dir_button(int d) { return d == 1 ? kRight : d == -1 ? kLeft : d == 2 ? kDown : kUp; }

std::atomic<void*>    g_hwnd{nullptr};
std::atomic<int>      g_enabled{1};
std::atomic<int>      g_menu_open{0};
std::atomic<uint32_t> g_inject{0};
std::atomic<uint32_t> g_release_pulses{0};
std::atomic<uint32_t> g_phys_btns{0};
std::atomic<uint64_t> g_last_rc_ms{0};
std::atomic<uint16_t> g_last_pad_type{0x007Cu};

inline void set_inject_bits(uint32_t bits) {
    const uint32_t prev = g_inject.exchange(bits, std::memory_order_acq_rel);
    if (prev != 0u && bits == 0u)
        g_release_pulses.store(2u, std::memory_order_release);
}

struct MouseState {
    uint32_t rc = 0;
    uint32_t freed = 0;
    bool mouse = false;
    POINT last_pos = {-1, -1};
    bool lb = false, rb = false;
    float ux = 960.f, uy = 540.f;
    ULONGLONG last_move = 0;
    uint32_t tap = 0;
    int last_dir = 0;
    int taps = 0;
    bool returning = false;
    ULONGLONG tap_release = 0;
    ULONGLONG tap_settle = 0;
    ULONGLONG click_until = 0;
    Rect tap_from = {};
    Rect tap_from_raw = {};
    unsigned blocked = 0;
    float settle_x = 0.f, settle_y = 0.f;
    float move_dx = 0.f, move_dy = 0.f;
    float vel_x = 0.f, vel_y = 0.f;
} s_p;

void cursor_hidden(HWND game, bool hide) {
    static int allow = -1;
    static bool hidden = false;
    static HCURSOR blank = nullptr, arrow = nullptr;
    if (allow < 0) allow = env_int("GT6_MOUSE_HIDE_CURSOR", 1) != 0 ? 1 : 0;
    if (!allow || !game || hide == hidden) return;
    if (!blank) {
        BYTE andm[128], xorm[128];
        memset(andm, 0xFF, sizeof andm);
        memset(xorm, 0x00, sizeof xorm);
        blank = CreateCursor(GetModuleHandleW(nullptr), 0, 0, 32, 32, andm, xorm);
        arrow = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); /* IDC_ARROW */
        if (!blank) { allow = 0; return; }
    }
    SetClassLongPtrW(game, GCLP_HCURSOR, (LONG_PTR)(hide ? blank : arrow));
    hidden = hide;
    POINT pt;
    if (GetCursorPos(&pt) && WindowFromPoint(pt) == game)
        SetCursorPos(pt.x, pt.y);
}

void give_back(bool snap_to_focus) {
    if (snap_to_focus && s_p.freed && probe_rw(s_p.freed, 0x304u)) {
        uint8_t* p = vm_base + s_p.freed;
        const uint32_t vt = be32(p);
        if (vt == kRcVtablePs3 || vt == kRcVtableBase) {
            const Rect r = read_rect(p);
            if (rect_valid(r)) {
                float rx = bef(p + kOffRatioX), ry = bef(p + kOffRatioY);
                if (!(isfinite(rx) && rx >= 0.f && rx <= 1.f)) rx = 0.5f;
                if (!(isfinite(ry) && ry >= 0.f && ry <= 1.f)) ry = 0.5f;
                const float fx = r.x0 + (r.x1 - r.x0) * rx;
                const float fy = r.y0 + (r.y1 - r.y0) * ry;
                wbef(p + kOffTgtX, fx); wbef(p + kOffTgtY, fy);
                wbef(p + kOffDrawnX, fx); wbef(p + kOffDrawnY, fy);
                p[kOffSpring] = 1;
            }
        }
    }
    s_p.freed = 0;
    s_p.mouse = false;
    if (s_p.tap) set_inject_bits(0u);
    s_p.tap = 0;
    s_p.returning = false;
    s_p.click_until = 0;
    s_p.blocked = 0;
    s_p.vel_x = 0.f;
    s_p.vel_y = 0.f;
    cursor_hidden((HWND)g_hwnd.load(std::memory_order_relaxed), false);
}

bool mouse_feature_on() {
    static int env_ov = -2;
    if (env_ov == -2) {
        const char* e = getenv("GT6_MOUSE_POINTER");
        env_ov = (e && *e) ? (atoi(e) != 0 ? 1 : 0) : -1;
    }
    if (env_ov >= 0) return env_ov != 0;
    return g_enabled.load(std::memory_order_relaxed) != 0;
}

}  // namespace

extern "C" void gt6_mouse_set_hwnd(void* hwnd) {
    if (hwnd) g_hwnd.store(hwnd, std::memory_order_relaxed);
}

extern "C" void gt6_mouse_set_enabled(int enabled) {
    g_enabled.store(enabled ? 1 : 0, std::memory_order_relaxed);
    if (!enabled) {
        set_inject_bits(0u);
        cursor_hidden((HWND)g_hwnd.load(std::memory_order_relaxed), false);
    }
}

extern "C" void gt6_mouse_set_menu_open(int open) {
    g_menu_open.store(open ? 1 : 0, std::memory_order_relaxed);
    if (open) {
        set_inject_bits(0u);
        cursor_hidden((HWND)g_hwnd.load(std::memory_order_relaxed), false);
    }
}

extern "C" void gt6_mouse_on_rc(uint32_t rc) {
    if (!vm_base || rc < 0x10000u || (rc & 3u) != 0u) return;
    if (!mouse_feature_on()) {
        if (s_p.mouse) give_back(true);
        return;
    }
    if (!probe_rw(rc, 0x304u)) return;
    uint8_t* p = vm_base + rc;
    const uint32_t vt = be32(p);
    if (vt != kRcVtablePs3 && vt != kRcVtableBase) return;

    const bool shown = p[kOffShown0] != 0 && p[kOffShown1] != 0;
    if (!shown) {
        if (s_p.rc == rc && s_p.mouse) give_back(false);
        return;
    }

    const ULONGLONG now = GetTickCount64();
    g_last_rc_ms.store(now, std::memory_order_relaxed);

    static int dbg = -1;
    if (dbg < 0) dbg = env_int("GT6_MOUSE_POINTER_DBG", 0);
    if (dbg >= 2) {
        static thread_local Rect previous = {};
        static thread_local unsigned changes = 0;
        const Rect current = read_rect(p);
        if (changes < 128 && rect_valid(current) && !rect_same(previous, current)) {
            float canvas_w, canvas_h;
            read_ui_canvas(canvas_w, canvas_h);
            fprintf(stderr, "[gt6-mouse] focus %llu rc=%08X canvas=%.0fx%.0f rect=%.1f,%.1f-%.1f,%.1f\n",
                    now, rc, canvas_w, canvas_h, current.x0, current.y0, current.x1, current.y1);
            previous = current;
            ++changes;
        }
    }

    HWND game = (HWND)g_hwnd.load(std::memory_order_relaxed);
    if (!game) {
        HWND fgw = GetForegroundWindow();
        DWORD pid = 0;
        if (fgw && GetWindowThreadProcessId(fgw, &pid) && pid == GetCurrentProcessId()) {
            game = fgw;
            g_hwnd.store(game, std::memory_order_relaxed);
        }
    }

    const bool fg = game && (GetForegroundWindow() == game);
    const bool menu_up = g_menu_open.load(std::memory_order_relaxed) != 0;
    if (!fg || menu_up) {
        if (s_p.mouse) give_back(false);
        s_p.last_pos = {-1, -1};
        s_p.lb = s_p.rb = false;
        return;
    }

    /* Rate-limit state transitions to ~60-120 Hz if multiple contexts update per frame,
     * while still keeping the owned context pinned under the cursor on every draw call. */
    if (s_p.rc != rc) {
        if (s_p.freed && s_p.freed != rc) give_back(false);
        s_p.rc = rc;
    }

    POINT cp;
    RECT cr;
    if (!GetCursorPos(&cp) || !ScreenToClient(game, &cp) || !GetClientRect(game, &cr)) return;
    const int W = cr.right - cr.left, H = cr.bottom - cr.top;
    if (W <= 0 || H <= 0) return;

    float ui_w = 1920.f, ui_h = 1080.f;
    read_ui_canvas(ui_w, ui_h);
    const gt6_mouse_focus::ClientToUiResult mapped = gt6_mouse_focus::gt6_mouse_map_client_to_ui(
        static_cast<float>(cp.x), static_cast<float>(cp.y),
        W, H, ui_w, ui_h, rsx_live_draw_present_aspect_milli);
    const bool inside = cp.x >= 0 && cp.y >= 0 && cp.x < W && cp.y < H && mapped.inside_picture;
    const float ux = mapped.ux;
    const float uy = mapped.uy;
    const bool swap = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    const bool lb = inside && ((GetAsyncKeyState(swap ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0);
    const bool rb = inside && ((GetAsyncKeyState(swap ? VK_LBUTTON : VK_RBUTTON) & 0x8000) != 0);

    const bool moved = s_p.last_pos.x >= 0 && (abs(cp.x - s_p.last_pos.x) + abs(cp.y - s_p.last_pos.y)) >= 2;
    const float step_dx = s_p.last_pos.x >= 0 ? static_cast<float>(cp.x - s_p.last_pos.x) : 0.f;
    const float step_dy = s_p.last_pos.y >= 0 ? static_cast<float>(cp.y - s_p.last_pos.y) : 0.f;
    s_p.last_pos = cp;
    const bool l_down = lb && !s_p.lb;
    const bool r_down = rb && !s_p.rb;
    s_p.lb = lb;
    s_p.rb = rb;

    /* Any physical controller or keyboard button hands the arrow back to the focused widget. */
    const uint32_t phys = g_phys_btns.load(std::memory_order_relaxed);
    if (gt6_mouse_focus::physical_controls_focus(mouse_pad_arbitration_on(), s_p.mouse, phys)) {
        if (s_p.mouse) {
            if (dbg) fprintf(stderr, "[gt6-mouse] %llu pad %04X -> back to focus\n", now, phys & 0xFFFFu);
            give_back(true);
        }
        return;
    }

    if ((moved && inside) || ((l_down || r_down) && inside)) {
        if (!s_p.mouse && dbg) fprintf(stderr, "[gt6-mouse] %llu mouse owns rc %08X\n", now, rc);
        s_p.mouse = true;
        if (moved) {
            const uint64_t dt_ms = (s_p.last_move && now >= s_p.last_move)
                ? static_cast<uint64_t>(now - s_p.last_move) : 1000ull;
            s_p.last_move = now;
            s_p.taps = 0;
            s_p.move_dx = step_dx;
            s_p.move_dy = step_dy;
            const auto intent = gt6_mouse_focus::update_motion_intent0232(
                {s_p.vel_x, s_p.vel_y}, step_dx, step_dy, dt_ms, submenu_mouse232());
            s_p.vel_x = intent.vx;
            s_p.vel_y = intent.vy;
            if (s_p.blocked && !s_p.tap) {
                const float check_mx = submenu_mouse232() ? s_p.vel_x : step_dx;
                const float check_my = submenu_mouse232() ? s_p.vel_y : step_dy;
                const Rect cur = navigation_rect(p, ui_w, ui_h, check_mx, check_my);
                if (rect_valid(cur, ui_w, ui_h) && want_dir(cur, ux, uy, 0.f) == 0) {
                    s_p.blocked = 0;
                } else {
                    if ((s_p.blocked & 0x3u) && fabsf(ux - s_p.settle_x) > 24.f)
                        s_p.blocked &= ~0x3u;
                    if ((s_p.blocked & 0xCu) && fabsf(uy - s_p.settle_y) > 24.f)
                        s_p.blocked &= ~0xCu;
                }
            }
        }
    }
    cursor_hidden(game, s_p.mouse);
    if (!s_p.mouse) return;

    /* Pin GT6's menu arrow under the PC cursor (target + drawn spring positions). */
    s_p.freed = rc;
    s_p.ux = ux;
    s_p.uy = uy;
    if (fabsf(bef(p + kOffTgtX) - ux) > 0.25f || fabsf(bef(p + kOffTgtY) - uy) > 0.25f ||
        fabsf(bef(p + kOffDrawnX) - ux) > 0.25f || fabsf(bef(p + kOffDrawnY) - uy) > 0.25f) {
        wbef(p + kOffTgtX, ux);
        wbef(p + kOffTgtY, uy);
        wbef(p + kOffDrawnX, ux);
        wbef(p + kOffDrawnY, uy);
        p[kOffSpring] = 1;
    }

    bool myhome_label = false;
    const bool submenu232 = submenu_mouse232();
    const bool clicking = l_down || s_p.click_until != 0;
    const float mx = submenu232 ? s_p.vel_x : s_p.move_dx;
    const float my = submenu232 ? s_p.vel_y : s_p.move_dy;
    const Rect raw = read_rect(p);
    const bool keep_click_bounds = submenu232 && clicking &&
        rect_valid(raw, ui_w, ui_h) && want_dir(raw, ux, uy, 48.f) == 0;
    const float nav_mx = (clicking && !keep_click_bounds) ? 0.f : mx;
    const float nav_my = (clicking && !keep_click_bounds) ? 0.f : my;
    const Rect r = navigation_rect(p, ui_w, ui_h, nav_mx, nav_my, &myhome_label);
    const Rect hit_rect = myhome_label ? r : raw;
    if (r_down) {
        s_p.click_until = 0;
        if (!s_p.tap) {
            s_p.tap = kCircle;
            s_p.tap_release = now + 60;
            s_p.tap_settle = now + 140;
            s_p.tap_from = r;
            s_p.tap_from_raw = raw;
            set_inject_bits(kCircle);
            if (dbg) fprintf(stderr, "[gt6-mouse] %llu right click -> Circle\n", now);
        }
        return;
    }
    if (l_down) s_p.click_until = now + 1000;

    if (s_p.tap) {
        if (now < s_p.tap_release) {
            /* A new focused widget already contains the cursor. Do not send a
             * second direction report into that widget. Keep the original
             * settle window, click buttons and explicit step-back intact. */
            static const bool stop_at_focus = env_int("GT6_MOUSE_FOCUS_0198", 1) != 0;
            const bool focus_changed = submenu232
                ? !rect_same(raw, s_p.tap_from_raw)
                : !rect_same(r, s_p.tap_from);
            if (stop_at_focus && !s_p.returning && (s_p.tap & (kLeft | kRight | kUp | kDown)) &&
                rect_valid(r, ui_w, ui_h) && focus_changed && want_dir(r, ux, uy, 0.f) == 0 &&
                g_inject.load(std::memory_order_acquire) == s_p.tap) {
                set_inject_bits(0u);
                if (dbg) fprintf(stderr, "[gt6-mouse] %llu arrived dir %d -> release\n", now, s_p.last_dir);
            }
            return;
        }
        set_inject_bits(0u);
        if (now < s_p.tap_settle) return;
        const uint32_t was = s_p.tap;
        s_p.tap = 0;
        if (was == kCross || was == kCircle) {
            s_p.blocked = 0xFu;
            s_p.settle_x = ux;
            s_p.settle_y = uy;
            return;
        }
        const Rect raw2 = read_rect(p);
        const Rect r2 = navigation_rect(p, ui_w, ui_h, nav_mx, nav_my);
        // A transient empty widget has no direction or distance. An invalid
        // box must not turn a completed tap into an opposite pad injection.
        static const bool valid_settle = env_int("GT6_MOUSE_SETTLE_0198", 1) != 0;
        if (valid_settle && !rect_valid(r2, ui_w, ui_h)) {
            s_p.returning = false;
            s_p.blocked = 0;
            return;
        }
        const unsigned axis_bits = abs(s_p.last_dir) == 1 ? 0x3u : 0xCu;
        const bool same_widget = submenu232
            ? rect_same(raw2, s_p.tap_from_raw)
            : rect_same(r2, s_p.tap_from);
        if (same_widget) {
            s_p.blocked |= s_p.returning ? axis_bits : dir_bit(s_p.last_dir);
            s_p.returning = false;
            s_p.settle_x = ux;
            s_p.settle_y = uy;
            if (dbg) fprintf(stderr, "[gt6-mouse] %llu dir %d no change -> settled\n", now, s_p.last_dir);
            return;
        }
        if (s_p.returning) {
            s_p.returning = false;
            s_p.blocked |= axis_bits;
            s_p.settle_x = ux;
            s_p.settle_y = uy;
            return;
        }
        if (want_dir_axis(r2, ux, uy, 0.f, abs(s_p.last_dir)) == -s_p.last_dir) {
            s_p.blocked |= axis_bits;
            s_p.settle_x = ux;
            s_p.settle_y = uy;
            const Rect cmp_from = submenu232 ? s_p.tap_from_raw : s_p.tap_from;
            const Rect cmp_now  = submenu232 ? raw2 : r2;
            if (rect_dist(cmp_from, ux, uy) < rect_dist(cmp_now, ux, uy)) {
                s_p.returning = true;
                s_p.tap = dir_button(-s_p.last_dir);
                s_p.tap_from = r2;
                s_p.tap_from_raw = raw2;
                s_p.tap_release = now + 50;
                s_p.tap_settle = now + 130;
                set_inject_bits(s_p.tap);
            }
            if (dbg) fprintf(stderr, "[gt6-mouse] %llu dir %d passed%s\n", now, s_p.last_dir, s_p.returning ? " (step back)" : "");
        }
        return;
    }

    if (!rect_valid(r, ui_w, ui_h)) {
        if (s_p.click_until) {
            s_p.click_until = 0;
            s_p.tap = kCross;
            s_p.tap_release = now + 60;
            s_p.tap_settle = now + 140;
            set_inject_bits(kCross);
        }
        return;
    }

    static const bool horizontal225 = env_int("GT6_MOUSE_HORIZ_0225", 1) != 0;
    const int d = gt6_mouse_focus::choose_step_dir(
        r.x0, r.y0, r.x1, r.y1, ux, uy, 24.f, mx, my, horizontal225);
    if (s_p.click_until) {
        if (now >= s_p.click_until) s_p.click_until = 0;
        else if (d == 0 || s_p.blocked == 0xFu || (s_p.blocked & dir_bit(d))) {
            s_p.click_until = 0;
            const bool in_gutter = myhome_label && ux > 546.f * ui_w / 1920.f;
            if (!in_gutter && want_dir(hit_rect, ux, uy, 48.f) == 0) {
                s_p.tap = kCross;
                s_p.tap_release = now + 60;
                s_p.tap_settle = now + 140;
                s_p.tap_from = r;
                s_p.tap_from_raw = raw;
                set_inject_bits(kCross);
                if (dbg) fprintf(stderr, "[gt6-mouse] %llu left click -> Cross on %.0f,%.0f-%.0f,%.0f\n",
                                 now, r.x0, r.y0, r.x1, r.y1);
            }
            return;
        }
    }

    if (d == 0 || s_p.taps >= 24) return;
    int go = d;
    if (s_p.blocked & dir_bit(go)) {
        if (gt6_mouse_focus::hold_blocked_horizontal(horizontal225, go, mx,
                                                    my, s_p.click_until != 0)) return;
        if (gt6_mouse_focus::hold_blocked_vertical229(general_mouse229() && !myhome_label, go,
                                                      mx, my, clicking)) return;
        go = want_dir_axis(r, ux, uy, 24.f, abs(d) == 1 ? 2 : 1);
        if (!go || (s_p.blocked & dir_bit(go))) return;
        if (!gt6_mouse_focus::allow_blocked_perp_fallback0232(
                submenu232 && !myhome_label, d, go, mx, my, clicking)) return;
    } else {
        const uint64_t idle_ms = (s_p.last_move && now >= s_p.last_move)
            ? static_cast<uint64_t>(now - s_p.last_move) : 1000ull;
        if (gt6_mouse_focus::suppress_cross_axis_sweep0232(
                submenu232 && !myhome_label, clicking, idle_ms,
                r.x0, r.y0, r.x1, r.y1, ux, uy, 24.f, go, mx, my)) return;
    }
    if (now - s_p.last_move > 1500 && !s_p.click_until) return;
    s_p.tap = dir_button(go);
    s_p.last_dir = go;
    s_p.taps++;
    s_p.tap_from = r;
    s_p.tap_from_raw = raw;
    s_p.tap_release = now + 50;
    s_p.tap_settle = now + 130;
    set_inject_bits(s_p.tap);
    if (dbg) fprintf(stderr, "[gt6-mouse] %llu tap dir %d for %.0f,%.0f rect %.0f,%.0f-%.0f,%.0f\n",
                     now, go, ux, uy, r.x0, r.y0, r.x1, r.y1);
}

extern "C" void gt6_mouse_on_pad_get(uint32_t port, int32_t rc, uint32_t buf_ea) {
    if (port != 0u || !vm_base) return;
    const bool arbitrate_pad = mouse_pad_arbitration_on();
    if (rc != 0) {
        if (arbitrate_pad) g_phys_btns.store(0u, std::memory_order_relaxed);
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const uint64_t last_rc = g_last_rc_ms.load(std::memory_order_relaxed);
    const bool stale = (last_rc == 0u) || (now > last_rc + 300u);
    const bool menu_up = g_menu_open.load(std::memory_order_relaxed) != 0;
    const bool inactive = stale || menu_up || !mouse_feature_on();

    if (inactive) {
        if (g_inject.load(std::memory_order_relaxed) != 0u)
            g_inject.store(0u, std::memory_order_release);
        if (stale && s_p.mouse) {
            s_p.mouse = false;
            cursor_hidden((HWND)g_hwnd.load(std::memory_order_relaxed), false);
        }
        if (!arbitrate_pad) return;
    }

    if (!probe_rw(buf_ea, 0x38u)) return;
    uint8_t* p = vm_base + buf_ea;
    const int32_t len = (int32_t)be32(p + 0x00u);
    static const bool preserve_report = env_int("GT6_MOUSE_REPORT_0198", 1) != 0;
    const uint32_t mode_len = preserve_report
        ? gt6_mouse_focus::pad_report_length(be16(p + 0x04u), be16(p + 0x06u)) : 0u;
    const uint32_t report_len = len == 0 || len == static_cast<int32_t>(mode_len) ? mode_len : 0u;

    uint32_t raw_buttons = 0u;
    if (len > 0) {
        const uint16_t b1 = be16(p + 0x06u);
        if ((b1 >> 4) == 7u) g_last_pad_type.store(b1, std::memory_order_relaxed);
        const uint32_t d1 = be16(p + 0x08u) & 0xFFu;
        const uint32_t d2 = be16(p + 0x0Au) & 0xFFu;
        raw_buttons = d1 | (d2 << 8);
    }
    const uint32_t physical = gt6_mouse_focus::physical_buttons(
        arbitrate_pad, len, raw_buttons, g_phys_btns.load(std::memory_order_relaxed));
    g_phys_btns.store(physical, std::memory_order_relaxed);
    if (inactive) return;
    if (arbitrate_pad && physical != 0u) {
        set_inject_bits(0u);
        return;
    }

    const uint32_t inj = g_inject.load(std::memory_order_acquire);
    if (!inj) {
        const uint32_t rel = g_release_pulses.load(std::memory_order_acquire);
        if (rel > 0u) {
            g_release_pulses.store(rel - 1u, std::memory_order_release);
            if (len == 0 && report_len != 0u) {
                wbe32(p + 0x00u, report_len);
            } else if (len <= 0) {
                wbe32(p + 0x00u, 24u);
                wbe16(p + 0x04u, 0u);
                wbe16(p + 0x06u, g_last_pad_type.load(std::memory_order_relaxed));
                wbe16(p + 0x08u, 0u);
                wbe16(p + 0x0Au, 0u);
                wbe16(p + 0x0Cu, 128u);
                wbe16(p + 0x0Eu, 128u);
                wbe16(p + 0x10u, 128u);
                wbe16(p + 0x12u, 128u);
                memset(p + 0x14u, 0, 24);
            }
        }
        return;
    }

    if (len == 0 && report_len != 0u) {
        wbe32(p + 0x00u, report_len);
    } else if (len <= 0) {
        wbe32(p + 0x00u, 24u);
        wbe16(p + 0x04u, 0u);
        wbe16(p + 0x06u, g_last_pad_type.load(std::memory_order_relaxed));
        wbe16(p + 0x08u, 0u);
        wbe16(p + 0x0Au, 0u);
        wbe16(p + 0x0Cu, 128u);
        wbe16(p + 0x0Eu, 128u);
        wbe16(p + 0x10u, 128u);
        wbe16(p + 0x12u, 128u);
        memset(p + 0x14u, 0, 24);
    }
    const uint16_t raw_d1 = be16(p + 0x08u);
    const uint16_t raw_d2 = be16(p + 0x0Au);
    const uint16_t d1 = (uint16_t)(raw_d1 | (inj & 0xFFu));
    const uint16_t d2 = (uint16_t)(raw_d2 | ((inj >> 8) & 0xFFu));
    wbe16(p + 0x08u, d1);
    wbe16(p + 0x0Au, d2);

    /* The default report has no pressure channels. */
    if (report_len == 8u) return;
    /* Fill matching pressure-sensitive channels (GT6 uses press mode). */
    const uint32_t real_buttons = (raw_d1 & 0xFFu) | ((raw_d2 & 0xFFu) << 8);
    const uint32_t synth_pressure = report_len != 0u ? inj & ~real_buttons : inj;
    if (synth_pressure & kRight)  wbe16(p + 0x14u, 255u);
    if (synth_pressure & kLeft)   wbe16(p + 0x16u, 255u);
    if (synth_pressure & kUp)     wbe16(p + 0x18u, 255u);
    if (synth_pressure & kDown)   wbe16(p + 0x1Au, 255u);
    if (synth_pressure & kCircle) wbe16(p + 0x1Eu, 255u);
    if (synth_pressure & kCross)  wbe16(p + 0x20u, 255u);
}
