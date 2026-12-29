#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
// Drive the real menu/pad hooks without interacting with the desktop.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <initializer_list>
#include <stdlib.h>
#include <string.h>

static ULONGLONG tick198 = 10000;
static POINT pt198 = {960, 540};
static RECT cr198 = {0, 0, 1920, 1080};
static HWND WINAPI foreground198() { return (HWND)(uintptr_t)1; }
static ULONGLONG WINAPI time198() { return tick198; }
static BOOL WINAPI cursor198(LPPOINT p) { *p=pt198; return TRUE; }
static BOOL WINAPI client198(HWND, LPPOINT) { return TRUE; }
static BOOL WINAPI rect198(HWND, LPRECT r) { *r=cr198; return TRUE; }
static SHORT WINAPI keys198(int) { return 0; }
static int WINAPI swap198(int) { return 0; }
#define GetForegroundWindow foreground198
#define GetTickCount64 time198
#define GetCursorPos cursor198
#define ScreenToClient client198
#define GetClientRect rect198
#define GetAsyncKeyState keys198
#define GetSystemMetrics swap198
#include "../../src/gt6_mouse.cpp"

extern "C" {
uint8_t* vm_base = nullptr;
int rsx_live_draw_present_aspect_milli = 0;
}
static constexpr uint32_t pad_ea = 0x10000u, rc_ea = 0x10100u;
static uint8_t guest[rc_ea + 0x304u];
static void show198(float x, float y) {
    uint8_t* p = guest + rc_ea;
    wbe32(p,kRcVtablePs3);
    p[kOffShown0]=p[kOffShown1]=1;
    wbef(p+kOffRectX0,x-55.f); wbef(p+kOffRectY0,y-55.f);
    wbef(p+kOffRectX1,x+55.f); wbef(p+kOffRectY1,y+55.f);
    gt6_mouse_on_rc(rc_ea);
}
static unsigned report198(int len) {
    uint8_t* p = guest + pad_ea;
    memset(p,0,0x38);
    wbe32(p,(uint32_t)len);
    gt6_mouse_on_pad_get(0,0,pad_ea);
    return be16(p+8);
}
static int centre198(bool enabled) {
    const int vec[][2]={{1,0},{-1,0},{0,1},{0,-1}};
    const unsigned bits[]={kRight,kLeft,kDown,kUp};
    for (unsigned j=0;j<4;j++) for(int fresh : {0,24}) {
        s_p=MouseState{};
        g_inject.store(0);
        g_release_pulses.store(0);
        g_phys_btns.store(0);
        pt198={960,540};
        tick198+=500;
        show198(960,540);
        pt198.x+=vec[j][0]*200;
        pt198.y+=vec[j][1]*200;
        tick198+=16;
        show198(960,540);
        if(report198(fresh)!=bits[j]) return 10;
        tick198+=5;
        show198(960,540);
        if(report198(fresh)!=bits[j]) return 11;
        tick198+=11;
        show198((float)pt198.x,(float)pt198.y);
        if(report198(fresh)!=(enabled ? 0u : bits[j])) return 12;
        tick198+=140;
        show198((float)pt198.x,(float)pt198.y);
        if(report198(fresh)!=0 || s_p.returning) return 13;
        // An unrelated click must stay down for the ordinary click interval.
        s_p.tap=kCross;
        s_p.tap_release=tick198+55;
        s_p.tap_settle=tick198+140;
        set_inject_bits(kCross);
        show198((float)pt198.x,(float)pt198.y);
        if(g_inject.load()!=kCross) return 14;
    }
    puts("CENTRE directions=4 report_modes=2 click_preserved=8");
    return 0;
}

static int invalid_settle198() {
    if (_putenv_s("GT6_MOUSE_PAD_ARBITRATION", "0") != 0) return 1;
    for (bool horizontal : {true, false}) {
        const unsigned forward = horizontal ? kLeft : kUp;
        const unsigned reverse = horizontal ? kRight : kDown;
        for (int packet_len : {0, 24}) {
            for (bool invalid : {true, false}) {
                s_p = MouseState{};
                g_inject.store(0);
                g_release_pulses.store(0);
                g_phys_btns.store(0);
                pt198 = {960, 540};
                tick198 += 500;
                show198(960, 540);
                if (horizontal) pt198.x -= 200;
                else pt198.y -= 200;
                tick198 += 16;
                show198(960, 540);
                if (report198(packet_len) != forward) return 2;
                tick198 += 130;
                if (!invalid) {
                    show198(horizontal ? 540.f : 960.f, horizontal ? 540.f : 120.f);
                    if (report198(packet_len) != reverse || !s_p.returning) return 4;
                    continue;
                }

                uint8_t* const context = guest + rc_ea;
                memset(context + kOffRectX0, 0, 4u * sizeof(float));
                gt6_mouse_on_rc(rc_ea);
                const unsigned invalid_report = report198(packet_len);
                if (invalid_report == reverse) return 3;
                if (invalid_report != 0 || s_p.returning) return 5;

                tick198 += 150;
                const float x = static_cast<float>(pt198.x);
                const float y = static_cast<float>(pt198.y);
                show198(x, y);
                if (report198(packet_len) != 0) return 6;
                if (horizontal) pt198.x -= 200;
                else pt198.y -= 200;
                tick198 += 16;
                show198(x, y);
                if (report198(packet_len) != forward) return 7;
            }
        }
    }
    puts("INVALID_SETTLE directions=2 report_modes=2 recovered=4 valid_reverse=4");
    return 0;
}

static int test_reports(bool enabled) {
    if (_putenv_s("GT6_MOUSE_REPORT_0198", enabled ? "1" : "0") != 0 ||
        _putenv_s("GT6_MOUSE_PAD_ARBITRATION", "0") != 0 ||
        _putenv_s("GT6_MOUSE_POINTER", "1") != 0)
        return 10;
    vm_base = guest;
    uint8_t* const pad = guest + pad_ea;
    constexpr uint16_t headers[] = {0x74u, 0x7Au, 0x7Cu, 0x7Eu};
    constexpr uint32_t lengths[] = {8u, 20u, 24u, 0u};
    for (unsigned i = 0; i < 4; ++i) {
        for (bool release : {false, true}) {
            const bool preserve = enabled && lengths[i] != 0u;
            memset(pad, 0, 0x3Cu);
            wbe16(pad + 0x06u, headers[i]);
            wbe16(pad + 0x08u, static_cast<uint16_t>(kLeft | kDown));
            wbe16(pad + 0x10u, 37u);
            wbe16(pad + 0x16u, 79u);
            wbe16(pad + 0x1Au, 41u);
            wbe16(pad + 0x2Cu, 693u);
            wbe16(pad + 0x32u, 721u);
            g_last_rc_ms.store(GetTickCount64(), std::memory_order_relaxed);
            set_inject_bits(kRight | kDown);
            if (release) set_inject_bits(0u);
            gt6_mouse_on_pad_get(0, 0, pad_ea);
            const uint32_t digital = (preserve ? kLeft | kDown : 0u) |
                                     (release ? 0u : kRight | kDown);
            const uint32_t right_pressure = release || (preserve && lengths[i] == 8u) ? 0u : 255u;
            const uint32_t down_pressure = preserve ? 41u : release ? 0u : 255u;
            if (be32(pad) != (preserve ? lengths[i] : 24u) ||
                be16(pad + 0x06u) != (preserve ? headers[i] : 0x7Cu) ||
                be16(pad + 0x08u) != digital ||
                be16(pad + 0x10u) != (preserve ? 37u : 128u) ||
                be16(pad + 0x14u) != right_pressure ||
                be16(pad + 0x16u) != (preserve ? 79u : 0u) ||
                be16(pad + 0x1Au) != down_pressure ||
                be16(pad + 0x2Cu) != 693u || be16(pad + 0x32u) != 721u) {
                fprintf(stderr, "report mismatch header %02X, release %d\n",
                        static_cast<unsigned>(headers[i]), static_cast<int>(release));
                return 11;
            }
        }
    }
    return 0;
}

static bool approx(float a, float b, float eps = 0.05f) {
    return fabsf(a - b) <= eps;
}

static int test_coord_mapping() {
    using gt6_mouse_focus::ClientToUiResult;
    using gt6_mouse_focus::gt6_mouse_map_client_to_ui;
    using gt6_mouse_focus::pad_report_length;

    // 1. pad_report_length matches cellPad.c:3171-3177
    if (pad_report_length(0u, 0x74u) != 8u ||
        pad_report_length(0u, 0x7Au) != 20u ||
        pad_report_length(0u, 0x7Cu) != 24u ||
        pad_report_length(0u, 0x7Eu) != 0u ||
        pad_report_length(1u, 0x7Au) != 0u) {
        fputs("pad_report_length mismatch\n", stderr);
        return 20;
    }

    // 2. 1440x1080 anamorphic UI canvas on 1920x1080 client: x=26.5% -> ux=381.6 (inside [86..410])
    {
        const ClientToUiResult r = gt6_mouse_map_client_to_ui(
            0.265f * 1920.f, 540.f, 1920, 1080, 1440.f, 1080.f, 0);
        if (!r.inside_picture || !approx(r.ux, 381.6f) || !approx(r.uy, 540.f) ||
            !(r.ux >= 86.f && r.ux <= 410.f)) {
            fprintf(stderr, "1440x1080 mapping failed: ux=%.2f uy=%.2f\n", r.ux, r.uy);
            return 21;
        }
    }

    // 3. 1280x720 UI canvas on 1920x1080 client
    {
        const ClientToUiResult r = gt6_mouse_map_client_to_ui(
            960.f, 540.f, 1920, 1080, 1280.f, 720.f, 0);
        const ClientToUiResult r2 = gt6_mouse_map_client_to_ui(
            480.f, 270.f, 1920, 1080, 1280.f, 720.f, 0);
        if (!r.inside_picture || !approx(r.ux, 640.f) || !approx(r.uy, 360.f) ||
            !r2.inside_picture || !approx(r2.ux, 320.f) || !approx(r2.uy, 180.f)) {
            fputs("1280x720 mapping failed\n", stderr);
            return 22;
        }
    }

    // 4. Pillarbox 2560x1080 (21:9) with default 16:9 aspect (bars [0..320) and [2240..2560))
    {
        const ClientToUiResult left_bar = gt6_mouse_map_client_to_ui(
            100.f, 540.f, 2560, 1080, 1920.f, 1080.f, 0);
        const ClientToUiResult center = gt6_mouse_map_client_to_ui(
            1280.f, 540.f, 2560, 1080, 1920.f, 1080.f, 0);
        const ClientToUiResult right_bar = gt6_mouse_map_client_to_ui(
            2400.f, 540.f, 2560, 1080, 1920.f, 1080.f, 0);
        const ClientToUiResult ultrawide_patch = gt6_mouse_map_client_to_ui(
            100.f, 540.f, 2560, 1080, 1920.f, 1080.f, 2333);
        if (left_bar.inside_picture || !approx(left_bar.ux, 0.f) ||
            !center.inside_picture || !approx(center.pic_x, 320.f) || !approx(center.pic_w, 1920.f) ||
            !approx(center.ux, 960.f) || !approx(center.uy, 540.f) ||
            right_bar.inside_picture || !approx(right_bar.ux, 1920.f) ||
            !ultrawide_patch.inside_picture || !approx(ultrawide_patch.pic_w, 2560.f)) {
            fputs("2560x1080 pillarbox mapping failed\n", stderr);
            return 23;
        }
    }

    // 5. Letterbox 1920x1200 (16:10) with default 16:9 aspect (bars [0..60) and [1140..1200))
    {
        const ClientToUiResult top_bar = gt6_mouse_map_client_to_ui(
            960.f, 30.f, 1920, 1200, 1920.f, 1080.f, 0);
        const ClientToUiResult center = gt6_mouse_map_client_to_ui(
            960.f, 600.f, 1920, 1200, 1920.f, 1080.f, 0);
        const ClientToUiResult bot_bar = gt6_mouse_map_client_to_ui(
            960.f, 1170.f, 1920, 1200, 1920.f, 1080.f, 0);
        if (top_bar.inside_picture || !approx(top_bar.uy, 0.f) ||
            !center.inside_picture || !approx(center.pic_y, 60.f) || !approx(center.pic_h, 1080.f) ||
            !approx(center.ux, 960.f) || !approx(center.uy, 540.f) ||
            bot_bar.inside_picture || !approx(bot_bar.uy, 1080.f)) {
            fputs("1920x1200 letterbox mapping failed\n", stderr);
            return 24;
        }
    }

    // 6. Live guest UI canvas read at 0x0166D380/84 through gt6_mouse_on_rc
    {
        uint8_t* const big_vm = static_cast<uint8_t*>(
            VirtualAlloc(nullptr, 0x01700000u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!big_vm) return 25;
        uint8_t* const saved_vm = vm_base;
        const MouseState saved_sp = s_p;
        const RECT saved_cr = cr198;
        const POINT saved_pt = pt198;
        const int saved_aspect = rsx_live_draw_present_aspect_milli;

        vm_base = big_vm;
        s_p = MouseState{};
        g_inject.store(0);
        g_release_pulses.store(0);
        g_phys_btns.store(0);
        cr198 = {0, 0, 1920, 1080};
        rsx_live_draw_present_aspect_milli = 0;

        wbef(big_vm + 0x0166D380u, 1080.f);
        wbef(big_vm + 0x0166D384u, 1440.f);
        uint8_t* p = big_vm + rc_ea;
        wbe32(p, kRcVtablePs3);
        p[kOffShown0] = p[kOffShown1] = 1;
        wbef(p + kOffRectX0, 86.f);  wbef(p + kOffRectY0, 200.f);
        wbef(p + kOffRectX1, 410.f); wbef(p + kOffRectY1, 320.f);

        pt198 = {200, 260};
        tick198 += 500;
        gt6_mouse_on_rc(rc_ea);
        pt198 = {509, 260}; // ~26.51% of 1920 -> 381.75 in 1440 canvas (inside [86..410])
        tick198 += 16;
        gt6_mouse_on_rc(rc_ea);

        const float got_x = bef(p + kOffTgtX);
        const bool ok = s_p.mouse && approx(got_x, 509.f * (1440.f / 1920.f), 0.1f) &&
                        got_x >= 86.f && got_x <= 410.f && g_inject.load() == 0u;

        vm_base = saved_vm;
        s_p = saved_sp;
        cr198 = saved_cr;
        pt198 = saved_pt;
        rsx_live_draw_present_aspect_milli = saved_aspect;
        VirtualFree(big_vm, 0, MEM_RELEASE);
        if (!ok) {
            fprintf(stderr, "live 1440x1080 guest read failed: got_x=%.2f\n", got_x);
            return 26;
        }
    }

    puts("COORD_MAPPING 1440x1080=ok 1280x720=ok 2560x1080=ok 1920x1200=ok pad_len=ok");
    return 0;
}

static void show_rect198(float x0, float y0, float x1, float y1) {
    uint8_t* p = guest + rc_ea;
    wbe32(p, kRcVtablePs3);
    p[kOffShown0] = p[kOffShown1] = 1;
    wbef(p + kOffRectX0, x0); wbef(p + kOffRectY0, y0);
    wbef(p + kOffRectX1, x1); wbef(p + kOffRectY1, y1);
    gt6_mouse_on_rc(rc_ea);
}

static int test_gap_no_ping_pong() {
    if (_putenv_s("GT6_MOUSE_PAD_ARBITRATION", "0") != 0 ||
        _putenv_s("GT6_MOUSE_POINTER", "1") != 0)
        return 30;
    uint8_t* const saved_vm = vm_base;
    const MouseState saved_sp = s_p;
    const RECT saved_cr = cr198;
    const POINT saved_pt = pt198;
    const int saved_aspect = rsx_live_draw_present_aspect_milli;

    vm_base = guest;
    cr198 = {0, 0, 1920, 1080};
    rsx_live_draw_present_aspect_milli = 0;
    s_p = MouseState{};
    g_inject.store(0);
    g_release_pulses.store(0);
    g_phys_btns.store(0);

    // Left column [86..380, 200..300], Right column [460..800, 200..300], cursor in gap x=418
    pt198 = {415, 250};
    tick198 += 500;
    show_rect198(86.f, 200.f, 380.f, 300.f);
    pt198 = {418, 250};
    tick198 += 16;
    show_rect198(86.f, 200.f, 380.f, 300.f);
    if (report198(0) != kRight) {
        fputs("gap test expected initial kRight\n", stderr);
        return 31;
    }

    // Overshoots onto Right column and steps back to Left column
    tick198 += 130;
    show_rect198(460.f, 200.f, 800.f, 300.f);
    if (report198(0) != kLeft || !s_p.returning) {
        fputs("gap test expected step-back kLeft\n", stderr);
        return 32;
    }
    tick198 += 130;
    show_rect198(86.f, 200.f, 380.f, 300.f);
    if (report198(0) != 0 || (s_p.blocked & 0x3u) == 0u) {
        fputs("gap test expected horizontal axis blocked after return\n", stderr);
        return 33;
    }

    // Move vertically >24px along the same horizontal gap: horizontal axis MUST stay blocked (no ping-pong!)
    pt198 = {418, 290};
    tick198 += 16;
    show_rect198(86.f, 200.f, 380.f, 300.f);
    if (report198(0) != 0 || (s_p.blocked & 0x3u) == 0u) {
        fputs("vertical movement in horizontal gap cleared horizontal block (ping-pong!)\n", stderr);
        return 34;
    }

    // Moving further down onto next row triggers kDown, never kRight
    pt198 = {418, 330};
    tick198 += 16;
    show_rect198(86.f, 200.f, 380.f, 300.f);
    if (report198(0) != kDown) {
        fputs("expected vertical kDown fallback along blocked horizontal gap\n", stderr);
        return 35;
    }
    tick198 += 130;
    show_rect198(86.f, 320.f, 380.f, 420.f);
    if (report198(0) != 0 || (s_p.blocked & 0x3u) == 0u) {
        fputs("landing on next row in gap should retain horizontal block\n", stderr);
        return 36;
    }

    // Moving back inside the widget clears blocked
    pt198 = {350, 350};
    tick198 += 16;
    show_rect198(86.f, 320.f, 380.f, 420.f);
    if (s_p.blocked != 0u) {
        fputs("moving back inside widget did not clear blocked\n", stderr);
        return 37;
    }

    vm_base = saved_vm;
    s_p = saved_sp;
    cr198 = saved_cr;
    pt198 = saved_pt;
    rsx_live_draw_present_aspect_milli = saved_aspect;
    puts("GAP_NO_PING_PONG vertical_preserve=ok down_fallback=ok widget_reenter_clear=ok");
    return 0;
}

static int test_vertical_column_move() {
    if (_putenv_s("GT6_MOUSE_PAD_ARBITRATION", "0") != 0 ||
        _putenv_s("GT6_MOUSE_POINTER", "1") != 0)
        return 40;
    // Direct helper check: when outside on both axes and moving predominantly
    // vertically, choose_step_dir MUST pick vertical instead of jumping column.
    if (gt6_mouse_focus::choose_step_dir(86.f, 200.f, 380.f, 300.f,
                                         418.f, 330.f, 24.f, 0.f, 80.f) != 2 ||
        gt6_mouse_focus::choose_step_dir(86.f, 200.f, 380.f, 300.f,
                                         418.f, 170.f, 24.f, 0.f, -80.f) != -2 ||
        gt6_mouse_focus::choose_step_dir(86.f, 200.f, 380.f, 300.f,
                                         418.f, 330.f, 24.f, 80.f, 0.f) != 1 ||
        gt6_mouse_focus::choose_step_dir(86.f, 200.f, 380.f, 300.f,
                                         48.f, 330.f, 24.f, -2.f, 40.f) != 2) {
        fputs("choose_step_dir vertical preference mismatch\n", stderr);
        return 41;
    }

    uint8_t* const saved_vm = vm_base;
    const MouseState saved_sp = s_p;
    const RECT saved_cr = cr198;
    const POINT saved_pt = pt198;
    const int saved_aspect = rsx_live_draw_present_aspect_milli;

    vm_base = guest;
    cr198 = {0, 0, 1920, 1080};
    rsx_live_draw_present_aspect_milli = 0;
    s_p = MouseState{};
    g_inject.store(0);
    g_release_pulses.store(0);
    g_phys_btns.store(0);

    // Start on row 1 left column [86..380, 200..300] at x=418 (past x1+24=404).
    // Moving purely vertically down to y=330 (|dx|=38 > |dy|=30 from rect edge)
    // previously injected kRight into the neighboring column; it MUST inject kDown.
    pt198 = {418, 250};
    tick198 += 500;
    show_rect198(86.f, 200.f, 380.f, 300.f);
    pt198 = {418, 330};
    tick198 += 16;
    show_rect198(86.f, 200.f, 380.f, 300.f);
    if (report198(0) != kDown) {
        fputs("vertical move along column edge jumped horizontally\n", stderr);
        return 42;
    }

    vm_base = saved_vm;
    s_p = saved_sp;
    cr198 = saved_cr;
    pt198 = saved_pt;
    rsx_live_draw_present_aspect_milli = saved_aspect;
    puts("VERTICAL_COLUMN_MOVE down_preferred=ok up_preferred=ok horiz_preserved=ok");
    return 0;
}

static int test_submenu_0232() {
    if (_putenv_s("GT6_MOUSE_PAD_ARBITRATION", "0") != 0 ||
        _putenv_s("GT6_MOUSE_POINTER", "1") != 0 ||
        _putenv_s("GT6_MOUSE_SUBMENU_0232", "1") != 0)
        return 50;

    uint8_t* const saved_vm = vm_base;
    const MouseState saved_sp = s_p;
    const RECT saved_cr = cr198;
    const POINT saved_pt = pt198;
    const int saved_aspect = rsx_live_draw_present_aspect_milli;

    vm_base = guest;
    cr198 = {0, 0, 1920, 1080};
    rsx_live_draw_present_aspect_milli = 0;

    // Case 1: Garage -> Car Settings compact category icon [100..160, 220..280].
    // Tap kDown at bottom of list; pointer twitches +2px horizontally during settle.
    // Raw tap_from_raw must still detect no widget change and block kDown instead of
    // clearing/jumping horizontally!
    s_p = MouseState{};
    g_inject.store(0);
    g_release_pulses.store(0);
    g_phys_btns.store(0);
    pt198 = {130, 250};
    tick198 += 500;
    show_rect198(100.f, 220.f, 160.f, 280.f);
    pt198 = {130, 340};
    tick198 += 16;
    show_rect198(100.f, 220.f, 160.f, 280.f);
    if (report198(0) != kDown) {
        fputs("0232 case1 expected kDown\n", stderr);
        return 51;
    }
    // 2px horizontal tremor while waiting for settle on the SAME widget
    pt198 = {132, 340};
    tick198 += 130;
    show_rect198(100.f, 220.f, 160.f, 280.f);
    if (report198(0) != 0 || (s_p.blocked & dir_bit(2)) == 0u) {
        fputs("0232 case1 raw tap_from did not block unchanged compact widget\n", stderr);
        return 52;
    }

    // Case 2: Blocked vertical edge on Car Settings category [100..280, 220..270]
    // with pointer slightly right (x=330, y=180) and stopped: MUST NOT jump right!
    s_p = MouseState{};
    g_inject.store(0);
    g_release_pulses.store(0);
    g_phys_btns.store(0);
    pt198 = {330, 245};
    tick198 += 500;
    show_rect198(100.f, 220.f, 280.f, 270.f);
    pt198 = {330, 180};
    tick198 += 16;
    show_rect198(100.f, 220.f, 280.f, 270.f);
    if (report198(0) != kUp) {
        fputs("0232 case2 expected kUp\n", stderr);
        return 53;
    }
    tick198 += 130;
    show_rect198(100.f, 220.f, 280.f, 270.f); // kUp hits top of category list
    if (report198(0) != 0 || (s_p.blocked & dir_bit(-2)) == 0u) {
        fputs("0232 case2 expected kUp blocked\n", stderr);
        return 54;
    }
    // Next frame with no horizontal move: must NOT fall back to kRight!
    tick198 += 16;
    show_rect198(100.f, 220.f, 280.f, 270.f);
    if (report198(0) != 0) {
        fputs("0232 case2 blocked vertical edge jumped horizontally\n", stderr);
        return 55;
    }
    // Deliberate rightward move (+40px) unlocks horizontal navigation into right panel!
    pt198 = {370, 180};
    tick198 += 300;
    show_rect198(100.f, 220.f, 280.f, 270.f);
    if (report198(0) != kRight) {
        fputs("0232 case2 intentional rightward move did not step right\n", stderr);
        return 56;
    }

    // Case 3: Differently-sized vertical tiles (Car List / License):
    // sweeping down across narrow tile [100..280, 260..310] at x=330, y=285 with 2px
    // horizontal tremor MUST NOT jump kRight during active vertical sweep; pausing >150ms
    // lets stationary hover step right cleanly.
    s_p = MouseState{};
    g_inject.store(0);
    g_release_pulses.store(0);
    g_phys_btns.store(0);
    pt198 = {330, 240};
    tick198 += 500;
    show_rect198(100.f, 200.f, 380.f, 250.f);
    pt198 = {330, 262};
    tick198 += 16;
    show_rect198(100.f, 260.f, 280.f, 310.f);
    pt198 = {332, 285}; // vertical sweep + 2px tremor, now inside Y of narrower tile
    tick198 += 16;
    show_rect198(100.f, 260.f, 280.f, 310.f);
    if (report198(0) != 0) {
        fputs("0232 case3 active vertical sweep jumped sideways onto adjacent column\n", stderr);
        return 57;
    }
    // Pause > 150ms at (332, 285): now stationary hover may step right
    tick198 += 200;
    show_rect198(100.f, 260.f, 280.f, 310.f);
    if (report198(0) != kRight) {
        fputs("0232 case3 stationary hover after pause did not step right\n", stderr);
        return 58;
    }

    // Rollback check: GT6_MOUSE_SUBMENU_0232=0 restores immediate pre-0232 behavior
    if (_putenv_s("GT6_MOUSE_SUBMENU_0232", "0") != 0) return 59;
    s_p = MouseState{};
    g_inject.store(0);
    g_release_pulses.store(0);
    g_phys_btns.store(0);
    pt198 = {330, 240};
    tick198 += 500;
    show_rect198(100.f, 200.f, 380.f, 250.f);
    pt198 = {330, 285};
    tick198 += 16;
    show_rect198(100.f, 260.f, 280.f, 310.f);
    if (report198(0) != kRight) {
        fputs("0232 rollback did not restore pre-0232 immediate kRight\n", stderr);
        return 60;
    }
    (void)_putenv_s("GT6_MOUSE_SUBMENU_0232", "1");

    vm_base = saved_vm;
    s_p = saved_sp;
    cr198 = saved_cr;
    pt198 = saved_pt;
    rsx_live_draw_present_aspect_milli = saved_aspect;
    puts("SUBMENU_0232 raw_tap=ok blocked_hold=ok cross_axis_hold=ok rollback=ok");
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "report") == 0) return test_reports(argc == 2);
    vm_base=guest;
    gt6_mouse_set_hwnd(foreground198());
    if (_putenv_s("GT6_MOUSE_HIDE_CURSOR","0") || _putenv_s("GT6_MOUSE_POINTER","1")) return 1;
    if(argc == 2 && !strcmp(argv[1],"centre"))
        return centre198(!getenv("GT6_MOUSE_FOCUS_0198") || strcmp(getenv("GT6_MOUSE_FOCUS_0198"),"0"));
    if (argc == 2 && strcmp(argv[1], "invalid") == 0) return invalid_settle198();
    if (argc == 2 && strcmp(argv[1], "coord") == 0) return test_coord_mapping();
    if (argc == 2 && strcmp(argv[1], "gap") == 0) return test_gap_no_ping_pong();
    if (argc == 2 && strcmp(argv[1], "vert") == 0) return test_vertical_column_move();
    if (argc == 2 && strcmp(argv[1], "sub232") == 0) return test_submenu_0232();

    const bool enabled = argc == 1;
    if (_putenv_s("GT6_MOUSE_PAD_ARBITRATION", enabled ? "1" : "0") != 0 ||
        _putenv_s("GT6_MOUSE_POINTER", "1") != 0)
        return 1;

    uint8_t* const pad = guest + pad_ea;
    g_last_rc_ms.store(GetTickCount64(), std::memory_order_relaxed);

    wbe32(pad, 24u);
    wbe16(pad + 0x08u, static_cast<uint16_t>(kLeft));
    set_inject_bits(kRight);
    gt6_mouse_on_pad_get(0, 0, pad_ea);
    const uint32_t expected = enabled ? kLeft : kLeft | kRight;
    if (be16(pad + 0x08u) != expected) {
        fputs("physical Left collided with synthetic Right\n", stderr);
        return 2;
    }

    wbe32(pad, 0u);
    wbe16(pad + 0x08u, 0u);
    gt6_mouse_on_pad_get(0, 0, pad_ea);
    const uint32_t physical = g_phys_btns.load(std::memory_order_relaxed);
    if (physical != (enabled ? kLeft : 0u)) {
        fputs("no-report poll lost physical ownership or granted it in rollback mode\n", stderr);
        return 3;
    }

    wbe32(pad, 24u);
    wbe16(pad + 0x08u, 0u);
    gt6_mouse_on_pad_get(0, 0, pad_ea);
    if (g_phys_btns.load(std::memory_order_relaxed) != 0u) {
        fputs("physical release did not restore mouse eligibility\n", stderr);
        return 4;
    }

    g_last_rc_ms.store(0u, std::memory_order_relaxed);
    wbe32(pad, 24u);
    wbe16(pad + 0x08u, static_cast<uint16_t>(kLeft));
    gt6_mouse_on_pad_get(0, 0, pad_ea);
    if (g_phys_btns.load(std::memory_order_relaxed) != (enabled ? kLeft : 0u) ||
        be16(pad + 0x08u) != kLeft) {
        fputs("stale render context spoiled raw input or its tracking\n", stderr);
        return 5;
    }
    gt6_mouse_on_pad_get(0, -1, pad_ea);
    if (g_phys_btns.load(std::memory_order_relaxed) != 0u) {
        fputs("failed pad poll left stale physical ownership\n", stderr);
        return 6;
    }

    wbe32(guest + rc_ea, kRcVtablePs3);
    s_p.rc = s_p.freed = rc_ea;
    s_p.mouse = true;
    s_p.tap = kRight;
    set_inject_bits(kRight);
    gt6_mouse_on_rc(rc_ea);
    if (s_p.mouse || s_p.freed != 0u || g_inject.load(std::memory_order_relaxed) != 0u) {
        fputs("hidden owner did not relinquish mouse control\n", stderr);
        return 7;
    }

    if (enabled) {
        int rc = test_coord_mapping();
        if (rc != 0) return rc;
        rc = test_gap_no_ping_pong();
        if (rc != 0) return rc;
        rc = test_vertical_column_move();
        if (rc != 0) return rc;
        rc = test_submenu_0232();
        if (rc != 0) return rc;
    }
    return 0;
}
