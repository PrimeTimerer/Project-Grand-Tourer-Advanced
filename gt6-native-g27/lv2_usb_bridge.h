/* SPDX-License-Identifier: MIT
 * Portable, bounded-memory adapter for the PS3 LV2 sys_usbd_* ABI shape.
 * Original implementation: this is NOT installed in ps3recomp by itself.
 * All guest values written to memory are big-endian.
 */
#ifndef GT6_LV2_USB_BRIDGE_H
#define GT6_LV2_USB_BRIDGE_H

#include "wheel_bus.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    GT6_LV2_USB_HANDLE = 0x115b,
    GT6_LV2_USB_EVENTS = 64,
    GT6_LV2_USB_TRANSFERS = 64,
    GT6_LV2_USB_MAX_DATA = 4096
};

/* Private adapter statuses. The real ps3recomp syscall binding must map
 * these to the appropriate CELL error codes and implement blocking waits. */
enum {
    GT6_LV2_OK = 0,
    GT6_LV2_NO_EVENT = -11,
    GT6_LV2_BAD_MEMORY = -14,
    GT6_LV2_BUSY = -16,
    GT6_LV2_INVALID = -22,
    GT6_LV2_UNSUPPORTED = -38
};

enum { GT6_LV2_USB_ATTACH = 1, GT6_LV2_USB_DETACH = 2,
       GT6_LV2_USB_TRANSFER_COMPLETE = 3, GT6_LV2_USB_TERMINATE = 4 };

typedef struct { uint64_t a, b, c; } Gt6Lv2UsbEvent;
typedef struct { uint32_t id, result, count; uint8_t valid; } Gt6Lv2UsbTransfer;

/* Return 0 on success, nonzero for unmapped/protected guest addresses.
 * An embedding runtime can use these callbacks instead of mapping an entire
 * 4GB guest EA space into a contiguous byte buffer. */
typedef int (*Gt6UsbGuestRead)(void *context, uint32_t ea, void *dst, size_t size);
typedef int (*Gt6UsbGuestWrite)(void *context, uint32_t ea, const void *src, size_t size);

typedef struct {
    Gt6WheelBus bus;
    uint8_t *vm;
    size_t vm_size;
    Gt6UsbGuestRead guest_read;
    Gt6UsbGuestWrite guest_write;
    void *guest_context;
    uint8_t initialized, registered, attached;
    Gt6Lv2UsbEvent events[GT6_LV2_USB_EVENTS];
    size_t event_start, event_count;
    Gt6Lv2UsbTransfer transfers[GT6_LV2_USB_TRANSFERS];
    uint32_t next_transfer;
    uint32_t dropped_events;
} Gt6Lv2Usb;

/* VM is provided by the embedding runtime, never allocated by this adapter. */
void gt6_lv2_usb_init(Gt6Lv2Usb *ctx, uint8_t *vm, size_t vm_size);
void gt6_lv2_usb_init_with_guest_io(Gt6Lv2Usb *ctx, size_t address_limit,
                                    void *guest_context,
                                    Gt6UsbGuestRead read_guest,
                                    Gt6UsbGuestWrite write_guest);
void gt6_lv2_usb_set_connected(Gt6Lv2Usb *ctx, int connected);
void gt6_lv2_usb_set_input(Gt6Lv2Usb *ctx, const Gt6G27Input *input);

/* All pointer arguments are 32-bit GUEST EFFECTIVE ADDRESSES, not host ptrs. */
int32_t gt6_lv2_usb_initialize(Gt6Lv2Usb *ctx, uint32_t handle_ea);
int32_t gt6_lv2_usb_finalize(Gt6Lv2Usb *ctx, uint32_t handle);
int32_t gt6_lv2_usb_register_extra_ldd(Gt6Lv2Usb *ctx, uint32_t handle,
                                       uint32_t name_ea, uint16_t name_len,
                                       uint16_t vendor, uint16_t pid_min,
                                       uint16_t pid_max);
int32_t gt6_lv2_usb_unregister_ldd(Gt6Lv2Usb *ctx, uint32_t handle);
int32_t gt6_lv2_usb_get_device_list(Gt6Lv2Usb *ctx, uint32_t handle,
                                    uint32_t list_ea, uint32_t max_devices);
int32_t gt6_lv2_usb_get_descriptor_size(Gt6Lv2Usb *ctx, uint32_t handle,
                                        uint32_t device_id);
int32_t gt6_lv2_usb_get_descriptor(Gt6Lv2Usb *ctx, uint32_t handle,
                                   uint32_t device_id, uint32_t dst_ea,
                                   uint32_t dst_size);
int32_t gt6_lv2_usb_open_pipe(Gt6Lv2Usb *ctx, uint32_t handle,
                              uint32_t device_id, uint8_t endpoint);
int32_t gt6_lv2_usb_close_pipe(Gt6Lv2Usb *ctx, uint32_t handle,
                               uint32_t pipe_id);

/* Returns transfer ID on success. An 8-byte USB setup packet at request_ea
 * selects control transfer. request_ea=0 selects interrupt IN/OUT by pipe.
 */
int32_t gt6_lv2_usb_transfer_data(Gt6Lv2Usb *ctx, uint32_t handle,
                                  uint32_t pipe_id, uint32_t data_ea,
                                  uint32_t data_length, uint32_t request_ea,
                                  uint64_t now_ms);
int32_t gt6_lv2_usb_get_transfer_status(Gt6Lv2Usb *ctx, uint32_t handle,
                                        uint32_t transfer_id,
                                        uint32_t result_ea, uint32_t count_ea);

/* Non-blocking helper. Never return fake successful 0/0/0 events to the
 * callback thread. A real LV2 binding must WAIT when NO_EVENT is returned. */
int32_t gt6_lv2_usb_receive_event(Gt6Lv2Usb *ctx, uint32_t handle,
                                  uint32_t a_ea, uint32_t b_ea,
                                  uint32_t c_ea);

#ifdef __cplusplus
}
#endif
#endif
