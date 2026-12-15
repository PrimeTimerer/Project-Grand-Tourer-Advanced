#include "../sdl_ffb_backend.h"
#include "../ffb_pump.h"
#include "fake_sdl/SDL2/SDL.h"
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>

/* Check the P/Invoke test package's explicitly marshalled Windows x64
 * SDL_HapticConstant fields against the public SDL2 C ABI layout. */
_Static_assert(offsetof(SDL_HapticConstant, direction)==4, "direction offset");
_Static_assert(offsetof(SDL_HapticConstant, direction.dir[0])==8, "X axis offset");
_Static_assert(offsetof(SDL_HapticConstant, length)==20, "duration offset");
_Static_assert(offsetof(SDL_HapticConstant, level)==30, "force offset");
_Static_assert(offsetof(SDL_HapticConstant, attack_length)==32, "attack duration offset");
_Static_assert(offsetof(SDL_HapticConstant, attack_level)==34, "attack force offset");
_Static_assert(offsetof(SDL_HapticConstant, fade_length)==36, "fade duration offset");
_Static_assert(offsetof(SDL_HapticConstant, fade_level)==38, "fade force offset");

static SDL_Haptic device = {1};
static SDL_Haptic fallback_devices[3] = { {1}, {1}, {1} };
static SDL_Joystick joystick = {1};
static SDL_HapticEffect effect_seen;
static SDL_HapticEffect create_seen;
static Uint32 iterations_seen;
static int open_count, close_count, create_count, update_count, run_count;
static int stop_count, destroy_count, autocenter_count, gain_count, status_query_count;
static int last_autocenter = -1, last_gain = -1;
static unsigned int query_caps = SDL_HAPTIC_CONSTANT;
static unsigned int reject_dir_mask;
static int active_effect_id = 7;
static int next_effect_id = 7;
static int effect_playing;
static int expect_zero_create = 1;
static int fail_update, fail_update_while_running, fail_run, fail_stop, fail_recreate;
static int stop_on_live_update, stop_on_sign_flip, fail_status_query;
static int16_t last_updated_level;
static int fake_num_haptics;
static const char *fake_haptic_names[3];
static unsigned int fake_haptic_caps[3];
static Uint32 fake_now_ms;

Uint32 SDL_GetTicks(void) { return fake_now_ms; }

int SDL_NumHaptics(void) { return fake_num_haptics; }
const char *SDL_HapticName(int idx)
{
    if (idx < 0 || idx >= fake_num_haptics) return NULL;
    return fake_haptic_names[idx];
}
SDL_Haptic *SDL_HapticOpen(int idx)
{
    if (idx < 0 || idx >= fake_num_haptics) return NULL;
    ++open_count;
    return &fallback_devices[idx];
}

int SDL_JoystickIsHaptic(SDL_Joystick *j) { return j && j->alive; }
SDL_Haptic *SDL_HapticOpenFromJoystick(SDL_Joystick *j)
{ if (!j || !j->alive) return NULL; ++open_count; return &device; }
unsigned int SDL_HapticQuery(SDL_Haptic *h)
{
    if (!h) return 0;
    for (int i = 0; i < 3; ++i)
        if (h == &fallback_devices[i]) return fake_haptic_caps[i];
    return query_caps;
}
int SDL_HapticSetAutocenter(SDL_Haptic *h, int autocenter)
{ assert(h); ++autocenter_count; last_autocenter = autocenter; return 0; }
int SDL_HapticSetGain(SDL_Haptic *h, int gain)
{ assert(h); ++gain_count; last_gain = gain; return 0; }
int SDL_HapticNewEffect(SDL_Haptic *h, SDL_HapticEffect *e)
{
    assert(h && e);
    if (expect_zero_create)
        assert(e->constant.level == 0 && e->constant.length == GT6_PUMP_HOLD_MS);
    if (fail_recreate && !expect_zero_create) return -1;
    if (e->constant.direction.type < 32u &&
        (reject_dir_mask & (1u << e->constant.direction.type)))
        return -1;
    create_seen = *e;
    ++create_count;
    active_effect_id = next_effect_id++;
    return active_effect_id;
}
int SDL_HapticUpdateEffect(SDL_Haptic *h, int id, SDL_HapticEffect *e)
{
    assert(h && id == active_effect_id && e);
    const int16_t prev_level = last_updated_level;
    effect_seen = *e;
    last_updated_level = e->constant.level;
    ++update_count;
    if (fail_update) return -1;
    if (fail_update_while_running && effect_playing) return -1;
    if (effect_playing && stop_on_live_update) {
        effect_playing = 0;
    } else if (effect_playing && stop_on_sign_flip &&
               ((prev_level > 0 && e->constant.level < 0) ||
                (prev_level < 0 && e->constant.level > 0))) {
        effect_playing = 0;
    }
    return 0;
}
int SDL_HapticRunEffect(SDL_Haptic *h, int id, Uint32 iterations)
{
    assert(h && id == active_effect_id);
    assert(iterations == 1u || iterations == SDL_HAPTIC_INFINITY);
    iterations_seen = iterations;
    ++run_count;
    if (fail_run) return -1;
    effect_playing = 1;
    return 0;
}
int SDL_HapticStopEffect(SDL_Haptic *h, int id)
{
    assert(h && id == active_effect_id);
    ++stop_count;
    effect_playing = 0;
    return fail_stop ? -1 : 0;
}
int SDL_HapticGetEffectStatus(SDL_Haptic *h, int id)
{
    assert(h && id == active_effect_id);
    ++status_query_count;
    if (fail_status_query) return -1;
    return effect_playing ? 1 : 0;
}
void SDL_HapticDestroyEffect(SDL_Haptic *h, int id)
{
    assert(h && id == active_effect_id);
    effect_playing = 0;
    ++destroy_count;
}
void SDL_HapticClose(SDL_Haptic *h) { assert(h); ++close_count; }

int main(void)
{
    Gt6SdlFfbBackend b;
    memset(&b, 0xFE, sizeof b);
    query_caps = 0;
    assert(gt6_sdl_ffb_open(&b, &joystick) < 0);
    assert(!b.ready && !b.haptic);
    assert(open_count == 1 && close_count == 1 && create_count == 0);
    assert(autocenter_count == 0 && gain_count == 0);

    query_caps = SDL_HAPTIC_CONSTANT | SDL_HAPTIC_AUTOCENTER | SDL_HAPTIC_GAIN;
    assert(gt6_sdl_ffb_open(&b, &joystick) == 0);
    assert(b.ready && b.effect_id == 7 && !b.running);
    assert(b.direction_type == SDL_HAPTIC_STEERING_AXIS && b.direction_x == 1);
    assert(autocenter_count == 1 && last_autocenter == 0);
    assert(gain_count == 1 && last_gain == 100);
    assert(run_count == 0); /* Opening must never move hardware. */
    assert(gt6_sdl_ffb_send(&b, 1000, 0) < 0);
    assert(gt6_sdl_ffb_send(&b, 1000, 1001) < 0);
    assert(gt6_sdl_ffb_send(&b, 16385, 100) < 0);
    assert(gt6_sdl_ffb_send(&b, -16385, 100) < 0);
    assert(run_count == 0);
    assert(gt6_sdl_ffb_send(&b, 16384, 250) == 0);
    assert(effect_seen.constant.length == 250 && effect_seen.constant.level == 16384);
    assert(iterations_seen == 1u);
    gt6_sdl_ffb_stop(&b); /* Exercise 50% separately from legacy 20% counters. */
    run_count = stop_count = 0;
    assert(gt6_sdl_ffb_send(&b, 6553, 100) == 0);
    assert(effect_seen.type == SDL_HAPTIC_CONSTANT);
    assert(effect_seen.constant.direction.type == SDL_HAPTIC_STEERING_AXIS);
    assert(effect_seen.constant.direction.dir[0] == 1);
    assert(effect_seen.constant.length == 100 && effect_seen.constant.level == 6553);
    assert(iterations_seen == 1u);
    assert(b.running && run_count == 1);
    assert(gt6_sdl_ffb_send(&b, -5000, 60) == 0);
    assert(effect_seen.constant.length == 60 && effect_seen.constant.level == -5000);
    assert(run_count == 1); /* Change force without restarting active effect. */
    const int updates_after_change = update_count;
    assert(gt6_sdl_ffb_send(&b, -5000, 60) == 0);
    assert(run_count == 1 && update_count == updates_after_change);
    fake_now_ms = 50; /* Re-arm once before the 60-ms finite effect expires. */
    assert(gt6_sdl_ffb_send(&b, -5000, 60) == 0);
    assert(run_count == 2);
    gt6_sdl_ffb_stop(&b);
    assert(!b.running && stop_count == 1);
    assert(gt6_sdl_ffb_send(&b, 0, 50) == 0 && stop_count == 1 && run_count == 2);
    fail_run = 1;
    assert(gt6_sdl_ffb_send(&b, 1000, 100) < 0 && !b.running);
    assert(stop_count == 2);
    fail_run = 0; fail_update = 1;
    assert(gt6_sdl_ffb_send(&b, 1000, 100) < 0 && !b.running);
    assert(stop_count == 2);
    fail_update = 0;
    gt6_sdl_ffb_close(&b);
    assert(close_count == 2 && destroy_count == 1 && b.haptic == NULL && !b.ready);
    assert(gt6_sdl_ffb_send(&b, 1000, 100) < 0);

    /* Native mode: finite 30s constant duration + SDL_HAPTIC_INFINITY iterations.
     * Live updates within < 22.5s do not restart playback; at >= 22.5s (3/4 of
     * GT6_SDL_NATIVE_DURATION_MS) playback renews before DirectInput 30s expiry. */
    assert(gt6_sdl_ffb_open(&b, &joystick) == 0);
    assert(!b.status_supported);
    const int runs_before_native = run_count;
    fake_now_ms = 1000;
    assert(gt6_sdl_ffb_send(&b, 32767, GT6_PUMP_INFINITE_MS) == 0);
    assert(effect_seen.constant.length == GT6_SDL_NATIVE_DURATION_MS);
    assert(iterations_seen == SDL_HAPTIC_INFINITY);
    assert(effect_seen.constant.level == 32767 && run_count == runs_before_native + 1);
    assert(b.effect_started_ms == 1000u && b.last_status_ms == 1000u);
    fake_now_ms = 20000; /* 19.0 s < 22.5 s -> live update only, no RunEffect */
    assert(gt6_sdl_ffb_send(&b, -16000, GT6_PUMP_INFINITE_MS) == 0);
    assert(effect_seen.constant.length == GT6_SDL_NATIVE_DURATION_MS);
    assert(effect_seen.constant.level == -16000 && run_count == runs_before_native + 1);
    fake_now_ms = 1000u + (GT6_SDL_NATIVE_DURATION_MS * 3u / 4u); /* 23500 ms -> renew! */
    assert(gt6_sdl_ffb_send(&b, -32767, GT6_PUMP_INFINITE_MS) == 0);
    assert(effect_seen.constant.length == GT6_SDL_NATIVE_DURATION_MS);
    assert(iterations_seen == SDL_HAPTIC_INFINITY);
    assert(effect_seen.constant.level == -32767 && run_count == runs_before_native + 2);
    assert(b.effect_started_ms == fake_now_ms && b.last_status_ms == fake_now_ms);
    assert(status_query_count == 0); /* never queried when status_supported == 0 */
    fake_now_ms = 2000000;
    assert(gt6_sdl_ffb_send(&b, -30000, GT6_PUMP_INFINITE_MS) == 0);
    assert(run_count == runs_before_native + 3);
    assert(b.effect_started_ms == 2000000u && b.last_status_ms == 2000000u);

    /* DIERR_EFFECTPLAYING recovery: Stop -> Update -> Run (native iterations),
     * latching stop_before_update so subsequent updates skip the wasted failing
     * live SetParameters call and throttle same-sign updates to >= 16 ms. */
    fail_update_while_running = 1;
    assert(!b.stop_before_update);
    const int stops_before_recover = stop_count;
    const int runs_before_recover = run_count;
    assert(gt6_sdl_ffb_send(&b, 12000, GT6_PUMP_INFINITE_MS) == 0);
    assert(b.stop_before_update == 1);
    assert(stop_count == stops_before_recover + 1);
    assert(run_count == runs_before_recover + 1);
    assert(iterations_seen == SDL_HAPTIC_INFINITY);
    assert(effect_seen.constant.level == 12000 && b.running);

    /* Same-sign update within < 16 ms is throttled (returns DEFERRED, zero extra syscalls). */
    fake_now_ms += 5;
    const int updates_before_throttle = update_count;
    const int stops_before_throttle = stop_count;
    const int runs_before_throttle = run_count;
    assert(gt6_sdl_ffb_send(&b, 14000, GT6_PUMP_INFINITE_MS) == GT6_PUMP_SEND_DEFERRED);
    assert(update_count == updates_before_throttle);
    assert(stop_count == stops_before_throttle);
    assert(run_count == runs_before_throttle);

    /* After >= 16 ms: Stop -> Update -> Run directly (ONLY 1 Update, not 2!). */
    fake_now_ms += 12; /* total +17 ms */
    assert(gt6_sdl_ffb_send(&b, 14000, GT6_PUMP_INFINITE_MS) == 0);
    assert(stop_count == stops_before_throttle + 1);
    assert(update_count == updates_before_throttle + 1);
    assert(run_count == runs_before_throttle + 1);
    assert(effect_seen.constant.level == 14000);

    /* Sign-flip update under stop_before_update enforces >= 8 ms floor
     * (prevents 4 ms ABS/brake Stop->Update->Run storms) while still firing
     * faster than the 16 ms same-sign floor. */
    fake_now_ms += 4;
    const int stops_before_flip = stop_count;
    const int updates_before_flip = update_count;
    const int runs_before_flip = run_count;
    assert(gt6_sdl_ffb_send(&b, -12000, GT6_PUMP_INFINITE_MS) == GT6_PUMP_SEND_DEFERRED);
    assert(stop_count == stops_before_flip);
    assert(update_count == updates_before_flip);
    assert(run_count == runs_before_flip);
    fake_now_ms += 4; /* total +8 ms (< 16 ms same-sign floor) -> allowed! */
    assert(gt6_sdl_ffb_send(&b, -12000, GT6_PUMP_INFINITE_MS) == 0);
    assert(stop_count == stops_before_flip + 1);
    assert(update_count == updates_before_flip + 1);
    assert(run_count == runs_before_flip + 1);
    assert(effect_seen.constant.level == -12000);

    /* Zero / STOP within < 16 ms also bypasses throttle immediately! */
    fake_now_ms += 2;
    assert(gt6_sdl_ffb_send(&b, 0, GT6_PUMP_INFINITE_MS) == 0);
    assert(!b.running);
    /* Re-arm immediately after STOP (even < 16 ms) with 12000. */
    assert(gt6_sdl_ffb_send(&b, 12000, GT6_PUMP_INFINITE_MS) == 0);
    assert(b.running && b.applied_level == 12000);
    fail_update_while_running = 0;

    /* Persistent UpdateEffect failure while running -> Destroy + NewEffect + Run. */
    fake_now_ms += 8; /* past 8 ms sign-flip floor under stop_before_update */
    fail_update = 1;
    expect_zero_create = 0;
    const int prev_id = b.effect_id;
    const int destroys_before_recreate = destroy_count;
    const int runs_before_recreate = run_count;
    assert(gt6_sdl_ffb_send(&b, -9000, GT6_PUMP_INFINITE_MS) == 0);
    assert(destroy_count == destroys_before_recreate + 1);
    assert(b.effect_id != prev_id && b.running);
    assert(create_seen.constant.level == -9000);
    assert(create_seen.constant.length == GT6_SDL_NATIVE_DURATION_MS);
    assert(run_count == runs_before_recreate + 1 && iterations_seen == SDL_HAPTIC_INFINITY);

    /* Recreate also fails -> returns -1 and marks backend unready. */
    fake_now_ms += 8;
    fail_recreate = 1;
    assert(gt6_sdl_ffb_send(&b, 4000, GT6_PUMP_INFINITE_MS) < 0);
    assert(!b.running && !b.ready && b.effect_id == -1);
    fail_update = 0;
    fail_recreate = 0;
    expect_zero_create = 1;
    gt6_sdl_ffb_close(&b);

    /* Unsuccessful stop releases device cleanly. */
    assert(gt6_sdl_ffb_open(&b, &joystick) == 0);
    assert(gt6_sdl_ffb_send(&b, 32767, GT6_PUMP_INFINITE_MS) == 0);
    const int closes_before_fail_stop = close_count;
    const int destroys_before_fail_stop = destroy_count;
    fail_stop = 1;
    gt6_sdl_ffb_stop(&b);
    assert(!b.running && !b.ready && !b.haptic && b.effect_id == -1);
    assert(close_count == closes_before_fail_stop + 1);
    assert(destroy_count == destroys_before_fail_stop + 1);
    assert(gt6_sdl_ffb_send(&b, 32767, GT6_PUMP_INFINITE_MS) < 0);
    gt6_sdl_ffb_close(&b);
    fail_stop = 0;

    /* Direction fallbacks: STEERING_AXIS -> CARTESIAN -> POLAR(9000). */
    reject_dir_mask = (1u << SDL_HAPTIC_STEERING_AXIS);
    assert(gt6_sdl_ffb_open(&b, &joystick) == 0);
    assert(b.direction_type == SDL_HAPTIC_CARTESIAN && b.direction_x == 1);
    assert(gt6_sdl_ffb_send(&b, 5000, 100) == 0);
    assert(effect_seen.constant.direction.type == SDL_HAPTIC_CARTESIAN);
    assert(effect_seen.constant.direction.dir[0] == 1);
    gt6_sdl_ffb_close(&b);

    reject_dir_mask = (1u << SDL_HAPTIC_STEERING_AXIS) | (1u << SDL_HAPTIC_CARTESIAN);
    assert(gt6_sdl_ffb_open(&b, &joystick) == 0);
    assert(b.direction_type == SDL_HAPTIC_POLAR && b.direction_x == 9000);
    assert(gt6_sdl_ffb_send(&b, 5000, 100) == 0);
    assert(effect_seen.constant.direction.type == SDL_HAPTIC_POLAR);
    assert(effect_seen.constant.direction.dir[0] == 9000);
    gt6_sdl_ffb_close(&b);

    reject_dir_mask = (1u << SDL_HAPTIC_STEERING_AXIS) |
                      (1u << SDL_HAPTIC_CARTESIAN) |
                      (1u << SDL_HAPTIC_POLAR);
    assert(gt6_sdl_ffb_open(&b, &joystick) < 0);
    assert(!b.ready && !b.haptic);
    reject_dir_mask = 0;

    /* Name-based and sole-constant haptic fallback (WGI joystick recovery). */
    SDL_Joystick wgi_joy = {0}; /* SDL_JoystickIsHaptic returns 0 */
    fake_num_haptics = 2;
    fake_haptic_names[0] = "Xbox Gamepad";
    fake_haptic_caps[0] = 0; /* rumble only, no CONSTANT */
    fake_haptic_names[1] = "Logitech G HUB PRO Racing Wheel for Xbox and PC (USB)";
    fake_haptic_caps[1] = SDL_HAPTIC_CONSTANT | SDL_HAPTIC_GAIN;
    assert(gt6_sdl_ffb_open_name_fallback(&b, &wgi_joy,
               "Logitech G HUB PRO Racing Wheel for Xbox and PC") == 0);
    assert(b.ready && b.haptic == &fallback_devices[1]);
    gt6_sdl_ffb_close(&b);

    /* Unmatched name still recovers when there is a sole CONSTANT haptic device. */
    assert(gt6_sdl_ffb_open_name_fallback(&b, &wgi_joy, "Generic Wheel") == 0);
    assert(b.ready && b.haptic == &fallback_devices[1]);
    gt6_sdl_ffb_close(&b);

    /* Ambiguous multiple CONSTANT devices with unmatched name must fail safely. */
    fake_haptic_caps[0] = SDL_HAPTIC_CONSTANT;
    assert(gt6_sdl_ffb_open_name_fallback(&b, &wgi_joy, "Unrelated Name") < 0);
    assert(!b.ready && !b.haptic);

    /* Live playback status watchdog (SDL_HAPTIC_STATUS): catches silently
     * stopped effects every >= 200 ms, even when level/duration is unchanged,
     * and ignores transient -1 status query errors. */
    query_caps = SDL_HAPTIC_CONSTANT | SDL_HAPTIC_AUTOCENTER |
                 SDL_HAPTIC_GAIN | SDL_HAPTIC_STATUS;
    status_query_count = 0;
    stop_on_live_update = 0;
    stop_on_sign_flip = 0;
    fail_status_query = 0;
    assert(gt6_sdl_ffb_open(&b, &joystick) == 0);
    assert(b.status_supported == 1 && !b.run_after_update && !b.checked_live_update);
    fake_now_ms = 1000;
    const int runs_wd0 = run_count;
    assert(gt6_sdl_ffb_send(&b, 10000, GT6_PUMP_INFINITE_MS) == 0);
    assert(run_count == runs_wd0 + 1 && effect_playing == 1);
    assert(b.effect_started_ms == 1000u && b.last_status_ms == 1000u);
    /* First live update checks status once (playing == 1 -> no restart). */
    fake_now_ms = 1008;
    assert(gt6_sdl_ffb_send(&b, 11000, GT6_PUMP_INFINITE_MS) == 0);
    assert(status_query_count == 1 && b.checked_live_update == 1);
    assert(!b.run_after_update && run_count == runs_wd0 + 1);
    /* Subsequent same-sign live update within < 200 ms makes zero status queries. */
    fake_now_ms = 1100;
    assert(gt6_sdl_ffb_send(&b, 12000, GT6_PUMP_INFINITE_MS) == 0);
    assert(status_query_count == 1 && run_count == runs_wd0 + 1);
    /* Driver silently stops playback; watchdog detects at >= 200 ms and restarts. */
    effect_playing = 0;
    fake_now_ms = 1208;
    assert(gt6_sdl_ffb_send(&b, 13000, GT6_PUMP_INFINITE_MS) == 0);
    assert(status_query_count == 2);
    assert(run_count == runs_wd0 + 2 && effect_playing == 1 && b.running);
    assert(b.effect_started_ms == 1208u && b.last_status_ms == 1208u);
    /* Watchdog also recovers when level & duration are unchanged (needs_update == 0). */
    effect_playing = 0;
    fake_now_ms = 1408;
    assert(gt6_sdl_ffb_send(&b, 13000, GT6_PUMP_INFINITE_MS) == 0);
    assert(status_query_count == 3);
    assert(run_count == runs_wd0 + 3 && effect_playing == 1);
    /* Status query error (-1) must NOT trigger a spurious restart. */
    fail_status_query = 1;
    fake_now_ms = 1608;
    assert(gt6_sdl_ffb_send(&b, 13500, GT6_PUMP_INFINITE_MS) == 0);
    assert(status_query_count == 4 && run_count == runs_wd0 + 3);
    fail_status_query = 0;
    gt6_sdl_ffb_close(&b);

    /* Post-live-update detection & run_after_update latch: driver returns DI_OK
     * from SetParameters(0x3D9) without DIEP_START, silently stopping the effect. */
    stop_on_live_update = 1;
    status_query_count = 0;
    assert(gt6_sdl_ffb_open(&b, &joystick) == 0);
    assert(b.status_supported == 1 && !b.run_after_update);
    fake_now_ms = 2000;
    const int runs_rau0 = run_count;
    assert(gt6_sdl_ffb_send(&b, 8000, GT6_PUMP_INFINITE_MS) == 0);
    assert(run_count == runs_rau0 + 1 && effect_playing == 1);
    /* First live update stops effect -> immediately detected, latched, restarted. */
    fake_now_ms = 2008;
    assert(gt6_sdl_ffb_send(&b, 9000, GT6_PUMP_INFINITE_MS) == 0);
    assert(status_query_count == 1);
    assert(b.run_after_update == 1 && b.checked_live_update == 1);
    assert(run_count == runs_rau0 + 2 && effect_playing == 1 && b.running);
    assert(b.effect_started_ms == 2008u && b.last_status_ms == 2008u);
    /* Subsequent live update uses latched run_after_update with zero status query. */
    fake_now_ms = 2016;
    assert(gt6_sdl_ffb_send(&b, 10000, GT6_PUMP_INFINITE_MS) == 0);
    assert(status_query_count == 1);
    assert(run_count == runs_rau0 + 3 && effect_playing == 1);
    /* gt6_sdl_ffb_stop() zeroes last_status_ms & checked_live_update while
     * keeping status_supported and latched run_after_update across restarts. */
    gt6_sdl_ffb_stop(&b);
    assert(b.last_status_ms == 0u && b.checked_live_update == 0u);
    assert(b.status_supported == 1u && b.run_after_update == 1u);
    /* gt6_sdl_ffb_close() clears all state. */
    gt6_sdl_ffb_close(&b);
    assert(!b.status_supported && !b.run_after_update && !b.checked_live_update &&
           !b.last_status_ms && !b.stop_before_update);
    stop_on_live_update = 0;

    /* Sign-flip silent stop detection (corner-braking force reversal): same-sign
     * live updates stay playing, only a sign flip stops the effect -> detected
     * immediately on sign flip (>= 50 ms) and latched into run_after_update. */
    stop_on_sign_flip = 1;
    status_query_count = 0;
    assert(gt6_sdl_ffb_open(&b, &joystick) == 0);
    fake_now_ms = 3000;
    const int runs_sf0 = run_count;
    assert(gt6_sdl_ffb_send(&b, 10000, GT6_PUMP_INFINITE_MS) == 0);
    assert(run_count == runs_sf0 + 1 && effect_playing == 1);
    /* Same-sign live update: checked once, stays playing, run_after_update stays 0. */
    fake_now_ms = 3008;
    assert(gt6_sdl_ffb_send(&b, 12000, GT6_PUMP_INFINITE_MS) == 0);
    assert(status_query_count == 1 && !b.run_after_update && effect_playing == 1);
    /* Corner-braking sign flip at >= 50 ms: silently stops effect -> caught & latched! */
    fake_now_ms = 3060;
    assert(gt6_sdl_ffb_send(&b, -12000, GT6_PUMP_INFINITE_MS) == 0);
    assert(status_query_count == 2);
    assert(b.run_after_update == 1 && effect_playing == 1 && b.running);
    assert(run_count == runs_sf0 + 2);
    assert(b.effect_started_ms == 3060u && b.last_status_ms == 3060u);
    gt6_sdl_ffb_close(&b);
    stop_on_sign_flip = 0;

    puts("SDL FFB backend: all tests passed (mock SDL2)");
    return 0;
}
