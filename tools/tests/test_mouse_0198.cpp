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
static HWND WINAPI foreground198() { return (HWND)(uintptr_t)1; }
static ULONGLONG WINAPI time198() { return tick198; }
static BOOL WINAPI cursor198(LPPOINT p) { *p=pt198; return TRUE; }
static BOOL WINAPI client198(HWND, LPPOINT) { return TRUE; }
static BOOL WINAPI rect198(HWND, LPRECT r) { *r={0,0,1920,1080}; return TRUE; }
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
    constexpr uint32_t lengths[] = {8u, 24u, 28u, 0u};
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

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "report") == 0) return test_reports(argc == 2);
    vm_base=guest;
    gt6_mouse_set_hwnd(foreground198());
    if (_putenv_s("GT6_MOUSE_HIDE_CURSOR","0") || _putenv_s("GT6_MOUSE_POINTER","1")) return 1;
    if(argc == 2 && !strcmp(argv[1],"centre"))
        return centre198(!getenv("GT6_MOUSE_FOCUS_0198") || strcmp(getenv("GT6_MOUSE_FOCUS_0198"),"0"));
    if (argc == 2 && strcmp(argv[1], "invalid") == 0) return invalid_settle198();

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
    return 0;
}
