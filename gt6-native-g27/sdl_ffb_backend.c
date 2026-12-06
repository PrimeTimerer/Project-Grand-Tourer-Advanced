/* SPDX-License-Identifier: MIT */
#include "sdl_ffb_backend.h"
#include "ffb_pump.h"
#include "perf_metrics.h"
#include <SDL2/SDL.h>
#include <string.h>

int gt6_sdl_ffb_open(Gt6SdlFfbBackend *b, SDL_Joystick *joy)
{
    if (!b || !joy) return -1;
    memset(b, 0, sizeof *b);
    b->effect_id = -1;
    if (SDL_JoystickIsHaptic(joy) != SDL_TRUE) return -1;
    b->haptic = SDL_HapticOpenFromJoystick(joy);
    if (!b->haptic) return -1;
    if (!(SDL_HapticQuery(b->haptic) & SDL_HAPTIC_CONSTANT)) {
        gt6_sdl_ffb_close(b);
        return -1;
    }

    SDL_HapticEffect effect;
    memset(&effect, 0, sizeof effect);
    effect.type = SDL_HAPTIC_CONSTANT;
    /* Physically confirmed on G HUB G29 (046d:c24f) in v1.0 diagnostic.
     * A CARTESIAN direction had never been physically qualified. */
    effect.constant.direction.type = SDL_HAPTIC_STEERING_AXIS;
    effect.constant.direction.dir[0] = 1;
    effect.constant.length = GT6_PUMP_HOLD_MS;
    effect.constant.level = 0;
    b->effect_id = SDL_HapticNewEffect(b->haptic, &effect);
    if (b->effect_id < 0) {
        gt6_sdl_ffb_close(b);
        return -1;
    }
    b->ready = 1;
    return 0;
}

void gt6_sdl_ffb_stop(void *context)
{
    Gt6SdlFfbBackend *b = (Gt6SdlFfbBackend *)context;
    if (!b || !b->haptic || b->effect_id < 0) return;
    if (b->running && SDL_HapticStopEffect(b->haptic,b->effect_id)<0) {
        /* Native indefinite effects do not expire. Release the device
         * rather than leaving an effect running after an unsuccessful stop. */
        SDL_HapticDestroyEffect(b->haptic,b->effect_id);
        SDL_HapticClose(b->haptic);
        b->haptic=NULL;
        b->effect_id=-1;
        b->ready=0;
    }
    b->running = 0;
    b->applied_level = 0;
    b->applied_duration_ms = 0;
    b->effect_started_ms = 0;
}

void gt6_sdl_ffb_close(Gt6SdlFfbBackend *b)
{
    if (!b) return;
    gt6_sdl_ffb_stop(b);
    if (b->haptic) {
        if (b->effect_id >= 0) SDL_HapticDestroyEffect(b->haptic, b->effect_id);
        SDL_HapticClose(b->haptic);
    }
    memset(b, 0, sizeof *b);
    b->effect_id = -1;
}

int gt6_sdl_ffb_send(void *context, int16_t level, uint32_t duration_ms)
{
    Gt6SdlFfbBackend *b = (Gt6SdlFfbBackend *)context;
    if (!b || !b->ready || !b->haptic || b->effect_id < 0 ||
        !duration_ms ||
        (duration_ms > GT6_PUMP_MAX_HOLD_MS && duration_ms != GT6_PUMP_INFINITE_MS) ||
        level == INT16_MIN ||
        (duration_ms != GT6_PUMP_INFINITE_MS &&
         (level > 16384 || level < -16384)))
        return -1;
    if (!level) {
        gt6_sdl_ffb_stop(b);
        return b->ready ? 0 : -1;
    }
    const uint32_t time=SDL_GetTicks();
    const int needs_update=!b->running || b->applied_level!=level ||
                           b->applied_duration_ms!=duration_ms;
    const int needs_run=!b->running ||
                        (duration_ms!=GT6_PUMP_INFINITE_MS &&
                         (uint32_t)(time-b->effect_started_ms) >= duration_ms*3u/4u);
    SDL_HapticEffect effect;
    if (needs_update) {
        memset(&effect, 0, sizeof effect);
        effect.type = SDL_HAPTIC_CONSTANT;
        effect.constant.direction.type = SDL_HAPTIC_STEERING_AXIS;
        effect.constant.direction.dir[0] = 1;
        effect.constant.length = duration_ms; /* Native: SDL_HAPTIC_INFINITY */
        effect.constant.level = level;
    }
    GT6_PERF_BEGIN(motor_begin);
    int failed=needs_update && SDL_HapticUpdateEffect(b->haptic, b->effect_id, &effect)<0;
    if (!failed && needs_run) {
        b->running=1; /* also attempt STOP if Run partially succeeds */
        failed=SDL_HapticRunEffect(b->haptic,b->effect_id,1)<0;
    }
    GT6_PERF_END(GT6_PERF_MOTOR_SEND,motor_begin);
    if (failed) {
        gt6_sdl_ffb_stop(b);
        return -1;
    }
    if (needs_run) b->effect_started_ms=time;
    b->applied_level=level;
    b->applied_duration_ms=duration_ms;
    b->running = 1;
    return 0;
}
