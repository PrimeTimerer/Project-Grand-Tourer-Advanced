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

#include "../../src/gt6_mouse_focus_0198.h"

using gt6_mouse_focus::ClientToUiResult;
using gt6_mouse_focus::choose_step_dir;
using gt6_mouse_focus::gt6_mouse_map_client_to_ui;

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
