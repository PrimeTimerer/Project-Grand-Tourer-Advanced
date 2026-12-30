/* gt6_autodetail_0242.cpp -- [GT6 0242] Dynamic Auto-Detail & GPU Scale Guard.
 *
 * Direct port of Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5,
 * MIT License) v0.8.11 src/gt5p_autodetail.cpp (GT5P_AUTO_DETAIL + GT5P_AUTO_DETAIL_SCALE).
 */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "gt6_autodetail_0242.h"
#include "gt6_upscale_host.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

/* ---- Weak C hooks into rsx_live_draw.c (MSVC /alternatename pattern from gt6_upscale_host.cpp) ---- */
extern "C" double   gt6_rsx_get_gpu_ms_0242_stub(void) { return 0.0; }
extern "C" uint32_t gt6_rsx_get_display_hz_0242_stub(void) { return 60u; }
extern "C" int      gt6_rsx_is_fg_active_0242_stub(void) { return 0; }
extern "C" uint32_t gt6_rsx_get_last_draws_stub(void) { return 0u; }
extern "C" void     gt6_rsx_set_auto_detail_caps_0242_stub(int, int, int) {}

extern "C" double   rsx_live_draw_get_gpu_ms_0242(void);
extern "C" uint32_t rsx_live_draw_get_display_hz_0242(void);
extern "C" int      rsx_live_draw_is_fg_active_0242(void);
extern "C" uint32_t rsx_live_draw_get_last_draws(void);
extern "C" void     rsx_live_draw_set_auto_detail_caps_0242(int shadow_scale, int mirror_half, int smooth_lod_cap);

#if defined(_MSC_VER)
#pragma comment(linker, "/alternatename:rsx_live_draw_get_gpu_ms_0242=gt6_rsx_get_gpu_ms_0242_stub")
#pragma comment(linker, "/alternatename:rsx_live_draw_get_display_hz_0242=gt6_rsx_get_display_hz_0242_stub")
#pragma comment(linker, "/alternatename:rsx_live_draw_is_fg_active_0242=gt6_rsx_is_fg_active_0242_stub")
#pragma comment(linker, "/alternatename:rsx_live_draw_get_last_draws=gt6_rsx_get_last_draws_stub")
#pragma comment(linker, "/alternatename:rsx_live_draw_set_auto_detail_caps_0242=gt6_rsx_set_auto_detail_caps_0242_stub")
#endif

#ifdef GT6_AUTODETAIL_TEST_HOOKS
extern "C" {
double   g_test_now_0242        = -1.0;
double   g_test_busy_0242       = -1.0;
double   g_test_gpu_ms_0242     = -1.0;
int32_t  g_test_draws_0242      = -1;
uint32_t g_test_disp_hz_0242    = 0u;
int      g_test_cap_shadow_0242 = 0;
int      g_test_cap_mirror_0242 = 0;
int      g_test_cap_smooth_0242 = 0;
}
#endif

namespace {

/* ---- Detail Ladder (least-visible first; never touches physics or car count) ---- */
struct DetailStep {
    int         smooth_lod_cap; /* 0 = player setting, 2 = distant cap, 1 = aggressive cap */
    int         mirror_half;    /* 0 = player setting, 1 = half-rate mirror */
    int         shadow_scale;   /* 0 = player setting, 1 = half-res, 2 = quarter-res */
    int         work;           /* Estimated relative frame work (%) */
    const char* label;
};

static constexpr DetailStep kSteps[] = {
    { 0, 0, 0, 100, "Native (player settings)" },
    { 2, 0, 0,  92, "SmoothMesh LOD cap (distant)" },
    { 2, 1, 0,  86, "Half-res mirror + LOD cap" },
    { 1, 1, 0,  80, "Aggressive LOD cap + half mirror" },
    { 1, 1, 1,  72, "Half-res shadows + LOD + mirror" },
    { 1, 1, 2,  65, "Quarter-res shadows + LOD + mirror" },
};
static constexpr int kStepCount = static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]));

/* ---- Tourline-5 Hysteresis & Window Constants ---- */
static constexpr double   kWindow           = 0.5;   /* measurement window (s) */
static constexpr uint32_t kRaceEnterDraws   = 1200u; /* enter active 3D race */
static constexpr uint32_t kRaceLeaveDraws   = 600u;  /* debounce threshold to exit race */
static constexpr double   kRaceLeaveDelay   = 1.0;   /* seconds below kRaceLeaveDraws */
static constexpr int      kSteadyFor        = 6;     /* 6 windows = 3.0 s of headroom */
static constexpr double   kStepDownCooldown = 2.0;   /* min seconds between step-downs */
static constexpr double   kScaleDownCooldown= 2.0;   /* min seconds between GPU scale drops */
static constexpr double   kInitUpWait       = 6.0;   /* initial detail step-up wait (s) */
static constexpr double   kMaxUpWait        = 60.0;  /* max exponential backoff wait (s) */
static constexpr double   kBackoffWindow    = 10.0;  /* failed step-up detection window (s) */
static constexpr double   kInitScaleUpWait  = 6.0;   /* initial GPU scale step-up wait (s) */
static constexpr double   kMaxScaleUpWait   = 60.0;
static constexpr double   kAtMaxCheckAfter  = 4.0;   /* "did not help" evaluation time (s) */
static constexpr double   kRollbackMinGain  = 1.04;  /* < 4% FPS gain triggers rollback */
static constexpr double   kRollbackStallS   = 30.0;  /* pause auto-detail after rollback (s) */
static constexpr double   kCpuEarlyThresh   = 0.87;  /* proactive CPU step-down threshold */
static constexpr double   kCpuRestoreThresh = 0.78;  /* CPU headroom required to step up */
static constexpr double   kBehindShare      = 0.95;  /* real FPS drop threshold (share) */
static constexpr double   kSevereShare      = 0.80;  /* jump 2 steps on severe drop */
static constexpr double   kGpuBehindThresh  = 0.88;  /* GPU-bound drop threshold */
static constexpr double   kGpuEarlyThresh   = 0.96;  /* GPU proactive early threshold */
static constexpr double   kGpuEarlyPrev     = 0.94;  /* previous window GPU confirmation */
static constexpr double   kGpuRestorePred   = 0.85;  /* predicted load after stepping up */

struct State {
    bool     initialized        = false;
    bool     menu_enabled       = true;
    int      env_enable_override= -1;    /* -1 unset, 0 force off, 1 force on */
    bool     scale_enabled      = true;
    bool     early_enabled      = true;
    bool     log_enabled        = false;
    int      max_step           = kStepCount - 1;
    int      start_step_env     = -1;    /* >= 0 disables persistence */
    double   hold_s             = 0.0;   /* diagnostic hold duration */
    bool     allow_persist      = true;

    bool     in_race            = false;
    double   low_draws_since    = -1.0;

    int      step               = 0;
    int      scale_drop         = 0;
    double   step_at            = -100.0;
    double   drop_at            = -100.0;
    double   last_step_up_at    = -100.0;
    double   last_scale_up_at   = -100.0;
    double   up_wait            = kInitUpWait;
    double   drop_wait          = kInitScaleUpWait;
    double   at_max_since       = -1.0;
    double   baseline_share     = 0.0;
    double   stall_until        = -1.0;
    bool     stalled            = false;
    double   race_started_at    = -1.0;

    int      cpu_steady_wins    = 0;
    int      gpu_steady_wins    = 0;

    bool     win_init           = false;
    double   win_start          = 0.0;
    uint32_t win_frames         = 0u;
    double   win_gpu_sum        = 0.0;
    uint32_t win_gpu_count      = 0u;

    bool     has_prev_share     = false;
    double   prev_share         = 1.0;
    double   prev_gpu           = 0.0;

    double   last_share         = 1.0;
    double   last_cpu_load      = 0.0;
    double   last_gpu_load      = 0.0;

    /* GetSystemTimes previous sample */
    bool     cpu_sample_init    = false;
    uint64_t prev_idle          = 0ull;
    uint64_t prev_kernel        = 0ull;
    uint64_t prev_user          = 0ull;

    int      last_applied_step  = -1;
    int      last_applied_drop  = -1;
    int      persisted_step     = -1;
};

std::mutex g_mtx;
State      g_st;

double qpc_now_sec() {
#ifdef GT6_AUTODETAIL_TEST_HOOKS
    if (g_test_now_0242 >= 0.0) return g_test_now_0242;
#endif
    static LARGE_INTEGER s_freq = {};
    static bool s_ok = false;
    if (!s_ok) {
        QueryPerformanceFrequency(&s_freq);
        s_ok = (s_freq.QuadPart > 0);
    }
    LARGE_INTEGER cur = {};
    QueryPerformanceCounter(&cur);
    return s_ok ? static_cast<double>(cur.QuadPart) / static_cast<double>(s_freq.QuadPart) : 0.0;
}

uint64_t filetime_u64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

double sample_system_busy() {
#ifdef GT6_AUTODETAIL_TEST_HOOKS
    if (g_test_busy_0242 >= 0.0) return std::clamp(g_test_busy_0242, 0.0, 1.0);
#endif
    FILETIME idle_ft{}, kernel_ft{}, user_ft{};
    if (!GetSystemTimes(&idle_ft, &kernel_ft, &user_ft)) {
        return g_st.last_cpu_load;
    }
    const uint64_t idle   = filetime_u64(idle_ft);
    const uint64_t kernel = filetime_u64(kernel_ft);
    const uint64_t user   = filetime_u64(user_ft);
    if (!g_st.cpu_sample_init) {
        g_st.cpu_sample_init = true;
        g_st.prev_idle   = idle;
        g_st.prev_kernel = kernel;
        g_st.prev_user   = user;
        return 0.0;
    }
    const uint64_t d_idle   = (idle   >= g_st.prev_idle)   ? (idle   - g_st.prev_idle)   : 0ull;
    const uint64_t d_kernel = (kernel >= g_st.prev_kernel) ? (kernel - g_st.prev_kernel) : 0ull;
    const uint64_t d_user   = (user   >= g_st.prev_user)   ? (user   - g_st.prev_user)   : 0ull;
    g_st.prev_idle   = idle;
    g_st.prev_kernel = kernel;
    g_st.prev_user   = user;
    const uint64_t d_total = d_kernel + d_user;
    if (d_total == 0ull) return g_st.last_cpu_load;
    const double busy = 1.0 - (static_cast<double>(d_idle) / static_cast<double>(d_total));
    return std::clamp(busy, 0.0, 1.0);
}

double sample_gpu_ms() {
#ifdef GT6_AUTODETAIL_TEST_HOOKS
    if (g_test_gpu_ms_0242 >= 0.0) return g_test_gpu_ms_0242;
#endif
    return rsx_live_draw_get_gpu_ms_0242();
}

uint32_t sample_draws() {
#ifdef GT6_AUTODETAIL_TEST_HOOKS
    if (g_test_draws_0242 >= 0) return static_cast<uint32_t>(g_test_draws_0242);
#endif
    return rsx_live_draw_get_last_draws();
}

uint32_t sample_display_hz() {
#ifdef GT6_AUTODETAIL_TEST_HOOKS
    if (g_test_disp_hz_0242 > 0u) return g_test_disp_hz_0242;
#endif
    return rsx_live_draw_get_display_hz_0242();
}

double target_beat_hz() {
    const int mode = gt6_fps_mode_get();
    const int thz  = gt6_fps_mode_target_hz(mode);
    double beat = 59.94;
    if (thz == 30) {
        beat = 29.97;
    } else if (thz == 60 || thz <= 0) {
        beat = 59.94;
    } else {
        beat = static_cast<double>(thz);
    }
    const uint32_t disp = sample_display_hz();
    if (disp > 0u && beat > static_cast<double>(disp)) {
        beat = static_cast<double>(disp);
    }
    return beat < 29.97 ? 29.97 : beat;
}

bool effective_enabled_locked() {
    if (g_st.env_enable_override >= 0) return g_st.env_enable_override != 0;
    return g_st.menu_enabled;
}

std::string persist_path() {
    char buf[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return "gt6_autodetail.txt";
    std::string s(buf, n);
    const size_t slash = s.find_last_of("\\/");
    const std::string dir = (slash == std::string::npos) ? "." : s.substr(0, slash);
    return dir + "\\gt6_autodetail.txt";
}

int load_persisted_step() {
    if (!g_st.allow_persist || g_st.start_step_env >= 0) return 0;
    FILE* f = std::fopen(persist_path().c_str(), "r");
    if (!f) return 0;
    int v = 0;
    if (std::fscanf(f, "%d", &v) != 1) v = 0;
    std::fclose(f);
    return std::clamp(v, 0, g_st.max_step);
}

void save_persisted_step(int step) {
    if (!g_st.allow_persist || g_st.start_step_env >= 0) return;
    if (step == g_st.persisted_step) return;
    FILE* f = std::fopen(persist_path().c_str(), "w");
    if (!f) return;
    std::fprintf(f, "%d\n", std::clamp(step, 0, kStepCount - 1));
    std::fclose(f);
    g_st.persisted_step = step;
}

void apply_caps_locked(const char* reason) {
    const int s = std::clamp(g_st.step, 0, kStepCount - 1);
    const DetailStep& d = kSteps[s];
    if (g_st.last_applied_step != s) {
        rsx_live_draw_set_auto_detail_caps_0242(d.shadow_scale, d.mirror_half, d.smooth_lod_cap);
#ifdef GT6_AUTODETAIL_TEST_HOOKS
        g_test_cap_shadow_0242 = d.shadow_scale;
        g_test_cap_mirror_0242 = d.mirror_half;
        g_test_cap_smooth_0242 = d.smooth_lod_cap;
#endif
        g_st.last_applied_step = s;
        if (g_st.log_enabled) {
            std::fprintf(stderr,
                         "[gt6-autodetail] step %d (%s) [%s] share=%.3f cpu=%.2f gpu=%.2f up_wait=%.0fs\n",
                         s, d.label, reason ? reason : "",
                         g_st.last_share, g_st.last_cpu_load, g_st.last_gpu_load, g_st.up_wait);
        }
    }
    const int dr = std::clamp(g_st.scale_drop, 0, 3);
    if (g_st.last_applied_drop != dr) {
        gt6_upscale_host_set_auto_scale_drop_0242(dr);
        g_st.last_applied_drop = dr;
        if (g_st.log_enabled) {
            std::fprintf(stderr,
                         "[gt6-autodetail] scale_drop %d [%s] share=%.3f cpu=%.2f gpu=%.2f drop_wait=%.0fs\n",
                         dr, reason ? reason : "",
                         g_st.last_share, g_st.last_cpu_load, g_st.last_gpu_load, g_st.drop_wait);
        }
    }
}

void reset_to_native_locked(const char* reason) {
    g_st.step            = 0;
    g_st.scale_drop      = 0;
    g_st.at_max_since    = -1.0;
    g_st.baseline_share  = 0.0;
    g_st.stall_until     = -1.0;
    g_st.stalled         = false;
    g_st.cpu_steady_wins = 0;
    g_st.gpu_steady_wins = 0;
    g_st.up_wait         = kInitUpWait;
    g_st.drop_wait       = kInitScaleUpWait;
    g_st.last_step_up_at = -100.0;
    g_st.last_scale_up_at= -100.0;
    g_st.win_init        = false;
    g_st.win_frames      = 0u;
    g_st.win_gpu_sum     = 0.0;
    g_st.win_gpu_count   = 0u;
    g_st.has_prev_share  = false;
    g_st.prev_share      = 1.0;
    g_st.prev_gpu        = 0.0;
    apply_caps_locked(reason);
}

int parse_bool_env(const char* name) {
    const char* v = std::getenv(name);
    if (!v || !*v) return -1;
    if (v[0] == '0' && v[1] == '\0') return 0;
    if (v[0] == '1' && v[1] == '\0') return 1;
    return -1;
}

int parse_int_env(const char* name, int fallback, int lo, int hi) {
    const char* v = std::getenv(name);
    if (!v || !*v) return fallback;
    char* end = nullptr;
    const long val = std::strtol(v, &end, 10);
    if (end == v) return fallback;
    return std::clamp(static_cast<int>(val), lo, hi);
}

void init_locked() {
    if (g_st.initialized) return;
    g_st.initialized = true;

    const int e0 = parse_bool_env("GT6_AUTO_DETAIL_0242");
    const int e1 = parse_bool_env("GT6_AUTO_DETAIL");
    g_st.env_enable_override = (e0 >= 0) ? e0 : e1;

    const int sc = parse_bool_env("GT6_AUTO_DETAIL_SCALE");
    g_st.scale_enabled = (sc < 0) ? true : (sc != 0);

    const int er = parse_bool_env("GT6_AUTO_DETAIL_EARLY");
    g_st.early_enabled = (er < 0) ? true : (er != 0);

    const int lg = parse_bool_env("GT6_AUTO_DETAIL_LOG");
    g_st.log_enabled = (lg == 1);

    g_st.max_step = parse_int_env("GT6_AUTO_DETAIL_MAX", kStepCount - 1, 0, kStepCount - 1);
    g_st.start_step_env = parse_int_env("GT6_AUTO_DETAIL_START", -1, 0, g_st.max_step);
    g_st.hold_s = static_cast<double>(parse_int_env("GT6_AUTO_DETAIL_HOLD", 0, 0, 3600));

    g_st.persisted_step = load_persisted_step();
    g_st.last_applied_step = -1;
    g_st.last_applied_drop = -1;
    apply_caps_locked("init");
}

void evaluate_window_locked(double now, double span) {
    const double beat = target_beat_hz();
    const double share = (span > 0.0 && beat > 0.0)
                             ? (static_cast<double>(g_st.win_frames) / span / beat)
                             : 1.0;
    const double cpu_load = sample_system_busy();
    const double avg_gpu_ms = (g_st.win_gpu_count > 0u)
                                  ? (g_st.win_gpu_sum / static_cast<double>(g_st.win_gpu_count))
                                  : 0.0;
    const double gpu_load = (avg_gpu_ms > 0.0) ? std::clamp(avg_gpu_ms * beat / 1000.0, 0.0, 2.0) : 0.0;
    const double last2 = g_st.has_prev_share ? (0.5 * (g_st.prev_share + share)) : share;
    const bool behind = (last2 < kBehindShare && share < kBehindShare);
    const bool early  = g_st.early_enabled && !behind;

    g_st.last_share    = share;
    g_st.last_cpu_load = cpu_load;
    g_st.last_gpu_load = gpu_load;

    const double prev_gpu = g_st.prev_gpu;
    g_st.prev_share     = share;
    g_st.prev_gpu       = gpu_load;
    g_st.has_prev_share = true;

    const int s_max = std::clamp(g_st.max_step, 0, kStepCount - 1);

    /* Clear stall when timer expires. */
    if (g_st.stalled && now >= g_st.stall_until) {
        g_st.stalled = false;
        g_st.stall_until = -1.0;
    }

    /* 1. "Did not help" rollback at s_max after 4 s with < 4% FPS gain -> restore & stall 30 s. */
    if (!g_st.stalled && g_st.step >= s_max && s_max > 0 &&
        g_st.at_max_since >= 0.0 && (now - g_st.at_max_since) >= kAtMaxCheckAfter) {
        if (g_st.baseline_share > 0.0 && share < g_st.baseline_share * kRollbackMinGain) {
            g_st.step = 0;
            g_st.scale_drop = 0;
            g_st.at_max_since = -1.0;
            g_st.cpu_steady_wins = 0;
            g_st.gpu_steady_wins = 0;
            g_st.stall_until = now + kRollbackStallS;
            g_st.stalled = true;
            g_st.step_at = now;
            g_st.drop_at = now;
            apply_caps_locked("rollback-no-gain");
            return;
        }
        /* Gain was sufficient; stop re-checking this cycle. */
        g_st.at_max_since = -1.0;
    }

    /* 2. GPU-bound first (scale_window): protect detail when GPU is the bottleneck. */
    const int most_drops = g_st.scale_enabled ? gt6_upscale_host_max_scale_drops_0242() : 0;
    if (g_st.scale_drop > most_drops) {
        g_st.scale_drop = most_drops;
        apply_caps_locked("scale-clamp");
    }

    if (!g_st.stalled && most_drops > 0) {
        const bool gpu_drop_behind = (behind && gpu_load > kGpuBehindThresh && cpu_load < kCpuEarlyThresh);
        const bool gpu_drop_early  = (early  && gpu_load > kGpuEarlyThresh  && prev_gpu > kGpuEarlyPrev);
        if (g_st.scale_drop < most_drops && (gpu_drop_behind || gpu_drop_early)) {
            if ((now - g_st.drop_at) >= kScaleDownCooldown) {
                if ((now - g_st.last_scale_up_at) <= kBackoffWindow) {
                    g_st.drop_wait = std::min(kMaxScaleUpWait, g_st.drop_wait * 2.0);
                }
                g_st.scale_drop += 1;
                g_st.drop_at = now;
                g_st.gpu_steady_wins = 0;
                apply_caps_locked(gpu_drop_behind ? "gpu-behind-drop" : "gpu-early-drop");
            }
            return; /* GPU-bound: wait out scale cooldown without sacrificing detail ladder */
        }

        if (g_st.scale_drop > 0) {
            const double cur_px = gt6_upscale_host_scale_pixels_0242(g_st.scale_drop);
            const double up_px  = gt6_upscale_host_scale_pixels_0242(g_st.scale_drop - 1);
            const double pred   = (cur_px > 0.0) ? (gpu_load * up_px / cur_px) : 1.0;
            if (!behind && pred <= kGpuRestorePred) {
                g_st.gpu_steady_wins += 1;
                const double req_drop_wait = (g_st.drop_wait > 0.0) ? g_st.drop_wait : kInitScaleUpWait;
                if (g_st.gpu_steady_wins >= kSteadyFor && (now - g_st.drop_at) >= req_drop_wait) {
                    g_st.scale_drop -= 1;
                    g_st.drop_at = now;
                    g_st.last_scale_up_at = now;
                    g_st.gpu_steady_wins = 0;
                    apply_caps_locked("gpu-step-up");
                    return;
                }
            } else {
                g_st.gpu_steady_wins = 0;
            }
        }
    }

    /* 3. CPU-bound detail ladder. */
    if (!g_st.stalled) {
        const bool want_cpu_down = behind || (early && cpu_load >= kCpuEarlyThresh);
        if (want_cpu_down) {
            g_st.cpu_steady_wins = 0;
            if (g_st.step < s_max && (now - g_st.step_at) >= kStepDownCooldown) {
                if (g_st.last_step_up_at >= 0.0 && (now - g_st.last_step_up_at) <= kBackoffWindow) {
                    g_st.up_wait = std::min(kMaxUpWait, g_st.up_wait * 2.0);
                }
                if (g_st.step == 0) {
                    g_st.baseline_share = share;
                }
                const int jump = (behind && share < kSevereShare && (g_st.step + 2) <= s_max) ? 2 : 1;
                g_st.step = std::min(s_max, g_st.step + jump);
                g_st.step_at = now;
                if (g_st.step >= s_max && g_st.at_max_since < 0.0) {
                    g_st.at_max_since = now;
                }
                apply_caps_locked(behind ? "cpu-behind-down" : "cpu-early-down");
                if (g_st.race_started_at >= 0.0 && (now - g_st.race_started_at) >= 3.0) {
                    save_persisted_step(g_st.step);
                }
            }
        } else if (g_st.step > 0) {
            const bool headroom = (cpu_load < kCpuRestoreThresh) && (gpu_load <= 0.0 || gpu_load < 0.85);
            if (headroom) {
                g_st.cpu_steady_wins += 1;
                const double required_wait = std::max(g_st.up_wait, g_st.hold_s);
                if (g_st.cpu_steady_wins >= kSteadyFor && (now - g_st.step_at) >= required_wait) {
                    g_st.step -= 1;
                    g_st.step_at = now;
                    g_st.last_step_up_at = now;
                    g_st.at_max_since = -1.0;
                    g_st.cpu_steady_wins = 0;
                    apply_caps_locked("cpu-step-up");
                }
            } else {
                g_st.cpu_steady_wins = 0;
            }
        }
    }
}

} // namespace

extern "C" void gt6_autodetail_init_0242(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    init_locked();
}

extern "C" void gt6_autodetail_frame_0242(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_st.initialized) init_locked();

    const double now = qpc_now_sec();
    if (!effective_enabled_locked()) {
        if (g_st.step != 0 || g_st.scale_drop != 0 || g_st.in_race) {
            g_st.in_race = false;
            g_st.low_draws_since = -1.0;
            g_st.race_started_at = -1.0;
            reset_to_native_locked("disabled");
        }
        return;
    }

    const uint32_t draws = sample_draws();
    if (!g_st.in_race) {
        if (draws >= kRaceEnterDraws) {
            g_st.in_race = true;
            g_st.low_draws_since = -1.0;
            g_st.race_started_at = now;
            g_st.win_init = true;
            g_st.win_start = now;
            g_st.win_frames = 0u;
            g_st.win_gpu_sum = 0.0;
            g_st.win_gpu_count = 0u;
            const int start_step = (g_st.start_step_env >= 0) ? g_st.start_step_env : g_st.persisted_step;
            if (start_step > 0 && start_step <= g_st.max_step) {
                g_st.step = start_step;
                g_st.step_at = now;
                apply_caps_locked("race-enter-persisted");
            }
        } else {
            if (g_st.step != 0 || g_st.scale_drop != 0) {
                reset_to_native_locked("menu");
            }
            return;
        }
    } else {
        if (draws < kRaceLeaveDraws) {
            if (g_st.low_draws_since < 0.0) {
                g_st.low_draws_since = now;
            } else if ((now - g_st.low_draws_since) >= kRaceLeaveDelay) {
                g_st.in_race = false;
                g_st.low_draws_since = -1.0;
                g_st.race_started_at = -1.0;
                reset_to_native_locked("race-exit");
                return;
            }
        } else {
            g_st.low_draws_since = -1.0;
        }
    }

    if (!g_st.win_init) {
        g_st.win_init = true;
        g_st.win_start = now;
        g_st.win_frames = 0u;
        g_st.win_gpu_sum = 0.0;
        g_st.win_gpu_count = 0u;
    }

    g_st.win_frames += 1u;
    const double gms = sample_gpu_ms();
    if (gms > 0.0) {
        g_st.win_gpu_sum += gms;
        g_st.win_gpu_count += 1u;
    }

    const double span = now - g_st.win_start;
    if (span >= kWindow) {
        evaluate_window_locked(now, span);
        g_st.win_start = now;
        g_st.win_frames = 0u;
        g_st.win_gpu_sum = 0.0;
        g_st.win_gpu_count = 0u;
    }
}

extern "C" void gt6_autodetail_set_enabled_0242(int enable) {
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_st.initialized) init_locked();
    g_st.menu_enabled = (enable != 0);
    if (!effective_enabled_locked()) {
        g_st.in_race = false;
        g_st.low_draws_since = -1.0;
        g_st.race_started_at = -1.0;
        reset_to_native_locked("menu-off");
    }
}

extern "C" int gt6_autodetail_get_enabled_0242(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_st.initialized) init_locked();
    return effective_enabled_locked() ? 1 : 0;
}

extern "C" int gt6_autodetail_get_step_0242(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    return g_st.step;
}

extern "C" int gt6_autodetail_get_scale_drop_0242(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    return g_st.scale_drop;
}

extern "C" void gt6_autodetail_get_status_0242(Gt6AutoDetailStatus0242* out) {
    if (!out) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_st.initialized) init_locked();
    out->enabled        = effective_enabled_locked() ? 1 : 0;
    out->in_race        = g_st.in_race ? 1 : 0;
    out->step           = g_st.step;
    out->max_step       = g_st.max_step;
    out->scale_drop     = g_st.scale_drop;
    out->max_scale_drop = g_st.scale_enabled ? gt6_upscale_host_max_scale_drops_0242() : 0;
    out->stalled        = g_st.stalled ? 1 : 0;
    out->last_share     = g_st.last_share;
    out->last_cpu_load  = g_st.last_cpu_load;
    out->last_gpu_load  = g_st.last_gpu_load;
    out->up_wait_s      = g_st.up_wait;
    out->step_label     = kSteps[std::clamp(g_st.step, 0, kStepCount - 1)].label;
}

extern "C" void gt6_autodetail_reset_0242(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    if (!g_st.initialized) init_locked();
    reset_to_native_locked("manual-reset");
}

#ifdef GT6_AUTODETAIL_TEST_HOOKS
extern "C" void gt6_autodetail_test_reset_all_0242(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    g_st = State{};
    g_st.allow_persist = false;
    g_test_now_0242        = -1.0;
    g_test_busy_0242       = -1.0;
    g_test_gpu_ms_0242     = -1.0;
    g_test_draws_0242      = -1;
    g_test_disp_hz_0242    = 0u;
    g_test_cap_shadow_0242 = 0;
    g_test_cap_mirror_0242 = 0;
    g_test_cap_smooth_0242 = 0;
    init_locked();
}

extern "C" void gt6_autodetail_test_set_persistence_0242(int allow) {
    std::lock_guard<std::mutex> lk(g_mtx);
    g_st.allow_persist = (allow != 0);
}
#endif
