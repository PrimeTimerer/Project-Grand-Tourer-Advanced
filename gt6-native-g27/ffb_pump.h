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

/* Callback must return 0 when the force was applied to the motor,
 * GT6_PUMP_SEND_DEFERRED when benignly rate-limited (so the pump retains
 * its previous last_level and retries on the next tick), or any other
 * nonzero value on motor fault. duration_ms is either a finite diagnostic
 * duration or GT6_PUMP_INFINITE_MS for the native game-driven mode. */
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
    float extra_damper;          /* [0..1] host viscous damping strength (default 0) */
    float smooth_tau_ms;         /* EMA time constant in ms (0 = disabled) */
    float smoothed_force;        /* EMA filter state; reset immediately on stop */
    uint32_t hold_ms;
    int polarity;                /* +1 or -1; DirectInput default is -1 */
} Gt6FfbPump;

/* Resolve DirectInput motor polarity from optional env override ("0"/"1")
 * and per-wheel config force_invert (0/1). DirectInput SDL_HAPTIC_CONSTANT
 * pushes LEFT for +level (S_DI = -1), so default uninverted polarity is -1
 * and inverted polarity is +1. Explicit env ("0" or "1") takes precedence
 * over force_invert, preventing double-negation when both are set to 1. */
static inline int gt6_ffb_resolve_di_polarity(const char *env_invert,
                                              int force_invert)
{
    int invert = force_invert ? 1 : 0;
    if (env_invert && *env_invert) {
        if (env_invert[0] == '1' && env_invert[1] == '\0')
            invert = 1;
        else if (env_invert[0] == '0' && env_invert[1] == '\0')
            invert = 0;
    }
    return invert ? 1 : -1;
}

enum {
    GT6_PUMP_IDLE = 0,
    GT6_PUMP_SENT = 1,
    GT6_PUMP_SEND_DEFERRED = 2,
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
/* Read-only snapshot variant for callers that release the USB bus mutex
 * before invoking synchronous DirectInput/HID motor callbacks. On GT6_PUMP_FAULT
 * the caller must re-acquire its lock and disable the live decoder. */
int gt6_ffb_pump_tick_snapshot(Gt6FfbPump *pump, const Gt6Ffb *decoder_snap,
                               float position, float velocity, uint64_t now_ms);

/* Immediately sends zero force and disables the decoder. Fault state is
 * sticky; reset only after diagnosing the hardware/backend failure. */
void gt6_ffb_pump_emergency_stop(Gt6FfbPump *pump, Gt6Ffb *decoder);
void gt6_ffb_pump_reset_fault(Gt6FfbPump *pump);

#ifdef __cplusplus
}
#endif
#endif
