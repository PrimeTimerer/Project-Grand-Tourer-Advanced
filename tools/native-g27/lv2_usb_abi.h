/* SPDX-License-Identifier: MIT
 * Portable decode of selected PS3 LV2 USB syscall register arguments.
 *
 * This dispatcher is deliberately NOT installed in the ps3recomp syscall
 * table. Native bindings still need guest VM validation, synchronization,
 * a blocking #540 event wait and CELL error-code translation.
 */
#ifndef GT6_LV2_USB_ABI_H
#define GT6_LV2_USB_ABI_H

#include "lv2_usb_bridge.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t value;       /* Private GT6_LV2 status or positive result/token. */
    uint8_t handled;     /* False: leave the port's existing handler intact. */
    uint8_t must_wait;   /* #540 NO_EVENT: scheduler must WAIT then retry. */
} Gt6UsbAbiResult;

/* gpr[] corresponds to PPC registers directly: argument 1 is gpr[3].
 * Only positively identified syscall ABIs are accepted. Extra arguments
 * to open/transfer/status remain provisional until real native GT6 traces.
 * Do not return private result values straight into the PS3 guest. */
Gt6UsbAbiResult gt6_usb_abi_call(Gt6Lv2Usb *usb, uint32_t syscall_number,
                                  const uint64_t gpr[32], uint64_t now_ms);

/* Return 1 and write the 32-bit PS3 result when the call is ready to
 * complete. Return 0 for unhandled calls or #540 NO_EVENT: these MUST be
 * delegated to existing handlers / the guest scheduler, respectively.
 * This does not write ctx->gpr[3], so the host chooses register extension. */
int gt6_usb_abi_guest_result(Gt6UsbAbiResult result, uint32_t *out_result);

#ifdef __cplusplus
}
#endif
#endif
