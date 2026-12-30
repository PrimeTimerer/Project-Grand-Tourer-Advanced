/* SPDX-License-Identifier: MIT */
#include "ffb_pump.h"
#include <stdlib.h>
#include <string.h>

/* Issue #101 (0241): Anti-oscillation damping for direct-drive wheels.
 * Applies viscous extra_damper AFTER EMA smoothing (zero phase lag), expands
 * damper authority for the 0..100 slider, and limits tiny stationary zero-
 * crossing reversals. Roll back cleanly with GT6_NATIVE_WHEEL_ANTI_OSC_0241=0. */
static int gt6_ffb_anti_osc241_on(void)
{
    const char *e = getenv("GT6_NATIVE_WHEEL_ANTI_OSC_0241");
    return !(e && e[0] == '0' && e[1] == '\0');
}

static void force_zero(Gt6FfbPump *p)
{
    if (!p) return;
    if (p->stop && p->active) p->stop(p->context);
    p->active = 0;
    p->last_level = 0;
    p->last_force = 0.f;
    p->smoothed_force = 0.f;
    p->has_tick = 0;
    p->last_send_ms = 0;
}

static int decoder_has_active_effect(const Gt6Ffb *decoder)
{
    if (decoder->default_spring_on) return 1;
    for (unsigned s = 0; s < GT6_FFB_SLOT_COUNT; ++s)
        if (decoder->slots[s].playing) return 1;
    return 0;
}

void gt6_ffb_pump_init(Gt6FfbPump *p, void *context,
                       Gt6FfbPumpSend send, Gt6FfbPumpStop stop)
{
    if (!p) return;
    memset(p, 0, sizeof *p);
    p->context = context;
    p->send = send;
    p->stop = stop;
    p->polarity = 1;
    p->max_force = .20f;
    p->slew_per_16ms = .03f;
    p->hold_ms = GT6_PUMP_HOLD_MS;
}

int gt6_ffb_pump_configure(Gt6FfbPump *p, float maximum,
                           uint32_t duration_ms, float slew_per_16ms)
{
    if (!p || p->enabled || !(maximum > 0.f && maximum <= .50f) ||
        duration_ms < 50 || duration_ms > GT6_PUMP_MAX_HOLD_MS ||
        !(slew_per_16ms >= .01f && slew_per_16ms <= .10f)) return -1;
    p->max_force = maximum;
    p->native_mode = 0;
    p->hold_ms = duration_ms;
    p->slew_per_16ms = slew_per_16ms;
    return 0;
}

int gt6_ffb_pump_configure_native(Gt6FfbPump *p, float maximum)
{
    if (!p || p->enabled || !(maximum >= 0.f && maximum <= 1.f)) return -1;
    p->native_mode = 1;
    p->max_force = maximum;
    p->hold_ms = GT6_PUMP_INFINITE_MS;
    p->slew_per_16ms = 0.f;
    return 0;
}

void gt6_ffb_pump_emergency_stop(Gt6FfbPump *p, Gt6Ffb *decoder)
{
    if (decoder) gt6_ffb_enable(decoder, 0);
    if (!p) return;
    p->enabled = 0;
    force_zero(p);
}

void gt6_ffb_pump_reset_fault(Gt6FfbPump *p)
{
    if (p && !p->enabled) p->faulted = 0;
}

int gt6_ffb_pump_enable(Gt6FfbPump *p, Gt6Ffb *decoder, int enable)
{
    if (!p || !decoder) return GT6_PUMP_FAULT;
    if (!enable) {
        gt6_ffb_pump_emergency_stop(p, decoder);
        return p->faulted ? GT6_PUMP_FAULT : GT6_PUMP_IDLE;
    }
    if (!p->send || !p->stop || p->faulted) {
        gt6_ffb_pump_emergency_stop(p, decoder);
        return GT6_PUMP_FAULT;
    }
    force_zero(p);
    if (p->faulted) {
        gt6_ffb_pump_emergency_stop(p, decoder);
        return GT6_PUMP_FAULT;
    }
    p->enabled = 1;
    gt6_ffb_enable(decoder, 0);
    gt6_ffb_enable(decoder, 1); /* Require a fresh guest report. */
    return GT6_PUMP_IDLE;
}

int gt6_ffb_pump_tick_snapshot(Gt6FfbPump *p, const Gt6Ffb *decoder,
                               float position, float velocity, uint64_t now_ms)
{
    if (!p || !decoder) return GT6_PUMP_FAULT;
    if (!p->enabled || p->faulted || !decoder->enabled ||
        !decoder->received || now_ms < decoder->last_report_ms ||
        (decoder->watchdog_ms &&
         now_ms - decoder->last_report_ms > decoder->watchdog_ms) ||
        (!p->native_mode && !(position > -0.85f && position < 0.85f)) ||
        (p->has_tick && now_ms < p->last_tick_ms) ||
        !decoder_has_active_effect(decoder)) {
        force_zero(p);           /* Watchdog and STOP are immediate, never smoothed. */
        return p->faulted ? GT6_PUMP_FAULT : GT6_PUMP_IDLE;
    }
    float desired = gt6_ffb_force(decoder, position, velocity, now_ms);
    /* Invalid values must not reach the motor. Full native output is
     * permitted; the legacy diagnostic path retains its separate ceiling. */
    if (!(desired >= -1.f && desired <= 1.f)) desired = 0.f;
    const int anti_osc = gt6_ffb_anti_osc241_on();
    if (!anti_osc) {
        if (p->extra_damper > 0.f && (velocity == velocity)) {
            float damp = -(p->extra_damper * 0.50f) * velocity;
            if (damp > 0.35f) damp = 0.35f;
            if (damp < -0.35f) damp = -0.35f;
            desired += damp;
            if (desired > 1.f) desired = 1.f;
            if (desired < -1.f) desired = -1.f;
        }
        if (p->polarity < 0) desired = -desired;
        if (desired > p->max_force) desired = p->max_force;
        if (desired < -p->max_force) desired = -p->max_force;
        if (p->smooth_tau_ms > 0.f) {
            uint64_t dt = p->has_tick ? (now_ms - p->last_tick_ms) : 8u;
            if (dt > 100u) dt = 100u;
            if (dt > 0u) {
                const float alpha = (float)dt / (p->smooth_tau_ms + (float)dt);
                p->smoothed_force += alpha * (desired - p->smoothed_force);
            }
            desired = p->smoothed_force;
            if (desired > p->max_force) desired = p->max_force;
            if (desired < -p->max_force) desired = -p->max_force;
        } else if (desired == 0.f) {
            force_zero(p);
            return p->faulted ? GT6_PUMP_FAULT : GT6_PUMP_IDLE;
        }
    } else {
        /* Smooth the guest force first, then apply bounded viscous damping
         * (zero EMA phase lag on the damper while keeping gain delay-safe for
         * direct-drive wheels over 4-15 ms USB/DI latency). */
        if (p->polarity < 0) desired = -desired;
        if (desired > p->max_force) desired = p->max_force;
        if (desired < -p->max_force) desired = -p->max_force;
        if (p->smooth_tau_ms > 0.f) {
            uint64_t dt = p->has_tick ? (now_ms - p->last_tick_ms) : 8u;
            if (dt > 100u) dt = 100u;
            if (dt > 0u) {
                const float alpha = (float)dt / (p->smooth_tau_ms + (float)dt);
                p->smoothed_force += alpha * (desired - p->smoothed_force);
            }
            desired = p->smoothed_force;
        }
        /* Pre-race / parked idle default spring: when no racing effect slot
         * is playing, suppress both the sharp center spring and delayed
         * velocity damping inside the resting band (+-0.025 ~= +-11 deg at
         * 900 deg lock) and soften idle damper gain so DD wheels stay calm
         * across the full 0..100% stability-damping slider. */
        int idle_default_spring = 0;
        if (p->native_mode && decoder->default_spring_on) {
            int any_slot = 0;
            for (unsigned s = 0; s < GT6_FFB_SLOT_COUNT; ++s)
                if (decoder->slots[s].playing) { any_slot = 1; break; }
            idle_default_spring = !any_slot;
        }
        if (idle_default_spring) {
            if (position > -0.025f && position < 0.025f &&
                velocity > -0.10f && velocity < 0.10f) {
                desired = 0.f;
                p->smoothed_force = 0.f;
            }
            if (p->extra_damper > 0.f && (velocity == velocity)) {
                /* Cap idle spring damping to the delay-stable zone (<=0.15). */
                float k = p->extra_damper * 0.50f;
                if (k > 0.15f) k = 0.15f;
                float damp = -k * velocity;
                if (damp > 0.25f) damp = 0.25f;
                if (damp < -0.25f) damp = -0.25f;
                if (p->polarity < 0) damp = -damp;
                desired += damp;
            }
        } else if (p->extra_damper > 0.f && (velocity == velocity)) {
            float damp = -(p->extra_damper * 0.50f) * velocity;
            if (damp > 0.35f) damp = 0.35f;
            if (damp < -0.35f) damp = -0.35f;
            if (p->polarity < 0) damp = -damp;
            desired += damp;
        }
        if (desired > p->max_force) desired = p->max_force;
        if (desired < -p->max_force) desired = -p->max_force;
        if (p->smooth_tau_ms <= 0.f && desired == 0.f) {
            force_zero(p);
            return p->faulted ? GT6_PUMP_FAULT : GT6_PUMP_IDLE;
        }
    }

    if (!p->native_mode) {
        /* Legacy diagnostic profile: rate-limit large steps. */
        uint64_t dt = p->has_tick ? now_ms - p->last_tick_ms : 16;
        if (dt > 32) dt = 32;
        float step = p->slew_per_16ms * ((float)dt / 16.f);
        if (step < .003f) step = .003f;
        if (desired > p->last_force + step) desired = p->last_force + step;
        if (desired < p->last_force - step) desired = p->last_force - step;
    }
    const int16_t level = (int16_t)(desired * 32767.f);
    if (!level) {
        force_zero(p);
        return p->faulted ? GT6_PUMP_FAULT : GT6_PUMP_IDLE;
    }
    p->last_tick_ms = now_ms;
    p->has_tick = 1;
    /* Native indefinite effects do not need periodic reactivation, and
     * sub-64-LSB (~0.2%) same-sign jitter does not warrant a DirectInput
     * round-trip. Arming, zeroing, sign flips, and stops always send. */
    const int diff = (int)level - (int)p->last_level;
    const int abs_diff = diff < 0 ? -diff : diff;
    const int same_sign_deadband =
        p->last_level != 0 && level != 0 &&
        ((level > 0) == (p->last_level > 0)) &&
        abs_diff < 64;
    if (p->active && (level == p->last_level || same_sign_deadband) &&
        (p->native_mode || now_ms - p->last_send_ms < 40)) return GT6_PUMP_IDLE;

    const int send_rc = p->send(p->context, level, p->hold_ms);
    if (send_rc == GT6_PUMP_SEND_DEFERRED) {
        /* Backend throttled this update without changing motor state; keep
         * p->last_level untouched so the next tick retries instead of idling
         * forever on a stale opposite-direction force. */
        return GT6_PUMP_IDLE;
    }
    if (send_rc != 0) {
        /* Fail closed and latch the error; no automatic motor re-arm. */
        p->faulted = 1;
        p->enabled = 0;
        if (p->stop) p->stop(p->context);
        p->active = 0;
        p->last_level = 0;
        p->last_force = 0.f;
        p->smoothed_force = 0.f;
        p->has_tick = 0;
        return GT6_PUMP_FAULT;
    }
    p->active = 1;
    p->last_level = level;
    p->last_force = desired;
    p->last_send_ms = now_ms;
    return GT6_PUMP_SENT;
}

int gt6_ffb_pump_tick(Gt6FfbPump *p, Gt6Ffb *decoder,
                      float position, float velocity, uint64_t now_ms)
{
    if (!p || !decoder) return GT6_PUMP_FAULT;
    const int result = gt6_ffb_pump_tick_snapshot(p, decoder, position, velocity, now_ms);
    if (result == GT6_PUMP_FAULT)
        gt6_ffb_enable(decoder, 0);
    return result;
}
