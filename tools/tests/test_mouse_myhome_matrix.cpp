#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
// Parameterized matrix test for My Home mouse coordinate mapping and vertical
// sweep focus navigation (issue #94) across 1920x1080, 2560x1440, 3840x2160
// (both 16:9 fullscreen and aspect-mismatched/windowed) on the 1440x1080
// anamorphic UI canvas.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

#include "../../src/gt6_mouse_focus_0198.h"

using gt6_mouse_focus::ClientToUiResult;
using gt6_mouse_focus::choose_step_dir;
using gt6_mouse_focus::general_focus_bounds0229;
using gt6_mouse_focus::gt6_mouse_map_client_to_ui;
using gt6_mouse_focus::myhome_right226;

// These checks also run in syntax-only builds, without a window or game.
static_assert(myhome_right226(158,246,218,306,1920,1080,true) == 630.f, "Garage label");
static_assert(myhome_right226(158,354,218,414,1920,1080,true) == 630.f, "Gallery label");
static_assert(myhome_right226(158,462,218,522,1920,1080,true) == 630.f, "Status label");
static_assert(myhome_right226(158,894,218,954,1920,1080,true) == 218.f, "Unrelated row");
static_assert(myhome_right226(158,246,218,306,1920,1080,false) == 218.f, "Rollback");

struct ClientMode {
    const char* label;
    int width;
    int height;
    int aspect_milli;
    bool expect_bars;
};

static bool approx(float a, float b, float eps = 0.25f) {
    return std::fabs(a - b) <= eps;
}

int main() {
    constexpr float kUiW = 1440.0f;
    constexpr float kUiH = 1080.0f;
    constexpr float kBand = 24.0f;

    // My Home left column tile (in 1440x1080 UI canvas coordinates).
    constexpr float kColX0 = 86.0f;
    constexpr float kColX1 = 380.0f;
    constexpr float kRowY0 = 200.0f;
    constexpr float kRowY1 = 300.0f;

    const ClientMode modes[] = {
        {"1920x1080_16x9",       1920, 1080, 0, false},
        {"2560x1440_16x9",       2560, 1440, 0, false},
        {"3840x2160_16x9",       3840, 2160, 0, false},
        {"1920x1200_16x10_win",  1920, 1200, 0, true},
        {"2560x1080_21x9_win",   2560, 1080, 0, true},
        {"3840x1600_24x10_win",  3840, 1600, 0, true},
        {"2560x1600_16x10_win",  2560, 1600, 0, true},
        {"1600x900_16x9_win",    1600,  900, 0, false},
        {"1920x1080_fill_mode",  1920, 1080, -1, false},
        {"2560x1440_fill_mode",  2560, 1440, -1, false},
        {"3840x2160_fill_mode",  3840, 2160, -1, false},
    };

    int total_checks = 0;
    int total_fails = 0;

    for (const ClientMode& m : modes) {
        const ClientToUiResult center = gt6_mouse_map_client_to_ui(
            m.width * 0.5f, m.height * 0.5f, m.width, m.height, kUiW, kUiH, m.aspect_milli);
        ++total_checks;
        if (!center.inside_picture || !approx(center.ux, kUiW * 0.5f) || !approx(center.uy, kUiH * 0.5f)) {
            std::fprintf(stderr, "FAIL %s center: inside=%d ux=%.2f uy=%.2f\n",
                         m.label, static_cast<int>(center.inside_picture), center.ux, center.uy);
            ++total_fails;
            continue;
        }

        const bool has_bars = (center.pic_x > 0.5f) || (center.pic_y > 0.5f);
        ++total_checks;
        if (has_bars != m.expect_bars) {
            std::fprintf(stderr, "FAIL %s bars: got=%d expected=%d (pic=%.1f,%.1f %.1fx%.1f)\n",
                         m.label, static_cast<int>(has_bars), static_cast<int>(m.expect_bars),
                         center.pic_x, center.pic_y, center.pic_w, center.pic_h);
            ++total_fails;
            continue;
        }

        // Issue 94. In the 2560x1440 report the red strip is x=322..850.
        // Guest traces show the first three icon origins at (158,246/354/462)
        // on the 1920x1080 canvas. The remaining rows share the 108px pitch.
        for (int row = 0; row < 6; ++row) {
            const float y = 246.f + 108.f * row;
            const float right = myhome_right226(158,y,218,y+60,1920,1080,true);
            for (float report_x : {324.f, 480.f, 720.f, 850.f, 916.f}) {
                const auto q = gt6_mouse_map_client_to_ui(
                    center.pic_x + report_x / 2560.f * center.pic_w,
                    center.pic_y + (y+30.f) / 1080.f * center.pic_h,
                    m.width,m.height,1920,1080,m.aspect_milli);
                ++total_checks;
                if (!q.inside_picture || choose_step_dir(158,y,right,y+60,q.ux,q.uy,24,10,0,true)
                    != (report_x < 900.f ? 0 : 1)) ++total_fails;
            }
            ++total_checks;
            if (choose_step_dir(158,y,right,y+60,465,y+138,24,0,12,true)!=2 ||
                choose_step_dir(158,y,right,y+60,465,y-78,24,0,-12,true)!=-2 ||
                myhome_right226(158,y,218,y+60,1920,1080,false)!=218.f ||
                myhome_right226(170,y,230,y+60,1920,1080,true)!=230.f ||
                myhome_right226(158,y,218,y+90,1920,1080,true)!=218.f) ++total_fails;
        }

        // Convert UI gap point (x = 418, just past kColX1 + kBand = 404) back to client pixels.
        const float gap_ux = 418.0f;
        const float client_gap_x = center.pic_x + (gap_ux / kUiW) * center.pic_w;

        // Vertical downward sweep: from inside row to below row across 10 steps.
        const float start_uy = 250.0f;
        const float prev_client_y = center.pic_y + (start_uy / kUiH) * center.pic_h;
        for (int step = 1; step <= 10; ++step) {
            const float target_uy = 330.0f + static_cast<float>(step) * 20.0f;
            const float client_y = center.pic_y + (target_uy / kUiH) * center.pic_h;
            const ClientToUiResult r = gt6_mouse_map_client_to_ui(
                client_gap_x, client_y, m.width, m.height, kUiW, kUiH, m.aspect_milli);
            const float move_dy = client_y - prev_client_y;
            const int dir = choose_step_dir(kColX0, kRowY0, kColX1, kRowY1,
                                            r.ux, r.uy, kBand, 0.0f, move_dy);
            ++total_checks;
            if (!r.inside_picture || dir != 2) {
                std::fprintf(stderr,
                             "FAIL %s down step %d: dir=%d (expected 2), ux=%.2f uy=%.2f\n",
                             m.label, step, dir, r.ux, r.uy);
                ++total_fails;
            }
        }

        // Vertical upward sweep: from inside row to above row across 10 steps.
        for (int step = 1; step <= 10; ++step) {
            const float target_uy = 170.0f - static_cast<float>(step) * 12.0f;
            const float client_y = center.pic_y + (target_uy / kUiH) * center.pic_h;
            const ClientToUiResult r = gt6_mouse_map_client_to_ui(
                client_gap_x, client_y, m.width, m.height, kUiW, kUiH, m.aspect_milli);
            const float move_dy = client_y - prev_client_y;
            const int dir = choose_step_dir(kColX0, kRowY0, kColX1, kRowY1,
                                            r.ux, r.uy, kBand, 0.0f, move_dy);
            ++total_checks;
            if (!r.inside_picture || dir != -2) {
                std::fprintf(stderr,
                             "FAIL %s up step %d: dir=%d (expected -2), ux=%.2f uy=%.2f\n",
                             m.label, step, dir, r.ux, r.uy);
                ++total_fails;
            }
        }

        // Horizontal jump sanity: pure horizontal move from the same gap point must still pick +1.
        {
            const float target_uy = 330.0f;
            const float client_y = center.pic_y + (target_uy / kUiH) * center.pic_h;
            const ClientToUiResult r = gt6_mouse_map_client_to_ui(
                client_gap_x, client_y, m.width, m.height, kUiW, kUiH, m.aspect_milli);
            const int dir = choose_step_dir(kColX0, kRowY0, kColX1, kRowY1,
                                            r.ux, r.uy, kBand, 80.0f, 0.0f);
            ++total_checks;
            if (dir != 1) {
                std::fprintf(stderr, "FAIL %s horiz sanity: dir=%d (expected 1)\n", m.label, dir);
                ++total_fails;
            }
        }

        // Both outside. Geometric distance favours the wrong row in the old branch.
        struct Gap { float x,y,mx,my; int expected; };
        const Gap cases[] = {
            {410,362,80,0,1}, {410,140,60,-2,1}, {56,362,-80,0,-1}, {56,140,-60,2,-1},
            {410,362,0,80,2}, {410,140,2,-80,-2}, {410,362,0,0,2}, {410,362,4,4,2},
            {410,362,-80,0,2}, {200,250,80,0,0}, {200,362,80,0,2}, {410,250,0,60,1},
        };
        for (const Gap& t : cases) {
            const ClientToUiResult q = gt6_mouse_map_client_to_ui(
                center.pic_x + t.x / kUiW * center.pic_w,
                center.pic_y + t.y / kUiH * center.pic_h,
                m.width, m.height, kUiW, kUiH, m.aspect_milli);
            const int dir = choose_step_dir(kColX0,kRowY0,kColX1,kRowY1,q.ux,q.uy,kBand,t.mx,t.my,true);
            ++total_checks;
            if (!q.inside_picture || dir != t.expected) {
                ++total_fails;
                std::fprintf(stderr,"FAIL %s gap %.1f %.1f got %d wanted %d\n",m.label,t.x,t.y,dir,t.expected);
            }
        }

        // General compact-focus simulation. Each landing lies in the larger
        // semantic cell, while the outside point must still request one step.
        struct GeneralCase { const char* label; float dx,dy,inside_x,inside_y,out_x,out_y; int expected; };
        const GeneralCase general_cases[] = {
            {"horizontal-list", 20,0,170,150,220,150,1},
            {"horizontal-return", -20,0,90,150,40,150,-1},
            {"vertical-list", 0,20,130,194,130,240,2},
            {"vertical-return", 0,-20,130,110,130,60,-2},
            {"grid-diagonal", 10,12,170,194,232,252,2},
            {"icon-label-mixed", 0,20,275,185,275,240,2},
            {"horizontal-gutter", 20,4,160,216,220,216,1},
        };
        for (const GeneralCase& c : general_cases) {
            const float x0 = 100.f, y0 = 120.f, x1 = 160.f, y1 = 180.f;
            const float move_x = c.dx / kUiW * center.pic_w;
            const float move_y = c.dy / kUiH * center.pic_h;
            const auto bounds = general_focus_bounds0229(
                x0,y0,x1,y1,kUiW,kUiH,move_x,move_y,true);
            const ClientToUiResult inside_cell = gt6_mouse_map_client_to_ui(
                center.pic_x + c.inside_x / kUiW * center.pic_w,
                center.pic_y + c.inside_y / kUiH * center.pic_h,
                m.width,m.height,kUiW,kUiH,m.aspect_milli);
            const ClientToUiResult outside_cell = gt6_mouse_map_client_to_ui(
                center.pic_x + c.out_x / kUiW * center.pic_w,
                center.pic_y + c.out_y / kUiH * center.pic_h,
                m.width,m.height,kUiW,kUiH,m.aspect_milli);
            const int held = choose_step_dir(bounds.x0,bounds.y0,bounds.x1,bounds.y1,
                inside_cell.ux,inside_cell.uy,0.f,move_x,move_y,true);
            const int next = choose_step_dir(bounds.x0,bounds.y0,bounds.x1,bounds.y1,
                outside_cell.ux,outside_cell.uy,0.f,move_x,move_y,true);
            const int rollback = choose_step_dir(x0,y0,x1,y1,
                inside_cell.ux,inside_cell.uy,0.f,move_x,move_y,true);
            const auto disabled = general_focus_bounds0229(
                x0,y0,x1,y1,kUiW,kUiH,move_x,move_y,false);
            const auto wide = general_focus_bounds0229(
                100.f,100.f,340.f,160.f,kUiW,kUiH,move_x,move_y,true);
            const int expected = c.expected == 2 && c.dx > 0.f && c.dy > 0.f
                ? (std::fabs(move_y) > std::fabs(move_x) ? 2 : 1) : c.expected;
            ++total_checks;
            if (!inside_cell.inside_picture || !outside_cell.inside_picture || held != 0 ||
                next != expected || rollback == 0 || disabled.x0 != x0 || disabled.y0 != y0 ||
                disabled.x1 != x1 || disabled.y1 != y1 || wide.x0 != 100.f || wide.y0 != 100.f ||
                wide.x1 != 340.f || wide.y1 != 160.f) {
                ++total_fails;
                std::fprintf(stderr,"FAIL %s %s: held=%d next=%d rollback=%d\n",
                             m.label,c.label,held,next,rollback);
            }
        }
        using gt6_mouse_focus::hold_blocked_vertical229;
        ++total_checks;
        if (!hold_blocked_vertical229(true,2,5,40,false) ||
            !hold_blocked_vertical229(true,-2,0,-40,false) ||
            hold_blocked_vertical229(false,-2,0,-40,false) ||
            hold_blocked_vertical229(true,2,0,40,true) ||
            hold_blocked_vertical229(true,2,5,-40,false)) ++total_fails;
        using gt6_mouse_focus::hold_blocked_horizontal;
        ++total_checks;
        if (!hold_blocked_horizontal(true,1,80.f,0.f,false) ||
            !hold_blocked_horizontal(true,-1,-80.f,1.f,false) ||
            hold_blocked_horizontal(true,1,0.f,80.f,false) ||
            hold_blocked_horizontal(true,1,80.f,0.f,true) ||
            hold_blocked_horizontal(false,1,80.f,0.f,false) ||
            choose_step_dir(86,200,380,300,410,362,24,80,0,false) != 2) ++total_fails;

        // Left-edge vertical sweep (slightly negative drift of -2px while moving down).
        {
            const float left_ux = 48.0f;
            const float client_left_x = center.pic_x + (left_ux / kUiW) * center.pic_w;
            const float client_y = center.pic_y + (340.0f / kUiH) * center.pic_h;
            const ClientToUiResult r = gt6_mouse_map_client_to_ui(
                client_left_x, client_y, m.width, m.height, kUiW, kUiH, m.aspect_milli);
            const int dir = choose_step_dir(kColX0, kRowY0, kColX1, kRowY1,
                                            r.ux, r.uy, kBand, -2.0f, 60.0f);
            ++total_checks;
            if (dir != 2) {
                std::fprintf(stderr, "FAIL %s left-edge down: dir=%d (expected 2)\n", m.label, dir);
                ++total_fails;
            }
        }

        // 0232 submenu stability checks (#94 Car Settings / Car List / License):
        // 1) Smoothed EMA motion intent absorbs a 2px horizontal tremor after a vertical sweep.
        // 2) Blocked vertical column edges do not silently jump horizontally unless moving sideways.
        // 3) Cross-axis sweep hold prevents jumping sideways during a vertical sweep across offset tiles.
        {
            using gt6_mouse_focus::MotionIntent0232;
            using gt6_mouse_focus::allow_blocked_perp_fallback0232;
            using gt6_mouse_focus::suppress_cross_axis_sweep0232;
            using gt6_mouse_focus::update_motion_intent0232;

            MotionIntent0232 intent{0.f, 0.f};
            intent = update_motion_intent0232(intent, 0.f, 20.f, 16u, true);
            intent = update_motion_intent0232(intent, 0.f, 20.f, 16u, true);
            intent = update_motion_intent0232(intent, 2.f, 0.f, 16u, true); // 2px hand tremor
            const auto reset_intent = update_motion_intent0232(intent, 2.f, 0.f, 300u, true);
            const auto rb_intent = update_motion_intent0232(intent, 2.f, 0.f, 16u, false);
            ++total_checks;
            if (!(std::fabs(intent.vy) > std::fabs(intent.vx) * 5.f) ||
                reset_intent.vx != 2.f || reset_intent.vy != 0.f ||
                rb_intent.vx != 2.f || rb_intent.vy != 0.f) {
                std::fprintf(stderr, "FAIL %s motion_intent0232\n", m.label);
                ++total_fails;
            }

            ++total_checks;
            if (allow_blocked_perp_fallback0232(true, -2, 1, 0.f, 0.f, false) ||
                allow_blocked_perp_fallback0232(true, 2, 1, 2.f, 20.f, false) ||
                allow_blocked_perp_fallback0232(true, 2, 1, -20.f, 0.f, false) ||
                !allow_blocked_perp_fallback0232(true, 2, 1, 20.f, 0.f, false) ||
                !allow_blocked_perp_fallback0232(true, 2, 1, 0.f, 0.f, true) ||
                !allow_blocked_perp_fallback0232(false, 2, 1, 0.f, 0.f, false) ||
                !allow_blocked_perp_fallback0232(true, 1, 2, 0.f, 20.f, false)) {
                std::fprintf(stderr, "FAIL %s allow_blocked_perp_fallback0232\n", m.label);
                ++total_fails;
            }

            // Narrow Car Settings category [100..280, 260..310], cursor vertically inside at (330, 285):
            // during vertical sweep -> suppress horizontal jump; on sideways move, pause>150ms, click,
            // large X distance (>120px), or rollback -> allow horizontal step.
            ++total_checks;
            if (!suppress_cross_axis_sweep0232(true, false, 16u, 100.f, 260.f, 280.f, 310.f, 330.f, 285.f, 24.f, 1, 1.f, 30.f) ||
                suppress_cross_axis_sweep0232(true, false, 16u, 100.f, 260.f, 280.f, 310.f, 330.f, 285.f, 24.f, 1, 25.f, 2.f) ||
                suppress_cross_axis_sweep0232(true, false, 200u, 100.f, 260.f, 280.f, 310.f, 330.f, 285.f, 24.f, 1, 1.f, 30.f) ||
                suppress_cross_axis_sweep0232(true, true, 16u, 100.f, 260.f, 280.f, 310.f, 330.f, 285.f, 24.f, 1, 1.f, 30.f) ||
                suppress_cross_axis_sweep0232(true, false, 16u, 100.f, 260.f, 280.f, 310.f, 520.f, 285.f, 24.f, 1, 1.f, 30.f) ||
                suppress_cross_axis_sweep0232(false, false, 16u, 100.f, 260.f, 280.f, 310.f, 330.f, 285.f, 24.f, 1, 1.f, 30.f) ||
                !suppress_cross_axis_sweep0232(true, false, 16u, 100.f, 220.f, 340.f, 300.f, 240.f, 340.f, 24.f, 2, 40.f, 1.f) ||
                suppress_cross_axis_sweep0232(true, false, 16u, 100.f, 220.f, 340.f, 300.f, 240.f, 340.f, 24.f, 2, 2.f, 30.f)) {
                std::fprintf(stderr, "FAIL %s suppress_cross_axis_sweep0232\n", m.label);
                ++total_fails;
            }
        }
    }

    if (total_fails != 0) {
        std::fprintf(stderr, "FAIL test_mouse_myhome_matrix: %d/%d checks failed\n",
                     total_fails, total_checks);
        return 1;
    }
    std::printf("PASS test_mouse_myhome_matrix: %d/%d across %zu modes\n",
                total_checks, total_checks, sizeof(modes) / sizeof(modes[0]));
    return 0;
}
