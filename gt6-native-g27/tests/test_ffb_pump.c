/* SPDX-License-Identifier: MIT */
#include "../ffb_pump.h"
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    int sends, stops, fail;
    int16_t last;
    uint32_t last_duration;
    uint32_t expected_duration;
} FakeMotor;

static int motor_write(void *v, int16_t level, uint32_t duration_ms)
{
    FakeMotor *m = (FakeMotor *)v;
    m->sends++;
    m->last = level;
    m->last_duration = duration_ms;
    assert(duration_ms == (m->expected_duration ? m->expected_duration : GT6_PUMP_HOLD_MS));
    return m->fail;
}

static void motor_stop(void *v)
{
    FakeMotor *m = (FakeMotor *)v;
    m->stops++;
    m->last = 0;
}

static void guest_right(Gt6Ffb *f, uint64_t now)
{
    /* Logitech Classic 0x00 pushes RIGHT (+1.0f in ffb_core space). */
    const uint8_t report[] = { 0x11, 0, 0, 0, 0, 0, 0 };
    assert(gt6_ffb_report(f, report, sizeof report, now) == GT6_FFB_ACCEPTED);
}

static void test_opt_in_and_slew(void)
{
    Gt6Ffb f;
    Gt6FfbPump p;
    FakeMotor m = {0};
    gt6_ffb_init(&f);
    gt6_ffb_pump_init(&p, &m, motor_write, motor_stop);
    guest_right(&f, 100);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 100) == GT6_PUMP_IDLE);
    assert(m.sends == 0);
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 101) == GT6_PUMP_IDLE);
    assert(m.sends == 0); /* old report cannot re-arm a motor */

    guest_right(&f, 110);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 110) == GT6_PUMP_SENT);
    const int16_t first = m.last;
    assert(first > 0 && first <= 1000); /* <=3% on first frame */
    for (int i = 1; i <= 10; ++i) {
        const int st = gt6_ffb_pump_tick(&p, &f, 0, 0, 110 + 16 * i);
        assert(st == GT6_PUMP_SENT || st == GT6_PUMP_IDLE);
    }
    assert(m.last > first && m.last <= 6555 && m.last >= 6500); /* <=20% */
    const int before_heartbeat = m.sends;
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 310) == GT6_PUMP_SENT);
    assert(m.sends == before_heartbeat + 1); /* refresh finite effect */
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 611) == GT6_PUMP_IDLE);
    assert(m.stops == 1 && m.last == 0); /* timeout immediately stops */
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 612) == GT6_PUMP_IDLE);
    assert(m.stops == 1); /* stop idempotent */

    guest_right(&f, 613);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 613) == GT6_PUMP_SENT);
    gt6_ffb_pump_emergency_stop(&p, &f);
    assert(m.stops == 2 && m.last == 0);
    assert(!p.enabled && !f.enabled);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 614) == GT6_PUMP_IDLE);
}

static void test_driver_failure_and_polarity(void)
{
    Gt6Ffb f;
    Gt6FfbPump p;
    FakeMotor m = {0};
    gt6_ffb_init(&f);
    gt6_ffb_pump_init(&p, &m, motor_write, motor_stop);
    p.polarity = -1;
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);
    guest_right(&f, 100);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 100) == GT6_PUMP_SENT);
    assert(m.last < 0); /* inversion is explicit, not assumed G29 behavior */
    m.fail = 1; /* nonzero also fails, not only negative errors */
    guest_right(&f, 110);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 116) == GT6_PUMP_FAULT);
    assert(m.stops == 1 && !p.enabled && !f.enabled && p.faulted);
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_FAULT);
    gt6_ffb_pump_reset_fault(&p);
    assert(!p.faulted);
    m.fail = 0;
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 117) == GT6_PUMP_IDLE);
    guest_right(&f, 118);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 118) == GT6_PUMP_SENT);
    /* Any force close to mechanical lock is suppressed regardless of sign.
     * v1.0 synthetic constant force visibly traversed ~180 degrees. */
    assert(gt6_ffb_pump_tick(&p, &f, .9f, 0, 119) == GT6_PUMP_IDLE);
    assert(!p.active && m.last == 0);
    assert(gt6_ffb_pump_tick(&p, &f, -.9f, 0, 120) == GT6_PUMP_IDLE);
    assert(!p.active && m.last == 0);
    guest_right(&f, 121);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 121) == GT6_PUMP_SENT);
}

static void test_watchdog_and_bad_inputs(void)
{
    Gt6Ffb f;
    Gt6FfbPump p;
    FakeMotor m = {0};
    gt6_ffb_init(&f);
    gt6_ffb_pump_init(&p, &m, motor_write, motor_stop);
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);
    guest_right(&f, 100);
    assert(gt6_ffb_pump_tick(&p, &f, NAN, INFINITY, 100) == GT6_PUMP_SENT || !p.active);
    /* Call again with a valid input; the callback cannot exceed 20%. */
    for (uint64_t now = 116; now < 350; now += 16) {
        int rc = gt6_ffb_pump_tick(&p, &f, 0.f, 0.f, now);
        assert(rc == GT6_PUMP_SENT || rc == GT6_PUMP_IDLE);
        assert(m.last >= -6553 && m.last <= 6553);
    }
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 99) == GT6_PUMP_IDLE);
    assert(m.last == 0);
    gt6_ffb_pump_emergency_stop(&p, &f);

    Gt6FfbPump no_backend;
    gt6_ffb_pump_init(&no_backend, NULL, NULL, NULL);
    assert(gt6_ffb_pump_enable(&no_backend, &f, 1) == GT6_PUMP_FAULT);
    assert(!f.enabled);
}

static void test_gt6_variable_force_continuous_half_gain(void)
{
    Gt6Ffb f;
    Gt6FfbPump p;
    FakeMotor m = {0};
    m.expected_duration = 250;
    gt6_ffb_init(&f);
    gt6_ffb_pump_init(&p, &m, motor_write, motor_stop);
    assert(gt6_ffb_pump_configure(&p, .50f, 250, .08f) == 0);
    gt6_ffb_set_gain(&f, .50f);
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);

    /* Logitech Classic 0x08: F0=0, T/S=0 means 50% gain of full positive
     * (RIGHT) constant force. GT6 refreshes this while the car's physics run. */
    const uint8_t f0[] = {0x11, 0x08, 0x00, 0x80, 0, 0, 0};
    for (uint64_t t=100; t<=596; t+=16) {
        if (t==100 || t==292 || t==484) {
            assert(gt6_ffb_report(&f,f0,sizeof f0,t)==GT6_FFB_ACCEPTED);
        }
        int status=gt6_ffb_pump_tick(&p,&f,0.f,0.f,t);
        assert(status==GT6_PUMP_SENT || status==GT6_PUMP_IDLE);
        assert(m.last >= -16384 && m.last <= 16384);
    }
    assert(m.sends>=10); /* 250ms effect refreshed at least every 40ms */
    assert(m.last > 16000); /* 50% is actually reachable, not stuck at 20% */
    assert(m.last_duration == 250);
    assert(gt6_ffb_pump_tick(&p,&f,0,0,1000)==GT6_PUMP_IDLE);
    assert(m.stops==1 && m.last==0); /* guest ceased FFB, fail safe */
    assert(gt6_ffb_pump_configure(&p,.75f,250,.08f)==-1);
    assert(gt6_ffb_pump_configure(&p,.50f,1001,.08f)==-1);
    gt6_ffb_pump_emergency_stop(&p,&f);
}

static void test_native_indefinite_guest_lifetime(void)
{
    Gt6Ffb f;
    Gt6FfbPump p;
    FakeMotor m = {0};
    m.expected_duration=GT6_PUMP_INFINITE_MS;
    gt6_ffb_init(&f);
    gt6_ffb_set_gain(&f,1.f);
    gt6_ffb_set_watchdog(&f,0);
    gt6_ffb_pump_init(&p,&m,motor_write,motor_stop);
    assert(gt6_ffb_pump_configure_native(&p,1.f)==0);
    assert(gt6_ffb_pump_enable(&p,&f,1)==GT6_PUMP_IDLE);
    guest_right(&f,100);
    assert(gt6_ffb_pump_tick(&p,&f,.95f,0,100)==GT6_PUMP_SENT);
    assert(m.sends==1 && m.last==32767 && m.last_duration==UINT32_MAX);
    /* One valid OUT report can intentionally hold for an entire turn. */
    assert(gt6_ffb_pump_tick(&p,&f,.95f,0,100000)==GT6_PUMP_IDLE);
    assert(m.sends==1 && m.stops==0 && m.last==32767);
    const uint8_t guest_stop[]={0x13,0,0,0,0,0,0};
    assert(gt6_ffb_report(&f,guest_stop,sizeof guest_stop,100001)==GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p,&f,0,0,100001)==GT6_PUMP_IDLE);
    assert(m.stops==1 && m.last==0);
    gt6_ffb_pump_emergency_stop(&p,&f);
}

static void test_polarity_unification_and_no_double_negation(void)
{
    /* Verify DirectInput polarity resolution never double-negates. */
    assert(gt6_ffb_resolve_di_polarity(NULL, 0) == -1);
    assert(gt6_ffb_resolve_di_polarity(NULL, 1) == 1);
    assert(gt6_ffb_resolve_di_polarity("1", 0) == 1);
    assert(gt6_ffb_resolve_di_polarity("1", 1) == 1);   /* NO double-negation! */
    assert(gt6_ffb_resolve_di_polarity("0", 1) == -1);  /* explicit env wins */
    assert(gt6_ffb_resolve_di_polarity("0", 0) == -1);

    /* With DirectInput default polarity = -1: 21 0B menu spring at pos > 0
     * (turned right) and 11 08 constant force L0 = 0xFF (push left) MUST emit
     * the exact same sign (> 0, DirectInput push LEFT) to the motor. */
    Gt6Ffb f;
    Gt6FfbPump p;
    FakeMotor m = {0};
    m.expected_duration = GT6_PUMP_INFINITE_MS;
    gt6_ffb_init(&f);
    gt6_ffb_set_gain(&f, 0.50f);
    gt6_ffb_set_watchdog(&f, 0);
    gt6_ffb_pump_init(&p, &m, motor_write, motor_stop);
    assert(gt6_ffb_pump_configure_native(&p, 0.50f) == 0);
    p.polarity = gt6_ffb_resolve_di_polarity(NULL, 0);
    assert(p.polarity == -1);
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);

    const uint8_t menu_spring[7] = { 0x21, 0x0B, 127, 128, 0xFF, 0x0E, 255 };
    assert(gt6_ffb_report(&f, menu_spring, 7, 100) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p, &f, 0.5f, 0.f, 100) == GT6_PUMP_SENT);
    const int16_t spring_motor = m.last;
    assert(spring_motor > 0);

    const uint8_t stop_slot1[7] = { 0x23, 0, 0, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, stop_slot1, 7, 110) == GT6_FFB_ACCEPTED);
    const uint8_t race_left[7] = { 0x11, 0x08, 0xFF, 0x80, 0, 0, 0 };
    assert(gt6_ffb_report(&f, race_left, 7, 110) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 0.f, 110) == GT6_PUMP_SENT);
    const int16_t const_motor = m.last;
    assert(const_motor > 0);
    assert((spring_motor > 0) == (const_motor > 0));
    gt6_ffb_pump_emergency_stop(&p, &f);
}

static void test_deadband_damper_and_smoothing(void)
{
    Gt6Ffb f;
    Gt6FfbPump p;
    FakeMotor m = {0};
    m.expected_duration = GT6_PUMP_INFINITE_MS;
    gt6_ffb_init(&f);
    gt6_ffb_set_gain(&f, 1.f);
    gt6_ffb_set_watchdog(&f, 0);
    gt6_ffb_pump_init(&p, &m, motor_write, motor_stop);
    assert(gt6_ffb_pump_configure_native(&p, 1.f) == 0);
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);

    /* 1. 64-LSB same-sign hysteresis deadband (arming, sign-flips, and stops always send). */
    const uint8_t spring[7] = { 0x21, 0x0B, 127, 128, 0xFF, 0x0E, 255 };
    assert(gt6_ffb_report(&f, spring, 7, 100) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p, &f, -0.500f, 0.f, 100) == GT6_PUMP_SENT);
    assert(m.sends == 1 && m.last > 16000);
    /* Tiny 0.001 position jitter (~32 LSBs < 64): skipped! */
    assert(gt6_ffb_pump_tick(&p, &f, -0.501f, 0.f, 108) == GT6_PUMP_IDLE);
    assert(m.sends == 1);
    /* Larger 0.005 change (~163 LSBs >= 64): sent! */
    assert(gt6_ffb_pump_tick(&p, &f, -0.506f, 0.f, 116) == GT6_PUMP_SENT);
    assert(m.sends == 2);
    /* Sign flip across zero with tiny magnitude (< 64 LSB diff): MUST send immediately! */
    assert(gt6_ffb_pump_tick(&p, &f, -0.0015f, 0.f, 124) == GT6_PUMP_SENT);
    assert(m.last > 0 && m.last < 40);
    const int sends_before_flip = m.sends;
    assert(gt6_ffb_pump_tick(&p, &f, 0.0015f, 0.f, 132) == GT6_PUMP_SENT);
    assert(m.sends == sends_before_flip + 1 && m.last < 0);

    /* 2. Host viscous damper (15%) opposes physical velocity even on neutral straight. */
    const uint8_t stop1[7] = { 0x23, 0, 0, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, stop1, 7, 200) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 1.4f, 200) == GT6_PUMP_IDLE);
    assert(m.last == 0); /* No damper when all guest effects are stopped! */

    p.extra_damper = 0.15f;
    p.polarity = -1; /* DirectInput default */
    const uint8_t neutral_play[7] = { 0x11, 0x08, 0x80, 0x80, 0, 0, 0 };
    assert(gt6_ffb_report(&f, neutral_play, 7, 210) == GT6_FFB_ACCEPTED);
    /* Turning RIGHT (+1.4 norm/s) -> pre-polarity -0.105 -> DirectInput +3440 (push LEFT). */
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 1.4f, 210) == GT6_PUMP_SENT);
    assert(m.last >= 3400 && m.last <= 3480);
    /* Clamp check: huge velocity with 100% damper caps at 0.35 -> 11468 LSBs. */
    p.extra_damper = 1.0f;
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 10.0f, 220) == GT6_PUMP_SENT);
    assert(m.last >= 11450 && m.last <= 11480);

    /* 3. EMA torque smoothing (tau = 3.75 ms) smooths step, but STOP zeroes in 0 ms! */
    p.extra_damper = 0.f;
    p.smooth_tau_ms = 3.75f;
    p.polarity = 1;
    const uint8_t stop0[7] = { 0x13, 0, 0, 0, 0, 0, 0 };
    assert(gt6_ffb_report(&f, stop0, 7, 300) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 2.0f, 300) == GT6_PUMP_IDLE);
    assert(m.last == 0 && p.smoothed_force == 0.f);

    const uint8_t full_right[7] = { 0x11, 0x08, 0x00, 0x80, 0, 0, 0 };
    assert(gt6_ffb_report(&f, full_right, 7, 310) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 0.f, 310) == GT6_PUMP_SENT);
    const int16_t step1 = m.last;
    assert(step1 > 18000 && step1 < 25000); /* smoothed first step (~68% of 32767) */
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 0.f, 318) == GT6_PUMP_SENT);
    const int16_t step2 = m.last;
    assert(step2 > step1 && step2 < 32767); /* monotonic convergence */
    /* Guest STOP must immediately clear smoothed_force and stop motor with ZERO lag! */
    assert(gt6_ffb_report(&f, stop0, 7, 326) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 0.f, 326) == GT6_PUMP_IDLE);
    assert(m.last == 0 && p.smoothed_force == 0.f && !p.active);
    gt6_ffb_pump_emergency_stop(&p, &f);
}

static void test_deferred_send_retries_without_stuck_opposite_force(void)
{
    Gt6Ffb f;
    Gt6FfbPump p;
    FakeMotor m = {0};
    m.expected_duration = GT6_PUMP_INFINITE_MS;
    gt6_ffb_init(&f);
    gt6_ffb_set_gain(&f, 1.f);
    gt6_ffb_set_watchdog(&f, 0);
    gt6_ffb_pump_init(&p, &m, motor_write, motor_stop);
    assert(gt6_ffb_pump_configure_native(&p, 1.f) == 0);
    p.polarity = 1;
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);

    /* Apply +100% RIGHT force first. */
    const uint8_t full_right[7] = { 0x11, 0x08, 0x00, 0x80, 0, 0, 0 };
    assert(gt6_ffb_report(&f, full_right, 7, 100) == GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 0.f, 100) == GT6_PUMP_SENT);
    assert(m.sends == 1 && m.last > 30000 && p.last_level == m.last);
    const int16_t applied_pos = p.last_level;

    /* Guest flips force to -100% LEFT, but backend is inside its 8 ms throttle window. */
    const uint8_t full_left[7] = { 0x11, 0x08, 0xFF, 0x80, 0, 0, 0 };
    assert(gt6_ffb_report(&f, full_left, 7, 104) == GT6_FFB_ACCEPTED);
    m.fail = GT6_PUMP_SEND_DEFERRED;
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 0.f, 104) == GT6_PUMP_IDLE);
    assert(!p.faulted && p.enabled && p.active);
    /* Critical invariant: last_level MUST stay at +applied_pos, not jump to -32767. */
    assert(p.last_level == applied_pos);

    /* Next tick once throttle window opens: pump MUST retry and deliver -32767. */
    m.fail = 0;
    const int sends_before_retry = m.sends;
    assert(gt6_ffb_pump_tick(&p, &f, 0.f, 0.f, 108) == GT6_PUMP_SENT);
    assert(m.sends == sends_before_retry + 1 && m.last < -30000 && p.last_level == m.last);
    gt6_ffb_pump_emergency_stop(&p, &f);
}

int main(void)
{
    test_opt_in_and_slew();
    test_driver_failure_and_polarity();
    test_watchdog_and_bad_inputs();
    test_gt6_variable_force_continuous_half_gain();
    test_native_indefinite_guest_lifetime();
    test_polarity_unification_and_no_double_negation();
    test_deadband_damper_and_smoothing();
    test_deferred_send_retries_without_stuck_opposite_force();
    puts("FFB safety pump: all tests passed");
    return 0;
}
