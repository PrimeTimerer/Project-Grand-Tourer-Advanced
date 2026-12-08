/* SPDX-License-Identifier: MIT
 * Independently implemented from Logitech Force Feedback Protocol v1.6,
 * Classic Format, sections 3.1 and 3.2. No RPCS3 implementation code.
 */
#include "ffb_core.h"
#include <string.h>

static float clamp(float x, float limit)
{
    if (x > limit) return limit;
    if (x < -limit) return -limit;
    return x;
}

static int supported_type(unsigned type)
{
    return type == 0 || type == 1 || type == 2 || type == 3 ||
           type == 8 || type == 9 || type == 11 || type == 12 || type == 13;
}

void gt6_ffb_init(Gt6Ffb *ffb)
{
    if (!ffb) return;
    memset(ffb, 0, sizeof *ffb);
    ffb->gain = .20f;      /* legacy diagnostic default; native profile selects its own gain */
    ffb->watchdog_ms = 500;
    /* A G27 has a default menu spring even before SET_DEFAULT_SPRING (0x0e).
     * Mirror the initialized condition effect in RPCS3: full symmetric
     * coefficient/saturation. The motor is still muted until an explicit
     * 0x04 command AND a host opt-in enable. */
    ffb->default_spring[2] = 7;
    ffb->default_spring[3] = 7;
    ffb->default_spring[4] = 255;
}

/* Clear the guest effect session while retaining host gain, opt-in and
 * diagnostic counts. A newly attached driver must never play old effects. */
void gt6_ffb_reset_effects(Gt6Ffb *ffb)
{
    if (!ffb) return;
    const float gain = ffb->gain;
    const uint32_t watchdog = ffb->watchdog_ms;
    const uint32_t accepted = ffb->accepted_reports;
    const uint32_t unsupported = ffb->unsupported_reports;
    const int enabled = ffb->enabled;
    gt6_ffb_init(ffb);
    ffb->gain = gain;
    ffb->watchdog_ms = watchdog;
    ffb->accepted_reports = accepted;
    ffb->unsupported_reports = unsupported;
    ffb->enabled = enabled;
}

void gt6_ffb_enable(Gt6Ffb *ffb, int enabled)
{
    if (!ffb) return;
    if (ffb->enabled != (enabled != 0)) {
        ffb->received=0;
        for (unsigned s=0;s<GT6_FFB_SLOT_COUNT;s++)
            ffb->slots[s].playing=0;
        ffb->default_spring_on=0;
    }
    ffb->enabled = enabled != 0;
}

void gt6_ffb_set_gain(Gt6Ffb *ffb, float gain)
{
    if (!ffb) return;
    /* NaN is rejected. The host profile can use the complete 0..100% range. */
    if (!(gain >= 0.f)) gain = 0.f;
    ffb->gain = gain > 1.f ? 1.f : gain;
}

void gt6_ffb_set_watchdog(Gt6Ffb *ffb, uint32_t milliseconds)
{
    if (!ffb) return;
    /* 0 disables the diagnostic watchdog: a guest effect can legitimately
     * remain active while GT6 sends no further USB OUT commands. */
    if (!milliseconds) { ffb->watchdog_ms = 0; return; }
    if (milliseconds < 50) milliseconds = 50;
    if (milliseconds > 2000) milliseconds = 2000;
    ffb->watchdog_ms = milliseconds;
}

Gt6FfbResult gt6_ffb_report(Gt6Ffb *ffb, const uint8_t *report,
                            size_t length, uint64_t now_ms)
{
    if (!ffb || !report || length != GT6_FFB_REPORT_SIZE) return GT6_FFB_INVALID;
    const unsigned command = report[0] & 15;
    const unsigned mask = report[0] >> 4;

    switch (command) {
    case 0: /* download */
    case 1: /* download and play */
    case 12: /* refresh current force parameters (GT6 uses this too) */
        if (!mask) return GT6_FFB_INVALID;
        if ((report[1]==8 || report[1]==9) && !(mask&5u)) {
            /* Classic variable and ramp forces address F0/F2 only. An F1/F3
             * mask cannot download, refresh or stop another effect. */
            ++ffb->unsupported_reports;
            ffb->last_force_type=report[1];
            ffb->last_command=(uint8_t)command;
            return GT6_FFB_UNSUPPORTED;
        }
        for (unsigned s = 0; s < GT6_FFB_SLOT_COUNT; ++s) {
            if (!(mask & (1u << s)) || ((report[1]==8 || report[1]==9) && (s&1u))) continue;
            Gt6FfbSlot *slot = &ffb->slots[s];
            const uint8_t was_playing = slot->playing;
            const uint8_t was_loaded = slot->loaded;
            memcpy(slot->report, report, GT6_FFB_REPORT_SIZE);
            /* Variable and ramp reports target only F0/F2. */
            slot->loaded = supported_type(report[1]);
            slot->playing = slot->loaded &&
                (command == 1 || (command == 12 && (was_playing || !was_loaded)));
            slot->last_update_ms = now_ms;
        }
        if (!supported_type(report[1])) {
            ffb->unsupported_reports++;
            ffb->last_force_type=report[1];
            ffb->last_command=(uint8_t)command;
            return GT6_FFB_UNSUPPORTED;
        }
        break;
    case 2: /* play a previously downloaded force */
        for (unsigned s = 0; s < GT6_FFB_SLOT_COUNT; ++s) {
            if (!(mask & (1u << s))) continue;
            ffb->slots[s].playing = ffb->slots[s].loaded;
            ffb->slots[s].last_update_ms = now_ms;
        }
        break;
    case 3: /* stop force */
        for (unsigned s = 0; s < GT6_FFB_SLOT_COUNT; ++s)
            if (mask & (1u << s)) ffb->slots[s].playing = 0;
        break;
    case 4: /* default spring on: global command, not an effect-slot command */
        ffb->default_spring_on = 1;
        break;
    case 5: /* default spring off */
        ffb->default_spring_on = 0;
        break;
    case 14: /* set default spring; uses auto-centering parameters */
        memcpy(ffb->default_spring, report, GT6_FFB_REPORT_SIZE);
        break;
    default:
        ffb->unsupported_reports++;
        ffb->last_command=(uint8_t)command;
        return GT6_FFB_UNSUPPORTED;
    }

    ffb->last_command=(uint8_t)command;
    if (command == 0 || command == 1 || command == 12)
        ffb->last_force_type=report[1];
    ffb->accepted_reports++;
    ffb->last_report_ms = now_ms;
    ffb->received = 1;
    return GT6_FFB_ACCEPTED;
}

static float level_to_force(uint8_t level)
{
    /* Logitech Classic Protocol v1.6: 127 and 128 are both neutral;
     * 0x00 pushes RIGHT (+1.0f) and 0xFF pushes LEFT (-1.0f), unifying
     * constant/variable/ramp polarity with spring_condition(),
     * auto_center_force(), and damper_force() (+ = increasing wheel angle). */
    return level <= 127 ? (127.f - (float)level) / 127.f
                        : (128.f - (float)level) / 127.f;
}

static float coefficient(unsigned value, unsigned mask, int inverted)
{
    const float magnitude=(float)(value&mask)/(float)mask;
    return inverted ? -magnitude : magnitude;
}

static float spring_condition(float position, float lower, float upper,
                              float left, float right, float saturation)
{
    if (lower>upper || saturation<=0.f) return 0.f;
    const float p=clamp(position,1.f);
    const float force=p<lower ? (lower-p)*left :
                      p>upper ? (upper-p)*right : 0.f;
    return clamp(force,saturation);
}

static float spring_force(const uint8_t *r, float position, int high_res)
{
    const unsigned mask=high_res ? 15u : 7u;
    unsigned lower=r[2],upper=r[3];
    if (high_res) {
        lower=(lower<<3)|((r[5]>>1)&7u);
        upper=(upper<<3)|(r[5]>>5);
    }
    const float midpoint=high_res ? 1023.5f : 127.5f;
    return spring_condition(position,((float)lower-midpoint)/midpoint,
                            ((float)upper-midpoint)/midpoint,
                            coefficient(r[4],mask,r[5]&1),
                            coefficient(r[4]>>4,mask,r[5]&0x10),
                            (float)r[6]/255.f);
}

static float auto_center_force(const uint8_t *r,float position,int high_res)
{
    const unsigned mask=high_res ? 15u : 7u;
    return spring_condition(position,-1.f/255.f,1.f/255.f,
                            coefficient(r[2],mask,0),coefficient(r[3],mask,0),
                            (float)r[4]/255.f);
}

static float damper_force(const uint8_t *r, float velocity, int high_res)
{
    const unsigned mask=high_res ? 15u : 7u;
    const float speed=clamp(velocity,1.f);
    const float k=speed<0.f ? coefficient(r[2],mask,r[3]&1) :
                             coefficient(r[4],mask,r[5]&1);
    return clamp(-speed*k,high_res ? (float)r[6]/255.f : 1.f);
}

static float slot_force(const Gt6FfbSlot *slot_data, unsigned slot,
                        float position, float velocity, uint64_t now_ms)
{
    const uint8_t *r = slot_data->report;
    switch (r[1]) {
    case 0:  return level_to_force(r[2 + slot]);
    case 8: {
        /* Classic Variable Force: two unrelated lanes F0 and F2.
         * T=0 or S=0 gives a constant level, exactly the GT6 use case.
         * Otherwise each T main-loop periods changes L by one S step. */
        if (slot != 0 && slot != 2) return 0.f;
        const unsigned n = slot == 0 ? 0u : 1u;
        const uint8_t field = r[4 + n];
        const unsigned loops = field >> 4;
        const unsigned step = field & 15u;
        const unsigned direction = (r[6] >> (n * 4u)) & 1u;
        int level = r[2 + n];
        if (loops && step && now_ms >= slot_data->last_update_ms) {
            /* Steering wheels normally use a 2ms main loop (500Hz).
             * Saturate intermediate math to avoid overflow on stale reports. */
            uint64_t increments =
                (now_ms - slot_data->last_update_ms) / (2u * loops);
            if (increments > 255u) increments = 255u;
            int delta = (int)(increments * step);
            level += direction ? -delta : delta;
            if (level < 0) level = 0;
            if (level > 255) level = 255;
        }
        return level_to_force((uint8_t)level);
    }
    case 9: {
        /* Classic ramp: start at the selected end and stop at the target.
         * Unlike variable force, it does not persist at the final level. */
        const unsigned hi=r[2],lo=r[3],loops=r[5]>>4,step=r[5]&15u;
        if (hi<=lo || !loops || !step || now_ms<slot_data->last_update_ms)
            return 0.f;
        const uint64_t increments=(now_ms-slot_data->last_update_ms)/(2u*loops);
        const unsigned distance=hi-lo;
        if (increments>=(distance+step-1u)/step) return 0.f;
        const unsigned delta=(unsigned)increments*step;
        return level_to_force((uint8_t)((r[4]&1u) ? hi-delta : lo+delta));
    }
    case 1:  return spring_force(r, position, 0);
    case 2:  return damper_force(r, velocity, 0);
    case 3:  return auto_center_force(r,position,0);
    case 11: return spring_force(r,position,1);
    case 12: return damper_force(r,velocity,1);
    case 13: return auto_center_force(r,position,1);
    default: return 0.f;
    }
}

float gt6_ffb_force(const Gt6Ffb *ffb, float position,
                    float velocity, uint64_t now_ms)
{
    if (!ffb || !ffb->enabled || !ffb->received ||
        now_ms < ffb->last_report_ms ||
        (ffb->watchdog_ms &&
         now_ms - ffb->last_report_ms > ffb->watchdog_ms)) return 0.f;

    /* Drop invalid input rather than allowing NaN to escape into motor API. */
    if (!(position == position)) position = 0.f;
    if (!(velocity == velocity)) velocity = 0.f;

    float value = 0.f;
    for (unsigned s = 0; s < GT6_FFB_SLOT_COUNT; ++s)
        if (ffb->slots[s].playing)
            value += slot_force(&ffb->slots[s], s, position, velocity, now_ms);

    if (ffb->default_spring_on) {
        value += auto_center_force(ffb->default_spring,position,0);
    }
    return clamp(value, 1.f) * ffb->gain;
}
