/* SPDX-License-Identifier: MIT
 * Native PS3 G27 device for a GT6-specific ps3recomp build.
 * No gamepad translation: the guest sees a virtual USB device.
 */
#ifndef GT6_NATIVE_RUNTIME_H
#define GT6_NATIVE_RUNTIME_H

#include "g29_input.h"
#include "ffb_pump.h"
#include "hle_usb_bridge.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct lv2_syscall_table;
void gt6_native_g27_register_syscalls(struct lv2_syscall_table *tbl);
int gt6_native_g27_enabled(void);
int gt6_native_g27_torque_requested(void);
void gt6_native_g27_attach(void *motor_ctx, Gt6FfbPumpSend send,
                           Gt6FfbPumpStop stop);
void gt6_native_g27_attach_ex(void *motor_ctx, Gt6FfbPumpSend send,
                              Gt6FfbPumpStop stop, const char *wheel_name,
                              int force_invert);
void gt6_native_g27_poll(const Gt6G29RawInput *input, uint64_t now_ms);
void gt6_native_g27_poll_generic(const Gt6GenericWheelInput *in,
                                 uint64_t now_ms);
void gt6_native_g27_detach(void);
/* ps3recomp's HLE cellUsbd functions use distinct ABIs from LV2 syscalls.
 * Raw guest addresses arrive as unsigned integer register arguments.
 */
int32_t gt6_native_g27_hle_dispatch(Gt6HleUsbOp op, const uint64_t args[8]);
/* Asynchronous callback worker calls the checked PPU callback adapter,
 * never from SDL. Requires patch 0080 on the pinned ps3recomp. */
unsigned gt6_native_g27_hle_pump_ppu_callbacks(unsigned max_jobs);
/* USB transfer DoneCallbacks are delivered by that same worker, separately
 * from LDD callbacks and after the submitting HLE function returns. */
unsigned gt6_native_g27_hle_pump_ppu_done(unsigned max_jobs);

#ifdef __cplusplus
}
#endif
#endif
