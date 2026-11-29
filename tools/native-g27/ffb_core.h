/* Original, dependency-free Logitech Classic FFB decoder for a GT6 USB bridge.
 * SPDX-License-Identifier: MIT
 */
#ifndef GT6_FFB_CORE_H
#define GT6_FFB_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { GT6_FFB_SLOT_COUNT = 4, GT6_FFB_REPORT_SIZE = 7 };

typedef enum {
    GT6_FFB_INVALID = -1,
    GT6_FFB_UNSUPPORTED = 0,
    GT6_FFB_ACCEPTED = 1
} Gt6FfbResult;

typedef struct {
    uint8_t report[GT6_FFB_REPORT_SIZE];
    uint8_t loaded;
    uint8_t playing;
    uint64_t last_update_ms;
} Gt6FfbSlot;

typedef struct {
    Gt6FfbSlot slots[GT6_FFB_SLOT_COUNT];
    uint8_t default_spring[GT6_FFB_REPORT_SIZE];
    uint8_t default_spring_on;
    uint8_t enabled;
    uint8_t received;
    uint64_t last_report_ms;
    uint32_t accepted_reports;
    uint32_t unsupported_reports;
    uint8_t last_command;
    uint8_t last_force_type;
    uint32_t watchdog_ms;
    float gain;
} Gt6Ffb;

/* Output is a normalized signed force [-1, +1]. Positive means towards
 * increasing wheel position. The host haptic adapter determines polarity.
 * Motor output must stay OFF until explicitly enabled by the caller.
 */
void gt6_ffb_init(Gt6Ffb *ffb);
void gt6_ffb_reset_effects(Gt6Ffb *ffb);
void gt6_ffb_enable(Gt6Ffb *ffb, int enabled);
void gt6_ffb_set_gain(Gt6Ffb *ffb, float gain);
void gt6_ffb_set_watchdog(Gt6Ffb *ffb, uint32_t milliseconds);

/* Accept exactly seven Logitech Classic HID payload bytes (without report ID).
 * Unsupported force types are safely muted instead of reusing stale output.
 */
Gt6FfbResult gt6_ffb_report(Gt6Ffb *ffb, const uint8_t *report,
                            size_t length, uint64_t now_ms);

/* position and velocity are normalized to [-1,+1]. Velocity is signed,
 * normalized wheel motion supplied by the future wheel/USB adapter.
 */
float gt6_ffb_force(const Gt6Ffb *ffb, float position,
                    float velocity, uint64_t now_ms);

#ifdef __cplusplus
}
#endif
#endif
