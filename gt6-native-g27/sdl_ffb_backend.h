/* SPDX-License-Identifier: MIT
 * SDL2 constant-force output for GT6's guest-report safety pump.
 * This file does not create forces by itself; the caller must explicitly
 * enable the pump and only forward freshly decoded guest USB reports.
 */
#ifndef GT6_SDL_FFB_BACKEND_H
#define GT6_SDL_FFB_BACKEND_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct _SDL_Haptic;
struct _SDL_Joystick;

#define GT6_SDL_NATIVE_DURATION_MS 30000u

typedef struct {
    struct _SDL_Haptic *haptic;
    int effect_id;
    uint8_t ready;
    uint8_t running;
    uint8_t direction_type;
    int32_t direction_x;
    int16_t applied_level;
    uint32_t applied_duration_ms;
    uint32_t effect_started_ms;
    int stop_before_update;
    uint64_t last_update_ms;
    uint32_t last_status_ms;
    uint8_t status_supported;
    uint8_t run_after_update;
    uint8_t checked_live_update;
} Gt6SdlFfbBackend;

/* Caller owns SDL subsystem initialization and the joystick lifetime.
 * Opening never starts the motor. Returns 0 only for a working CONSTANT
 * effect. Call close before disconnecting the joystick or quitting SDL. */
int gt6_sdl_ffb_open(Gt6SdlFfbBackend *out, struct _SDL_Joystick *joystick);
int gt6_sdl_ffb_open_name_fallback(Gt6SdlFfbBackend *b,
                                   struct _SDL_Joystick *joy,
                                   const char *joy_name);
void gt6_sdl_ffb_close(Gt6SdlFfbBackend *out);

/* Pump callbacks: GT6_PUMP_INFINITE_MS in native mode, finite effects only
 * for legacy diagnostics. Updates do not restart active effects. */
int gt6_sdl_ffb_send(void *context, int16_t level, uint32_t duration_ms);
void gt6_sdl_ffb_stop(void *context);

#ifdef __cplusplus
}
#endif
#endif
