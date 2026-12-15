/* SPDX-License-Identifier: MIT */
#include "sdl_ffb_backend.h"
#include "ffb_pump.h"
#include "perf_metrics.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

static unsigned char ascii_lower(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + ('a' - 'A')) : c;
}

static int str_ieq(const char *a, const char *b)
{
    if (!a || !b) return 0;
    while (*a && *b) {
        if (ascii_lower((unsigned char)*a) != ascii_lower((unsigned char)*b))
            return 0;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static int str_icontains(const char *haystack, const char *needle)
{
    if (!haystack || !needle) return 0;
    const size_t nlen = strlen(needle);
    if (nlen < 6u) return 0;
    const size_t hlen = strlen(haystack);
    if (hlen < nlen) return 0;
    for (size_t i = 0; i + nlen <= hlen; ++i) {
        size_t j = 0;
        while (j < nlen &&
               ascii_lower((unsigned char)haystack[i + j]) ==
               ascii_lower((unsigned char)needle[j])) {
            ++j;
        }
        if (j == nlen) return 1;
    }
    return 0;
}

static int sdl_ffb_setup_haptic(Gt6SdlFfbBackend *b, SDL_Haptic *h)
{
    if (!b || !h) return -1;
    b->haptic = h;
    const unsigned int supported = SDL_HapticQuery(b->haptic);
    if (!(supported & SDL_HAPTIC_CONSTANT)) {
        gt6_sdl_ffb_close(b);
        return -1;
    }
    b->status_supported = (supported & SDL_HAPTIC_STATUS) != 0u ? 1u : 0u;
    b->last_status_ms = 0u;
    b->run_after_update = 0u;
    b->checked_live_update = 0u;
    if (supported & SDL_HAPTIC_AUTOCENTER)
        (void)SDL_HapticSetAutocenter(b->haptic, 0);
    if (supported & SDL_HAPTIC_GAIN)
        (void)SDL_HapticSetGain(b->haptic, 100);

    static const struct { uint8_t type; int32_t x; } k_dirs[3] = {
        { SDL_HAPTIC_STEERING_AXIS, 1 },
        { SDL_HAPTIC_CARTESIAN,     1 },
        { SDL_HAPTIC_POLAR,         9000 }
    };
    for (unsigned i = 0; i < sizeof k_dirs / sizeof k_dirs[0]; ++i) {
        SDL_HapticEffect effect;
        memset(&effect, 0, sizeof effect);
        effect.type = SDL_HAPTIC_CONSTANT;
        effect.constant.direction.type = k_dirs[i].type;
        effect.constant.direction.dir[0] = k_dirs[i].x;
        effect.constant.length = GT6_PUMP_HOLD_MS;
        effect.constant.level = 0;
        b->effect_id = SDL_HapticNewEffect(b->haptic, &effect);
        if (b->effect_id >= 0) {
            b->direction_type = k_dirs[i].type;
            b->direction_x = k_dirs[i].x;
            b->ready = 1;
            return 0;
        }
    }
    gt6_sdl_ffb_close(b);
    return -1;
}

int gt6_sdl_ffb_open(Gt6SdlFfbBackend *b, SDL_Joystick *joy)
{
    if (!b || !joy) return -1;
    memset(b, 0, sizeof *b);
    b->effect_id = -1;
    if (SDL_JoystickIsHaptic(joy) != SDL_TRUE) return -1;
    SDL_Haptic *h = SDL_HapticOpenFromJoystick(joy);
    if (!h) return -1;
    return sdl_ffb_setup_haptic(b, h);
}

int gt6_sdl_ffb_open_name_fallback(Gt6SdlFfbBackend *b, SDL_Joystick *joy,
                                   const char *joy_name)
{
    if (!b) return -1;
    if (joy && gt6_sdl_ffb_open(b, joy) == 0) return 0;
    memset(b, 0, sizeof *b);
    b->effect_id = -1;

    const int count = SDL_NumHaptics();
    if (count <= 0) return -1;

    if (joy_name && *joy_name) {
        for (int i = 0; i < count; ++i) {
            const char *hname = SDL_HapticName(i);
            if (hname && str_ieq(hname, joy_name)) {
                SDL_Haptic *h = SDL_HapticOpen(i);
                if (h && sdl_ffb_setup_haptic(b, h) == 0) return 0;
            }
        }
        for (int i = 0; i < count; ++i) {
            const char *hname = SDL_HapticName(i);
            if (hname && (str_icontains(hname, joy_name) ||
                          str_icontains(joy_name, hname))) {
                SDL_Haptic *h = SDL_HapticOpen(i);
                if (h && sdl_ffb_setup_haptic(b, h) == 0) return 0;
            }
        }
    }

    if (count == 1) {
        SDL_Haptic *h = SDL_HapticOpen(0);
        if (h && sdl_ffb_setup_haptic(b, h) == 0) return 0;
        return -1;
    }

    int sole_idx = -1;
    int constant_count = 0;
    for (int i = 0; i < count; ++i) {
        SDL_Haptic *probe = SDL_HapticOpen(i);
        if (!probe) continue;
        const unsigned int caps = SDL_HapticQuery(probe);
        SDL_HapticClose(probe);
        if (caps & SDL_HAPTIC_CONSTANT) {
            sole_idx = i;
            ++constant_count;
        }
    }
    if (constant_count == 1 && sole_idx >= 0) {
        SDL_Haptic *h = SDL_HapticOpen(sole_idx);
        if (h && sdl_ffb_setup_haptic(b, h) == 0) return 0;
    }
    return -1;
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
    b->last_status_ms = 0;
    b->checked_live_update = 0;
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

static void sdl_ffb_fill_effect(const Gt6SdlFfbBackend *b,
                                SDL_HapticEffect *effect,
                                int16_t level, uint32_t duration_ms)
{
    memset(effect, 0, sizeof *effect);
    effect->type = SDL_HAPTIC_CONSTANT;
    effect->constant.direction.type = b->direction_type;
    effect->constant.direction.dir[0] = b->direction_x;
    effect->constant.length = (duration_ms == (uint32_t)GT6_PUMP_INFINITE_MS)
                                  ? GT6_SDL_NATIVE_DURATION_MS
                                  : (Uint32)duration_ms;
    effect->constant.level = level;
}

int gt6_sdl_ffb_send(void *context, int16_t level, uint32_t duration_ms)
{
    Gt6SdlFfbBackend *b = (Gt6SdlFfbBackend *)context;
    const uint32_t infinite_ms = (uint32_t)GT6_PUMP_INFINITE_MS;
    if (!b || !b->ready || !b->haptic || b->effect_id < 0 ||
        !duration_ms ||
        (duration_ms > (uint32_t)GT6_PUMP_MAX_HOLD_MS && duration_ms != infinite_ms) ||
        level == INT16_MIN ||
        (duration_ms != infinite_ms &&
         (level > 16384 || level < -16384)))
        return -1;
    if (!level) {
        gt6_sdl_ffb_stop(b);
        return b->ready ? 0 : -1;
    }
    const uint32_t time = SDL_GetTicks();
    const Uint32 iterations = (duration_ms == infinite_ms)
                                  ? SDL_HAPTIC_INFINITY
                                  : 1u;
    const uint32_t renew_ms = (duration_ms == infinite_ms)
                                  ? (uint32_t)GT6_SDL_NATIVE_DURATION_MS
                                  : duration_ms;
    const int needs_update = !b->running || b->applied_level != level ||
                             b->applied_duration_ms != duration_ms;
    int needs_run = !b->running ||
                    ((uint32_t)(time - b->effect_started_ms) >= renew_ms * 3u / 4u);
    const int sign_flip = b->running &&
                          ((b->applied_level > 0 && level < 0) ||
                           (b->applied_level < 0 && level > 0));
    /* Poll playback liveness at <= 5 Hz when supported so effects silently
     * stopped by DirectInput/HID-PID drivers recover automatically. */
    if (b->running && b->status_supported && !needs_run &&
        (uint32_t)(time - b->last_status_ms) >= 200u) {
        const int st = SDL_HapticGetEffectStatus(b->haptic, b->effect_id);
        b->last_status_ms = time;
        if (st == 0) {
            static unsigned s_status_restart_logs = 0;
            if (s_status_restart_logs < 8u) {
                ++s_status_restart_logs;
                fprintf(stderr,
                        "[gt6-native-usb] FFB effect stopped by driver; restarting playback\n");
            }
            b->running = 0;
            needs_run = 1;
        }
    }
    /* When a driver requires Stop -> Update -> Run (latched after its first
     * DIERR_EFFECTPLAYING), enforce >= 16 ms on same-sign updates and >= 8 ms
     * even on sign flips to avoid rapid Stop -> Update -> Run storms during
     * ABS/brake oscillations, while STOP, zeroing, and re-arm run immediately. */
    if (b->stop_before_update && b->running && needs_update && !needs_run) {
        const uint32_t min_ms = sign_flip ? 8u : 16u;
        if ((uint32_t)(time - (uint32_t)b->last_update_ms) < min_ms)
            return GT6_PUMP_SEND_DEFERRED;
    }
    SDL_HapticEffect effect;
    if (needs_update)
        sdl_ffb_fill_effect(b, &effect, level, duration_ms);

    GT6_PERF_BEGIN(motor_begin);
    int failed = 0;
    if (needs_update) {
        const int was_running = b->running;
        if (was_running && b->stop_before_update) {
            /* Skip the wasted failing live SetParameters syscall once this
             * driver has already rejected updates while playing. */
            (void)SDL_HapticStopEffect(b->haptic, b->effect_id);
            b->running = 0;
            needs_run = 1;
        }
        if (SDL_HapticUpdateEffect(b->haptic, b->effect_id, &effect) < 0) {
            if (was_running) {
                if (b->running) {
                    /* DirectInput drivers may return DIERR_EFFECTPLAYING on
                     * live SetParameters. Latch stop_before_update and recover
                     * via Stop -> Update -> Run (or one Destroy -> NewEffect). */
                    b->stop_before_update = 1;
                    (void)SDL_HapticStopEffect(b->haptic, b->effect_id);
                    b->running = 0;
                    needs_run = 1;
                    if (SDL_HapticUpdateEffect(b->haptic, b->effect_id, &effect) < 0) {
                        SDL_HapticDestroyEffect(b->haptic, b->effect_id);
                        b->effect_id = SDL_HapticNewEffect(b->haptic, &effect);
                        if (b->effect_id < 0)
                            failed = 1;
                    }
                } else {
                    SDL_HapticDestroyEffect(b->haptic, b->effect_id);
                    b->effect_id = SDL_HapticNewEffect(b->haptic, &effect);
                    if (b->effect_id < 0)
                        failed = 1;
                }
            } else {
                failed = 1;
            }
        } else if (was_running && !b->stop_before_update && !needs_run) {
            if (b->run_after_update) {
                needs_run = 1;
            } else if (b->status_supported &&
                       (!b->checked_live_update ||
                        (sign_flip && (uint32_t)(time - b->last_status_ms) >= 50u))) {
                const int st = SDL_HapticGetEffectStatus(b->haptic, b->effect_id);
                b->last_status_ms = time;
                b->checked_live_update = 1;
                if (st == 0) {
                    fprintf(stderr,
                            "[gt6-native-usb] driver stopped effect on live update; latching restart-after-update\n");
                    b->run_after_update = 1;
                    b->running = 0;
                    needs_run = 1;
                }
            }
        }
    }
    if (!failed && needs_run) {
        b->running = 1; /* also attempt STOP if Run partially succeeds */
        failed = SDL_HapticRunEffect(b->haptic, b->effect_id, iterations) < 0;
    }
    GT6_PERF_END(GT6_PERF_MOTOR_SEND, motor_begin);
    if (failed) {
        gt6_sdl_ffb_stop(b);
        if (b->effect_id < 0) {
            b->ready = 0;
            b->applied_level = 0;
            b->applied_duration_ms = 0;
            b->effect_started_ms = 0;
            b->last_status_ms = 0;
            b->checked_live_update = 0;
        }
        return -1;
    }
    if (needs_update) b->last_update_ms = (uint64_t)time;
    if (needs_run) {
        b->effect_started_ms = time;
        b->last_status_ms = time;
    }
    b->applied_level = level;
    b->applied_duration_ms = duration_ms;
    b->running = 1;
    return 0;
}
