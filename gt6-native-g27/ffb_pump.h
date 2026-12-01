/* SPDX-License-Identifier: MIT
 * Original, hardware-agnostic safety stage for game-generated FFB.
 * Does not talk directly to SDL or send synthetic game-free effects.
 */
#ifndef GT6_FFB_PUMP_H
#define GT6_FFB_PUMP_H

#include "ffb_core.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Callback must return 0 only on success. duration_ms is either a finite
 * diagnostic duration or GT6_PUMP_INFINITE_MS for the native game-driven
 * mode. The caller must stop effects on guest STOP, detach and shutdown. */
typedef int (*Gt6FfbPumpSend)(void *context, int16_t level, uint32_t duration_ms);
typedef void (*Gt6FfbPumpStop)(void *context);

typedef struct {
    void *context;
    Gt6FfbPumpSend send;
    Gt6FfbPumpStop stop;
    uint8_t enabled, active, faulted, native_mode;
    int16_t last_level;
    uint64_t last_tick_ms, last_send_ms;
    uint8_t has_tick;
    float last_force;
    float max_force, slew_per_16ms;
    uint32_t hold_ms;
    int polarity;                /* +1 or -1; sign unverified until G29 test */
} Gt6FfbPump;

enum {
    GT6_PUMP_IDLE = 0,
    GT6_PUMP_SENT = 1,
    GT6_PUMP_FAULT = -1,
    GT6_PUMP_HOLD_MS = 1000,
    GT6_PUMP_MAX_HOLD_MS = 1000,
    GT6_PUMP_INFINITE_MS = UINT32_MAX
};

void gt6_ffb_pump_init(Gt6FfbPump *pump, void *context,
                       Gt6FfbPumpSend send, Gt6FfbPumpStop stop);
/* Optional native-only profile, before enabling. Configures a bounded
 * continuously refreshed effect, not one standalone long pulse. */
int gt6_ffb_pump_configure(Gt6FfbPump *pump, float maximum,
                           uint32_t duration_ms, float slew_per_16ms);
/* Game-fidelity mode: 0..100% gain, indefinite effects, no smoothing,
 * mechanical position cutoff, artificial refresh or report-age timeout.
 * The decoder's watchdog must also be disabled for this mode. */
int gt6_ffb_pump_configure_native(Gt6FfbPump *pump, float maximum);
/* Enabling requires BOTH callbacks and a fresh guest report afterward. */
int gt6_ffb_pump_enable(Gt6FfbPump *pump, Gt6Ffb *decoder, int enable);

/* Tick at a steady 8..25 ms when the in-game USB wheel is active. This
 * converts ONLY decoder output (received GT6 USB reports) into motor levels. */
int gt6_ffb_pump_tick(Gt6FfbPump *pump, Gt6Ffb *decoder,
                      float position, float velocity, uint64_t now_ms);

/* Immediately sends zero force and disables the decoder. Fault state is
 * sticky; reset only after diagnosing the hardware/backend failure. */
void gt6_ffb_pump_emergency_stop(Gt6FfbPump *pump, Gt6Ffb *decoder);
void gt6_ffb_pump_reset_fault(Gt6FfbPump *pump);

#ifdef __cplusplus
}
#endif
#endif
