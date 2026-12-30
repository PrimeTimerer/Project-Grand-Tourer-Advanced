/* gt6_autodetail_0242.h -- [GT6 0242] Dynamic Auto-Detail & GPU Scale Guard.
 *
 * Direct port of Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5,
 * MIT License) v0.8.11 src/gt5p_autodetail.cpp (GT5P_AUTO_DETAIL + GT5P_AUTO_DETAIL_SCALE).
 *
 * Proactively protects 60 FPS on CPU-bound (16-car traffic) and GPU-bound (iGPU / high-res)
 * moments before frames drop, and restores player settings automatically when headroom
 * returns or when leaving a race (menus / loading / low-draw screens).
 */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct Gt6AutoDetailStatus0242 {
    int      enabled;        /* 1 if active (menu + env) */
    int      in_race;        /* 1 if 3D race detected (with 1.0 s drop debounce) */
    int      step;           /* Current detail ladder step (0..5) */
    int      max_step;       /* Active ceiling step (0..5) */
    int      scale_drop;     /* Current GPU upscale drop (0..3) */
    int      max_scale_drop; /* Maximum GPU scale drops available from user mode */
    int      stalled;        /* 1 if in "did not help" 30 s rollback stall */
    double   last_share;     /* Last 0.5 s window achieved FPS share (1.0 = on target) */
    double   last_cpu_load;  /* Last 0.5 s window system CPU busy fraction (0..1) */
    double   last_gpu_load;  /* Last 0.5 s window GPU frame-budget fraction */
    double   up_wait_s;      /* Current exponential backoff wait for detail step-up */
    const char* step_label;  /* Human-readable description of current step */
} Gt6AutoDetailStatus0242;

/* Initialize env overrides and load optional session start step from gt6_autodetail.txt.
 * Safe to call multiple times (idempotent). */
void gt6_autodetail_init_0242(void);

/* Call once per presented guest frame right after rsx_live_draw_present(). */
void gt6_autodetail_frame_0242(void);

/* Menu toggle setter/getter (ScreenAutoDetail). Env GT6_AUTO_DETAIL[_0242]=0|1 overrides. */
void gt6_autodetail_set_enabled_0242(int enable);
int  gt6_autodetail_get_enabled_0242(void);

/* Current active ladder state. */
int  gt6_autodetail_get_step_0242(void);
int  gt6_autodetail_get_scale_drop_0242(void);
void gt6_autodetail_get_status_0242(Gt6AutoDetailStatus0242* out);

/* Immediately restore step 0 and GPU scale drop 0 (player settings). */
void gt6_autodetail_reset_0242(void);

#ifdef GT6_AUTODETAIL_TEST_HOOKS
/* Injectable test clock and telemetry overrides (NULL/negative = use real system). */
extern double   g_test_now_0242;     /* >= 0 overrides monotonic clock in seconds */
extern double   g_test_busy_0242;    /* >= 0 overrides GetSystemTimes CPU load [0..1] */
extern double   g_test_gpu_ms_0242;  /* >= 0 overrides rsx_live_draw_get_gpu_ms_0242() */
extern int32_t  g_test_draws_0242;   /* >= 0 overrides rsx_live_draw_get_last_draws() */
extern uint32_t g_test_disp_hz_0242; /* > 0 overrides rsx_live_draw_get_display_hz_0242() */
extern int      g_test_cap_shadow_0242;
extern int      g_test_cap_mirror_0242;
extern int      g_test_cap_smooth_0242;
void gt6_autodetail_test_reset_all_0242(void);
void gt6_autodetail_test_set_persistence_0242(int allow);
#endif

#ifdef __cplusplus
}
#endif
