/* Frame pacing for EMAIN 1.22. Included only by gt6_host.cpp, after
 * ppu_context and the guarded peek helpers.
 *
 * The game presents every VBlank in a race and every second one in a replay,
 * in the scenes before and after a race and in its B-Spec view: its frame
 * interval (graphics root + 0x1C) is 1 or 2, and the wait at 0x008A8A44 asks
 * for "the VBlank of the last frame + the interval".
 *
 * [GT6 0133, 2026-11-25] Every VBlank everywhere (B-Spec, the replay and
 * the scene before the first drive were locked to 30 fps - all of them are
 * unlocked to 60). Only the wait's target changes, to "+ 1"; the shared interval,
 * the 60 Hz VBlank clock and guest time are untouched. That is enough: the
 * update takes the time that really passed (the first argument of 001F90FC
 * is the measured frame time, GT6_FRAME_TIMING_TRACE: 60 calls a second
 * adding up to 1.01 s of game time a second in a replay with the target
 * moved, 27 calls adding up to the same without). Test drive ind1 (a
 * 12-car race at Tsukuba, then its replay): the replay ran at 37 .. 60 fps
 * instead of 30, at the right speed, for as long as the run lasted.
 * It was opt-in from 2026-11-17 ("until real race/replay timing is
 * verified"); an early try then met a wait in the SPU job queue that never
 * ended (docs\OPTIMIZATION_20261117.md) - ind1 showed none in 330 s. Why
 * that wait is gone was not looked into.
 *
 * [GT6 0145, 2026-11-25] That was not enough: see gt6_scene_interval below.
 * The race scene's own choice of the interval is answered with 1 now; the
 * moved wait target stays for scenes whose interval comes from elsewhere.
 *
 * GT6_RENDER_INTERVAL=2: the game's own pace (off). =1: only the wait's
 * target, as [GT6 0133] was. =0: no VBlank wait at all (tests).
 * GT6_FRAME_TIMING_TRACE=1 observes raw update arguments once/sec.
 */
#pragma once
#include <cmath>
#include <cstdlib>
#include <cstring>

extern "C" int gt6_fps_mode_get(void);
extern "C" int gt6_fps_mode_target_hz(int mode);

namespace {
/* [GT6 0281][GT6 0236] Precision high-res waitable-timer + tight spin host frame pacer
 * for Render-Only Race FPS Unlock (>60 FPS).
 * Inspired by Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5, MIT License).
 * Uses CREATE_WAITABLE_TIMER_HIGH_RESOLUTION (0x2) with a 0.4 ms spin tail so 90 / 120 / 144 Hz
 * pacing avoids Sleep(1) 1.5-2 ms overshoot and minimizes idle CPU spin; 0 = uncapped. */
void gt6_frame_pace_high_hz(int target_hz)
{
    if (target_hz <= 0) return;
    struct HighResTimerHolder {
        HANDLE h = nullptr;
        HighResTimerHolder() {
            h = CreateWaitableTimerExW(nullptr, nullptr, 0x2u /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */,
                                       TIMER_ALL_ACCESS);
            if (!h) h = CreateWaitableTimerW(nullptr, FALSE, nullptr);
        }
        ~HighResTimerHolder() {
            if (h) { CloseHandle(h); h = nullptr; }
        }
    };
    static thread_local LARGE_INTEGER freq{}, last{};
    static thread_local HighResTimerHolder timer;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!freq.QuadPart) {
        QueryPerformanceFrequency(&freq);
        last = now;
        return;
    }
    const LONGLONG period = (freq.QuadPart + target_hz / 2) / target_hz;
    const LONGLONG deadline = last.QuadPart + period;
    const LONGLONG spin_margin = (freq.QuadPart * 400LL) / 1000000LL; /* 0.4 ms spin tail */
    if (now.QuadPart < deadline) {
        while (now.QuadPart + spin_margin < deadline) {
            const LONGLONG wait_ticks = (deadline - spin_margin) - now.QuadPart;
            if (timer.h && wait_ticks > 0) {
                LARGE_INTEGER due;
                due.QuadPart = -((wait_ticks * 10000000LL) / freq.QuadPart);
                if (due.QuadPart < 0 && SetWaitableTimer(timer.h, &due, 0, nullptr, nullptr, FALSE))
                    WaitForSingleObject(timer.h, INFINITE);
                else
                    Sleep(1);
            } else {
                Sleep(1);
            }
            QueryPerformanceCounter(&now);
        }
        while (now.QuadPart < deadline) {
            YieldProcessor();
            QueryPerformanceCounter(&now);
        }
    }
    /* Catch up if a single stall exceeded >2 frames so we don't burst-chase */
    if (now.QuadPart - deadline > period * 2) last = now;
    else last.QuadPart = deadline;
}

struct Gt6FrameTimingConfig {
    int interval;
    bool trace;
    bool own;   /* [GT6 0145] the game's own choice of 2 becomes 1 (gt6_scene_interval); off with =1, =0, =2 */
    bool env_override;
    Gt6FrameTimingConfig() : interval(1), trace(false), own(true), env_override(false) {
        const char* value = getenv("GT6_RENDER_INTERVAL");
        if (value && (value[0] == '0' || value[0] == '1') && value[1] == 0) {
            interval = value[0] - '0';
            own = false;     /* =1: only the wait's target, as [GT6 0133] was */
            env_override = true;
        } else if (value && value[0] == '2' && value[1] == 0) {
            interval = -1;   /* the game's own pace */
            own = false;
            env_override = true;
        }
        const char* diagnostic = getenv("GT6_FRAME_TIMING_TRACE");
        trace = diagnostic && diagnostic[0] == '1';
    }
};

const Gt6FrameTimingConfig& gt6_frame_timing_config()
{
    static const Gt6FrameTimingConfig config;
    return config;
}

uint64_t gt6_frame_read64(uint32_t address)
{
    return ((uint64_t)peek32(address) << 32) | peek32(address + 4);
}

struct Gt6FrameTimingSample {
    uint32_t root, graphics;
    int32_t interval;
    uint64_t vblank, previous_vblank, timer_us;
};

bool gt6_frame_timing_sample(Gt6FrameTimingSample& sample)
{
    sample = {};
    if (!peek_ok(0x016ED698u, 4)) return false;
    sample.root = peek32(0x016ED698u);
    if (sample.root < 0x10000u || sample.root > UINT32_MAX - 0xA0u ||
        !peek_ok(sample.root, 0xA0)) return false;
    sample.interval = (int32_t)peek32(sample.root + 0x1C);
    sample.graphics = peek32(sample.root + 0x9C);
    if (sample.graphics < 0x10000u || sample.graphics > UINT32_MAX - 0x2B0u ||
        !peek_ok(sample.graphics, 0x2B0) || peek32(sample.graphics) != sample.root)
        return false;
    sample.vblank = gt6_frame_read64(sample.graphics + 0x1D8);
    sample.previous_vblank = gt6_frame_read64(sample.graphics + 0x2A8);
    /* AD321C stores consecutive sys_time_get_system_time differences in the
     * timer at graphics+B8, field +38. This is microseconds, not race time. */
    sample.timer_us = gt6_frame_read64(sample.graphics + 0xF0);
    return true;
}

struct Gt6FrameTimingStats {
    LARGE_INTEGER frequency{}, first{}, last{};
    uint64_t calls = 0, interval_calls = 0, invalid_values = 0;
    double total_first = 0, total_second = 0;
    double window_first = 0, window_second = 0;
};
} // namespace

/* [GT6 0145] The game's own choice of the scene's frame interval, at the one place where it is made (func_001F90FC,
 * 0x001F9468 / 0x001F9470; tools\post_lift.py routes both values through here): 1 in a race, 2 in a replay, in the
 * scenes before and after a race and under the replay camera. Everything of the game reads the word this value is
 * stored in (graphics root + 0x1C). With only the wait's target moved ([GT6 0133]) the game went on taking such a
 * scene for a half-rate one: its 2D layer - the panels and the menu row before a race, the result panels - was
 * drawn in some frames only, in runs seconds long (shown 2026-11-25 by an A/B of the scene before a race: steady
 * with the game's own pace, gone in most frames with the target moved; the draw records of the frames without it
 * hold no draw of the 2D layer at all).
 * Now the choice itself becomes 1, so every reader agrees (the default; GT6_RENDER_INTERVAL=1 = only the wait's
 * target as [GT6 0133] was, =2 = the game's own pace). Measured 2026-11-25, Special Stage Route 7 at night, 16 cars,
 * 1080p real resolution, hidden runs: the scene before a race 60.0 fps for 250 s with its panels in every picture
 * (27 .. 42 fps with the target moved, 29 at the game's own pace); the replay camera while driving 46 .. 60 fps
 * (20 .. 38); the results panel and the replay's own display in every picture; game time 0.96 .. 1.02 s a second.
 * What the game chose is kept for code that must know that a scene is a replay (gt6_scene_interval_game). */
static volatile LONG g_gt6_scene_interval_game = 0;
static void gt6_lod_0190_on_scene_interval(int game);
extern "C" int gt6_scene_interval(int game)
{
    InterlockedExchange(&g_gt6_scene_interval_game, game);
    gt6_lod_0190_on_scene_interval(game);
    if (game == 2 && gt6_frame_timing_config().own) {
        static bool reported = false;
        if (!reported) {
            reported = true;
            fprintf(stderr, "[gt6-render-interval] the game chooses a frame interval of 2 here (a replay, the scene "
                    "before or after a race, the replay camera): answered 1, so its own word says every VBlank\n");
        }
        return 1;
    }
    return game;
}
extern "C" int gt6_scene_interval_game(void) { return (int)g_gt6_scene_interval_game; }

/* [GT6 0275 / 0276 / 0277] Issues #73 & #81: SmoothMesh LOD budget & live F2/Launcher control.
 *
 * GT6 updates two dynamic SmoothMesh LOD divisors y (1/y scales G0 at 0x0171080C):
 *   - func_001FB828 -> 0x016D1340 (kind=0: global / Showroom / Dealership, [1, 25])
 *   - func_0021927C -> Q+0x344    (kind=1: scene / Race / Replay,          [1, 10])
 * Both compute w = (W * 0.95) / (I / H) where I = *(graphics_root + 0x1C).
 *
 * [GT6 0275] restored I=2 for the denominator and locked both kinds to y<=1.0,
 * fixing #73's Evoque showroom wheel arch completely, but locking kind=1 in
 * races caused #81 (London race dropping from 60 to 48-55 fps behind traffic).
 *
 * [GT6 0277] 4-way selector (live in F2 -> Display and synced with Launcher -> Display):
 *   - mode 3 ("coarse"/"perf"): Pre-#73 Max FPS mode. Keeps raw interval (17.56 ms
 *                          budget) and enforces minimum divisor floors matching
 *                          native pre-#73 ceilings: kind=0 (0x016D1340) y>=25.0
 *                          and kind=1 (Q+0x344) y>=10.0 so SmoothMesh SPU
 *                          subdivision stays at maximum coarseness (wheel arches
 *                          may look angular) for maximum FPS in 16-car traffic.
 *   - mode 0 ("auto"):     Pre-#73 dynamic LOD (raw 17.56 ms budget, unclamped y).
 *   - mode 1 ("showroom"): Default. Showroom/Garage/non-race (!in_race, both kind=0
 *                          and kind=1) clamped to y<=1.0 with I=2 budget (#73);
 *                          live races (in_race) unclamped (#81).
 *   - mode 2 ("full"):     Both Showroom and Race clamped to y<=1.0 (heaviest).
 * Optional env override GT6_SMOOTH_LOD=coarse|perf|fast|auto|showroom|full|<float >= 1.0>.
 */
static volatile LONG g_gt6_smooth_lod_mode = 1;

namespace {
struct Gt6SmoothLodEnv {
    bool has_override;
    int mode;            /* 0=auto, 1=showroom, 2=full, 3=coarse/perf (when custom_max_y == 0) */
    float custom_max_y;  /* >= 1.0f when a numeric ceiling was given */
    Gt6SmoothLodEnv() : has_override(false), mode(1), custom_max_y(0.0f) {
        const char* v = getenv("GT6_SMOOTH_LOD");
        if (!v || !*v) return;
        if (_stricmp(v, "auto") == 0 || _stricmp(v, "game") == 0 ||
            (v[0] == '0' && v[1] == '\0')) {
            has_override = true;
            mode = 0;
            return;
        }
        if (_stricmp(v, "showroom") == 0 || _stricmp(v, "balanced") == 0 ||
            (v[0] == '1' && v[1] == '\0')) {
            has_override = true;
            mode = 1;
            return;
        }
        if (_stricmp(v, "full") == 0 || _stricmp(v, "all") == 0 ||
            (v[0] == '2' && v[1] == '\0')) {
            has_override = true;
            mode = 2;
            return;
        }
        if (_stricmp(v, "coarse") == 0 || _stricmp(v, "perf") == 0 ||
            _stricmp(v, "fast") == 0 || _stricmp(v, "fps") == 0 ||
            (v[0] == '3' && v[1] == '\0')) {
            has_override = true;
            mode = 3;
            return;
        }
        char* end = nullptr;
        const double parsed = strtod(v, &end);
        if (end != v && *end == '\0' && std::isfinite(parsed) && parsed >= 1.0) {
            has_override = true;
            custom_max_y = (float)parsed;
        }
    }
};

const Gt6SmoothLodEnv& gt6_smooth_lod_env()
{
    static const Gt6SmoothLodEnv cfg;
    return cfg;
}
} // namespace

extern "C" void gt6_smooth_lod_set_mode(int mode)
{
    if (mode < 0) mode = 0;
    else if (mode > 3) mode = 3;
    InterlockedExchange(&g_gt6_smooth_lod_mode, (LONG)mode);
}

extern "C" int gt6_smooth_lod_get_mode(void)
{
    return (int)InterlockedCompareExchange(&g_gt6_smooth_lod_mode, 0, 0);
}

extern "C" int gt6_smooth_lod_interval(int interval)
{
    const Gt6SmoothLodEnv& env = gt6_smooth_lod_env();
    const int eff_mode = env.has_override ? (env.custom_max_y >= 1.0f ? 2 : env.mode) : gt6_smooth_lod_get_mode();
    if (eff_mode == 0 || eff_mode == 3)
        return interval;
    const int game = (int)g_gt6_scene_interval_game;
    if (interval == 1 && game == 2 && gt6_frame_timing_config().own)
        return 2;
    return interval;
}

#include "gt6_lod_0190.h"

static void gt6_lod_0190_on_scene_interval(int game)
{
    const Gt6SmoothLodEnv& env = gt6_smooth_lod_env();
    const int eff_mode = env.has_override ? (env.custom_max_y >= 1.0f ? 2 : env.mode) : gt6_smooth_lod_get_mode();
    const int full_selected = (eff_mode == 2 && (!env.has_override || env.custom_max_y <= 1.0f)) ? 1 : 0;
    gt6_lod_0190_observe_scene_divisor(full_selected, game == 1 ? 1 : 0);
}

extern "C" float gt6_sm_auto_lod_min_y_0242_stub(int kind) { (void)kind; return 0.0f; }
extern "C" float gt6_sm_auto_lod_min_y_0242(int kind);
#if defined(_MSC_VER)
#pragma comment(linker, "/alternatename:gt6_sm_auto_lod_min_y_0242=gt6_sm_auto_lod_min_y_0242_stub")
#endif

extern "C" void gt6_smooth_lod_clamp(uint32_t ea, int kind)
{
    const Gt6SmoothLodEnv& env = gt6_smooth_lod_env();
    const int in_race = (int)InterlockedCompareExchange(&g_gt6_scene_interval_game, 0, 0) == 1;
    float max_y = 0.0f;
    float min_y = 0.0f;
    if (env.has_override) {
        if (env.custom_max_y >= 1.0f) {
            max_y = env.custom_max_y;
        } else if (env.mode == 3) {
            min_y = (kind == 0) ? 25.0f : 10.0f;
        } else if (env.mode == 2 || (env.mode == 1 && !in_race)) {
            max_y = 1.0f;
        }
    } else {
        const int mode = gt6_smooth_lod_get_mode();
        if (mode == 3)
            min_y = (kind == 0) ? 25.0f : 10.0f;
        else if (mode == 2 || (mode == 1 && !in_race))
            max_y = 1.0f;
        if (in_race) {
            const float auto_min_y_0242 = gt6_sm_auto_lod_min_y_0242(kind);
            if (auto_min_y_0242 > min_y) {
                min_y = auto_min_y_0242;
                max_y = 0.0f;
            }
        }
    }
    if ((max_y <= 0.0f && min_y <= 0.0f) || !peek_ok(ea, 4)) {
        if (kind == 1) gt6_lod_0190_observe_scene_divisor(0, in_race);
        return;
    }
    const uint32_t raw = vm_read32(ea);
    float y = 1.0f;
    memcpy(&y, &raw, 4);
    float out_f = y;
    bool changed = false;
    if (min_y > 0.0f) {
        if (!std::isfinite(y) || y < min_y) {
            out_f = min_y;
            changed = true;
        }
    } else if (max_y > 0.0f) {
        if (!std::isfinite(y) || y > max_y) {
            out_f = (!std::isfinite(y) || max_y < 1.0f) ? 1.0f : max_y;
            changed = true;
        }
    }
    if (changed) {
        uint32_t out_raw = 0;
        memcpy(&out_raw, &out_f, 4);
        vm_write32(ea, out_raw);
        if (!std::isfinite(y) || fabsf(y - out_f) > 1e-4f) {
            static volatile LONG reported_mask = 0;
            const LONG bit = (kind == 0 ? 1L : 2L) << (min_y > 0.0f ? 2 : 0);
            if ((InterlockedOr(&reported_mask, bit) & bit) == 0) {
                fprintf(stderr, "[gt6-smooth-lod] %s %s dynamic SmoothMesh LOD divisor y=%.2f -> %.2f "
                        "(F2 -> Display -> Car tessellation or GT6_SMOOTH_LOD=coarse|auto|showroom|full)\n",
                        min_y > 0.0f ? "floored" : "clamped",
                        kind == 0 ? "global/showroom" : "scene/race", y, out_f);
            }
        }
    }
    /* Scene quality can veto a link, but cannot prove ownership or focus. */
    if (kind == 1)
        gt6_lod_0190_observe_scene_divisor(max_y == 1.0f && out_f == 1.0f, in_race);
}

extern "C" void gt6_render_wait_target(ppu_context* ctx)
{
    const Gt6FrameTimingConfig& config = gt6_frame_timing_config();
    gt6_watch_write_tick();   /* (test tool, once a frame; nothing unless GT6_WATCH_WRITE is set) */
    if (!ctx || ctx->lr != 0x008A8A48u || ctx->gpr[5] != 1)
        return;
    /* [GT6 0281] Live F2 Render-Only FPS Mode (0=60Hz, 1=30Hz, 2=90Hz, 3=120Hz, 4=144Hz, 5=Uncapped).
     * Explicit GT6_RENDER_INTERVAL env always wins as instant rollback. */
    const int fps_mode = config.env_override ? 0 : gt6_fps_mode_get();
    const int eff_interval = config.env_override ? config.interval
                             : (fps_mode == 1 ? 2 : (fps_mode >= 2 ? 0 : config.interval));
    if (eff_interval < 0)
        return;
    Gt6FrameTimingSample sample;
    if (!gt6_frame_timing_sample(sample) || ctx->gpr[3] != sample.graphics ||
        ctx->gpr[31] != sample.graphics || ctx->gpr[9] != sample.root ||
        ctx->gpr[0] != sample.previous_vblank || sample.interval < 1 ||
        sample.interval > 2 ||
        sample.previous_vblank > UINT64_MAX - (uint32_t)sample.interval ||
        ctx->gpr[4] != sample.previous_vblank + (uint32_t)sample.interval)
        return;
    if (eff_interval != sample.interval) {
        /* The guest still executes its complete condvar / flip wait. Only its
         * requested VBlank target changes; all other registers/data are intact. */
        ctx->gpr[4] = sample.previous_vblank + (uint32_t)eff_interval;
        static thread_local int last_reported = -99;
        if (last_reported != eff_interval) {
            last_reported = eff_interval;
            fprintf(stderr, "[gt6-render-interval] guest interval=%d -> effective=%d (fps_mode=%d, target_hz=%d; "
                    "GT6_RENDER_INTERVAL=2 = game's own pace)\n",
                    sample.interval, eff_interval, fps_mode, gt6_fps_mode_target_hz(fps_mode));
        }
    }
    if (!config.env_override && fps_mode >= 2) {
        const int hz = gt6_fps_mode_target_hz(fps_mode);
        if (hz > 0) gt6_frame_pace_high_hz(hz);
    }
}

extern "C" void gt6_frame_timing_observe(ppu_context* ctx)
{
    if (!gt6_frame_timing_config().trace || !ctx) return;
    static thread_local Gt6FrameTimingStats stats;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!stats.frequency.QuadPart) {
        QueryPerformanceFrequency(&stats.frequency);
        stats.first = stats.last = now;
    }
    ++stats.calls;
    ++stats.interval_calls;
    const double first = ctx->fpr[1], second = ctx->fpr[2];
    if (std::isfinite(first) && std::isfinite(second)) {
        stats.total_first += first;
        stats.total_second += second;
        stats.window_first += first;
        stats.window_second += second;
    } else {
        ++stats.invalid_values;
    }
    if (now.QuadPart - stats.last.QuadPart < stats.frequency.QuadPart) return;
    const double wall = (double)(now.QuadPart - stats.first.QuadPart) / stats.frequency.QuadPart;
    const double span = (double)(now.QuadPart - stats.last.QuadPart) / stats.frequency.QuadPart;
    Gt6FrameTimingSample sample;
    const bool valid = gt6_frame_timing_sample(sample);
    /* These are the unmodified arguments to 001F90FC, not asserted physics
     * seconds. Their sums / wall time can reveal acceleration when compared
     * with a baseline, and must be checked against the visible race clock. */
    fprintf(stderr, "[gt6-frame-time] qpc=%lld tid=%u wall=%.6f span=%.6f calls=%llu "
            "calls_window=%llu arg1=%.9g arg2=%.9g sum1=%.9g sum2=%.9g "
            "window1=%.9g window2=%.9g invalid=%llu root=%08X valid=%u "
            "interval=%d vblank=%llu previous_vblank=%llu timer_us=%llu\n",
            (long long)now.QuadPart, (unsigned)ctx->thread_id, wall, span,
            (unsigned long long)stats.calls, (unsigned long long)stats.interval_calls,
            first, second, stats.total_first, stats.total_second,
            stats.window_first, stats.window_second, (unsigned long long)stats.invalid_values,
            sample.root, (unsigned)valid, sample.interval,
            (unsigned long long)sample.vblank, (unsigned long long)sample.previous_vblank,
            (unsigned long long)sample.timer_us);
    stats.last = now;
    stats.interval_calls = 0;
    stats.window_first = stats.window_second = 0;
}
