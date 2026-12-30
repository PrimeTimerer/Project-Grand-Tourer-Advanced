/* gt6_upscale_host.h — [GT6 0280 / 0281] Host bridge for optional DLSS/FG plugin + F2 live detail controls.
 *
 * Inspired by Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5, MIT License).
 * Shared between Private and Public builds. Zero dependency on ps3recomp/ internals; Patch 0176
 * rsx_live_draw.c can consume these extern "C" symbols directly.
 */
#pragma once
#include <stdint.h>
#include "include/rsx_upscale_plugin.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- External Upscaler / DLSS / Frame Generation Host Bridge ([GT6 0281]) ---- */

/* Probe and optionally load gt6_upscale_dlss.dll (safe to call once at boot or lazily from F2).
 * Instant rollback: GT6_UPSCALE_PLUGIN=0 skips DLL probing completely. Returns 1 if plugin loaded. */
int  gt6_upscale_host_probe(void);
void gt6_upscale_host_unload(void);

/* Returns non-NULL pointer to active validated plugin table if a plugin DLL is loaded, else NULL. */
const rsx_upscale_plugin_v1* gt6_upscale_host_plugin(void);

/* Bitmask of rsx_upscale_caps reported by loaded plugin (0 if no DLL present). */
uint32_t gt6_upscale_host_caps(void);

/* Human-readable plugin name (e.g. "NVIDIA DLSS / Streamline") or "" if none loaded. */
const char* gt6_upscale_host_plugin_name(void);

/* Diagnostic rejection reason from last probe:
 *   0 = no plugin DLL found (normal when unused)
 *   1 = DLL found, but missing rsx_upscale_plugin_query_v1 export (e.g. raw nvngx_dlss.dll renamed)
 *   2 = DLL found, but incompatible ABI version/table */
int gt6_upscale_host_reject_reason(void);

/* Live F2 desired mode (rsx_upscale_mode 0..5) and Frame Generation toggle (0/1). */
void gt6_upscale_host_set_mode(int mode);
int  gt6_upscale_host_get_mode(void);
void gt6_upscale_host_set_fg(int enable);
int  gt6_upscale_host_get_fg(void);

/* Effective active mode (0 if no plugin loaded or capability missing). */
int  gt6_upscale_host_effective_mode(void);
int  gt6_upscale_host_effective_fg(void);

/* [GT6 0242] Dynamic Auto-Detail GPU Scale hook (steps mode toward RSX_UPSCALE_PERF with zero hitch). */
void   gt6_upscale_host_set_auto_scale_drop_0242(int drop);
int    gt6_upscale_host_get_auto_scale_drop_0242(void);
int    gt6_upscale_host_max_scale_drops_0242(void);
double gt6_upscale_host_scale_pixels_0242(int drop);

/* Recommended render resolution for a mode + display size (uses plugin callback if loaded, else standard ratios). */
void gt6_upscale_host_recommend_size(int mode, uint32_t display_w, uint32_t display_h,
                                     uint32_t* out_w, uint32_t* out_h);

/* Deterministic ratio-scaled Halton(2, 3) subpixel jitter in [-0.5, +0.5) pixels for TAA/DLSS.
 * NVIDIA DLSS Guide (8 * ceil(scale^2)): DLAA=8, Quality=16, Balanced=32, Perf=32, UltraPerf=64.
 * Rollback: GT6_UPSCALE_HALTON_SCALE_0244=0 restores fixed 16-phase cycle. */
uint32_t gt6_upscale_host_halton_phases_for_mode(int mode);
uint32_t gt6_upscale_host_halton_phase_count(void);
void     gt6_upscale_host_halton_jitter(uint64_t frame_index, float* out_jx, float* out_jy);

/* ---- Live F2 Detail Controls ([GT6 0280], GT5 F1 > DETAIL inspired) ----
 * Shadow map quality scale:
 *   0 = Default (100% native GT6 shadow maps)
 *   1 = Fast    (50% shadow resolution)
 *   2 = Minimal (25% shadow resolution)
 *   3 = Off     (skip shadow-map passes when engine hook is active)
 * Env override: LD_SHADOW_SCALE=full|half|quarter|off or 0|1|2|3. */
void gt6_detail_set_shadow_scale(int mode);
int  gt6_detail_get_shadow_scale(void);

/* ---- Live F2 Render-Only Race FPS Mode ([GT6 0281]) ----
 *   0 = 60 FPS (Standard VBlank, default)
 *   1 = 30 FPS (Half-rate VBlank)
 *   2 = 90 FPS (Render-unlocked + precision host pacer)
 *   3 = 120 FPS (Render-unlocked + precision host pacer)
 *   4 = 144 FPS (Render-unlocked + precision host pacer)
 *   5 = Uncapped (No VBlank stall, no host cap)
 * Env override: GT6_FPS_MODE=60|30|90|120|144|uncapped (or GT6_RENDER_INTERVAL=0|1|2). */
void gt6_fps_mode_set(int mode);
int  gt6_fps_mode_get(void);
int  gt6_fps_mode_target_hz(int mode);

#ifdef __cplusplus
}
#endif
