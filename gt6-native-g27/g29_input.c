/* SPDX-License-Identifier: MIT */
#include "g29_input.h"
#include <string.h>

static uint8_t pedal(int16_t axis, int rests_high)
{
    uint32_t v = (uint32_t)((int32_t)axis + 32768);
    if (rests_high) v = 65535u - v;
    return (uint8_t)((v * 255u + 32767u) / 65535u);
}

static uint8_t hat_direction(uint8_t bits)
{
    /* Native G27: N=0, NE=1, E=2, SE=3, S=4, SW=5, W=6, NW=7.
     * Both opposite directions pressed or invalid bitmask -> released. */
    static const uint8_t table[16] = {
        8,0,2,1,4,8,3,8,6,7,8,8,5,8,8,8
    };
    return bits < 16 ? table[bits] : 8;
}

void gt6_g29_decode_buttons(Gt6G29RawInput *raw, uint32_t pressed)
{
    if (!raw) return;
    raw->g27_buttons |= pressed&0xfffu; /* First 12 match logical G27 order. */
    if (pressed&(1u<<19)) raw->g27_buttons|=GT6_G27_L4; /* plus */
    if (pressed&(1u<<20)) raw->g27_buttons|=GT6_G27_L5; /* minus */
    if (pressed&(1u<<21)) raw->g27_buttons|=GT6_G27_R4; /* dial clockwise */
    if (pressed&(1u<<22)) raw->g27_buttons|=GT6_G27_R5;
    raw->gear=0;
    raw->reverse=!!(pressed&(1u<<18));
    if (!raw->reverse)
        for (unsigned i=0;i<6;i++)
            if (pressed&(1u<<(12+i))) { raw->gear=(uint8_t)(i+1); break; }
}

/* GIMX/GT5/RPCS3 native report includes the analog lever coordinates. */
static const uint8_t k_shifter_xy[8][2] = {
    {128,128},{0x30,0xb7},{0x30,0x32},{0x80,0xb7},
    {0x80,0x32},{0xb3,0xb7},{0xb3,0x32},{0xaa,0x32}
};

static const uint32_t k_g27_button_mask = ((uint32_t)GT6_G27_STICK_DOWN << 1) - 1u;

static float clamp_unit(float x)
{
    if (!(x == x)) return 0.f;
    if (x < -1.f) return -1.f;
    if (x > 1.f) return 1.f;
    return x;
}

static float clamp01(float x)
{
    if (!(x >= 0.f)) return 0.f;
    if (x > 1.f) return 1.f;
    return x;
}

void gt6_g29_to_g27(const Gt6G29RawInput *raw, Gt6G27Input *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->steering = 8192;
    out->hat = 8;
    out->shifter_x = out->shifter_y = 128;
    if (!raw) return;
    const uint32_t steering = (uint32_t)((int32_t)raw->steer + 32768);
    out->steering = (uint16_t)((steering * 16383u + 32767u) / 65535u);
    out->throttle = pedal(raw->throttle, raw->throttle_rests_high);
    out->brake = pedal(raw->brake, raw->brake_rests_high);
    out->clutch = raw->clutch_present ? pedal(raw->clutch, raw->clutch_rests_high) : 0;
    out->hat = hat_direction(raw->hat_bits);
    out->buttons = raw->g27_buttons;
    out->gear=raw->reverse || raw->gear>6 ? 0 : raw->gear;
    out->reverse=!!raw->reverse;
    const unsigned lever=out->reverse ? 7u : out->gear;
    out->shifter_x=k_shifter_xy[lever][0];
    out->shifter_y=k_shifter_xy[lever][1];
}

void gt6_generic_wheel_to_g27(const Gt6GenericWheelInput *in, Gt6G27Input *out)
{
    if (!out) return;
    memset(out, 0, sizeof *out);
    out->steering = 8192;
    out->hat = 8;
    out->shifter_x = out->shifter_y = 128;
    if (!in) return;
    const float s = clamp_unit(in->steer);
    if (s == 0.f) {
        out->steering = 8192u;
    } else {
        const double scaled = ((double)s + 1.0) * 0.5 * 16383.0;
        uint32_t u = (uint32_t)(scaled + 0.5);
        if (u > 16383u) u = 16383u;
        out->steering = (uint16_t)u;
    }
    out->throttle = (uint8_t)(clamp01(in->throttle) * 255.f + 0.5f);
    out->brake = (uint8_t)(clamp01(in->brake) * 255.f + 0.5f);
    out->clutch = (uint8_t)(clamp01(in->clutch) * 255.f + 0.5f);
    out->hat = in->hat <= 7u ? in->hat : 8u;
    out->buttons = in->buttons & k_g27_button_mask;
    out->reverse = in->reverse ? 1u : 0u;
    out->gear = (out->reverse || in->gear > 6u) ? 0u : in->gear;
    const unsigned lever = out->reverse ? 7u : out->gear;
    out->shifter_x = k_shifter_xy[lever][0];
    out->shifter_y = k_shifter_xy[lever][1];
}

void gt6_g29_motion_init(Gt6G29Motion *m)
{
    if (m) memset(m,0,sizeof *m);
}

void gt6_g29_motion_update_norm(Gt6G29Motion *m, float steer_norm, uint64_t now_ms)
{
    if (!m) return;
    const float pos = clamp_unit(steer_norm);
    float velocity = 0.f;
    float vel_smooth = m->vel_smooth;
    if (m->seen && now_ms > m->last_time_ms) {
        const uint64_t dt = now_ms - m->last_time_ms;
        /* Stale host input is not a real instantaneous wheel velocity. */
        if (dt <= 250) {
            velocity = (pos - m->last_position) * (16.f / (float)dt);
            if (velocity > 1.f) velocity = 1.f;
            if (velocity < -1.f) velocity = -1.f;
        }
        /* EMA-filtered physical angular speed (norm/sec, tau = 20 ms) for host
         * viscous damping; reset on stale gaps (> 100 ms). */
        if (dt <= 100) {
            const float raw_vel_per_sec =
                (pos - m->last_position) * (1000.f / (float)dt);
            const float alpha = (float)dt / ((float)dt + 20.f);
            vel_smooth += alpha * (raw_vel_per_sec - vel_smooth);
            if (!(vel_smooth == vel_smooth)) vel_smooth = 0.f;
            if (vel_smooth > 10.f) vel_smooth = 10.f;
            if (vel_smooth < -10.f) vel_smooth = -10.f;
        } else {
            vel_smooth = 0.f;
        }
    } else if (!m->seen || now_ms < m->last_time_ms) {
        vel_smooth = 0.f;
    }
    m->position = pos;
    m->velocity = velocity;
    m->vel_smooth = vel_smooth;
    m->last_position = pos;
    m->last_time_ms = now_ms;
    m->seen = 1;
}

void gt6_g29_motion_update(Gt6G29Motion *m, int16_t steering, uint64_t now_ms)
{
    const float pos = (float)steering / (steering < 0 ? 32768.f : 32767.f);
    gt6_g29_motion_update_norm(m, pos, now_ms);
}
