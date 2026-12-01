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

static void guest_left(Gt6Ffb *f, uint64_t now)
{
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
    guest_left(&f, 100);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 100) == GT6_PUMP_IDLE);
    assert(m.sends == 0);
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 101) == GT6_PUMP_IDLE);
    assert(m.sends == 0); /* old report cannot re-arm a motor */

    guest_left(&f, 110);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 110) == GT6_PUMP_SENT);
    const int16_t first = m.last;
    assert(first < 0 && first >= -1000); /* <=3% on first frame */
    for (int i = 1; i <= 10; ++i) {
        const int st = gt6_ffb_pump_tick(&p, &f, 0, 0, 110 + 16 * i);
        assert(st == GT6_PUMP_SENT || st == GT6_PUMP_IDLE);
    }
    assert(m.last < first && m.last >= -6555 && m.last <= -6500); /* <=20% */
    const int before_heartbeat = m.sends;
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 310) == GT6_PUMP_SENT);
    assert(m.sends == before_heartbeat + 1); /* refresh finite effect */
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 611) == GT6_PUMP_IDLE);
    assert(m.stops == 1 && m.last == 0); /* timeout immediately stops */
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 612) == GT6_PUMP_IDLE);
    assert(m.stops == 1); /* stop idempotent */

    guest_left(&f, 613);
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
    guest_left(&f, 100);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 100) == GT6_PUMP_SENT);
    assert(m.last > 0); /* inversion is explicit, not assumed G29 behavior */
    m.fail = 1; /* nonzero also fails, not only negative errors */
    guest_left(&f, 110);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 116) == GT6_PUMP_FAULT);
    assert(m.stops == 1 && !p.enabled && !f.enabled && p.faulted);
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_FAULT);
    gt6_ffb_pump_reset_fault(&p);
    assert(!p.faulted);
    m.fail = 0;
    assert(gt6_ffb_pump_enable(&p, &f, 1) == GT6_PUMP_IDLE);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 117) == GT6_PUMP_IDLE);
    guest_left(&f, 118);
    assert(gt6_ffb_pump_tick(&p, &f, 0, 0, 118) == GT6_PUMP_SENT);
    /* Any force close to mechanical lock is suppressed regardless of sign.
     * v1.0 synthetic constant force visibly traversed ~180 degrees. */
    assert(gt6_ffb_pump_tick(&p, &f, .9f, 0, 119) == GT6_PUMP_IDLE);
    assert(!p.active && m.last == 0);
    assert(gt6_ffb_pump_tick(&p, &f, -.9f, 0, 120) == GT6_PUMP_IDLE);
    assert(!p.active && m.last == 0);
    guest_left(&f, 121);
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
    guest_left(&f, 100);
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

    /* Logitech Classic 0x08: F0=0, T/S=0 means 50% gain of full negative
     * constant force. GT6 refreshes this while the car's physics run. */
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
    assert(m.last < -16000); /* 50% is actually reachable, not stuck at 20% */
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
    guest_left(&f,100);
    assert(gt6_ffb_pump_tick(&p,&f,.95f,0,100)==GT6_PUMP_SENT);
    assert(m.sends==1 && m.last==-32767 && m.last_duration==UINT32_MAX);
    /* One valid OUT report can intentionally hold for an entire turn. */
    assert(gt6_ffb_pump_tick(&p,&f,.95f,0,100000)==GT6_PUMP_IDLE);
    assert(m.sends==1 && m.stops==0 && m.last==-32767);
    const uint8_t guest_stop[]={0x13,0,0,0,0,0,0};
    assert(gt6_ffb_report(&f,guest_stop,sizeof guest_stop,100001)==GT6_FFB_ACCEPTED);
    assert(gt6_ffb_pump_tick(&p,&f,0,0,100001)==GT6_PUMP_IDLE);
    assert(m.stops==1 && m.last==0);
    gt6_ffb_pump_emergency_stop(&p,&f);
}

int main(void)
{
    test_opt_in_and_slew();
    test_driver_failure_and_polarity();
    test_watchdog_and_bad_inputs();
    test_gt6_variable_force_continuous_half_gain();
    test_native_indefinite_guest_lifetime();
    puts("FFB safety pump: all tests passed");
    return 0;
}
