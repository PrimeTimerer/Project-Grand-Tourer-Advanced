/* SPDX-License-Identifier: MIT
 * Guest logical-pad forwarding for the native G27 USB driver.
 * Host pad services remain the embedding runtime's responsibility.
 */
#ifndef GT6_PAD_LDD_H
#define GT6_PAD_LDD_H
#include "lv2_usb_bridge.h"

enum { GT6_PAD_PORTS=7, GT6_PAD_DATA_BYTES=132, GT6_PAD_INFO2_BYTES=124 };
enum {
    GT6_PAD_OK=0,
    GT6_PAD_FATAL=(int32_t)0x80121101u,
    GT6_PAD_INVALID=(int32_t)0x80121102u,
    GT6_PAD_NOT_OPENED=(int32_t)0x80121104u,
    GT6_PAD_NO_DEVICE=(int32_t)0x80121105u,
    GT6_PAD_TOO_MANY=(int32_t)0x80121109u
};

typedef enum {
    GT6_PAD_INIT, GT6_PAD_END, GT6_PAD_DATA, GT6_PAD_INFO, GT6_PAD_INFO2,
    GT6_PAD_PERIPH_INFO, GT6_PAD_CAPABILITY, GT6_PAD_SETTING,
    GT6_PAD_PRESS, GT6_PAD_SENSOR, GT6_PAD_CLEAR, GT6_PAD_ACT,
    GT6_PAD_BASE_COUNT,
    GT6_PAD_LDD_REGISTER=GT6_PAD_BASE_COUNT,
    GT6_PAD_LDD_UNREGISTER, GT6_PAD_LDD_INSERT, GT6_PAD_LDD_PORT,
    GT6_PAD_OP_COUNT
} Gt6PadOp;

typedef int32_t (*Gt6PadOriginal)(void *opaque,Gt6PadOp op,uint64_t a,uint64_t b);
typedef struct {
    uint8_t used,changed,fresh;
    uint32_t setting;
    uint8_t report[GT6_PAD_DATA_BYTES];
} Gt6PadLogical;

typedef struct {
    Gt6PadLogical ports[GT6_PAD_PORTS];
    Gt6UsbGuestRead read;
    Gt6UsbGuestWrite write;
    Gt6PadOriginal original;
    void *opaque;
    uint8_t pending_host_changes, session_known, session_open;
    uint32_t register_attempts, registrations, unregistrations, inserts, reads, info_calls;
    int32_t last_register;
} Gt6PadLdd;

/* Caller serializes all calls (including the snapshot). Scratch must be a
 * reserved guest area of at least GT6_PAD_INFO2_BYTES, only required for
 * RegisterController. The original GetInfo2 determines occupied host ports. */
void gt6_pad_init(Gt6PadLdd *pad,void *opaque,Gt6UsbGuestRead read,
                 Gt6UsbGuestWrite write,Gt6PadOriginal original);
int32_t gt6_pad_call(Gt6PadLdd *pad,Gt6PadOp op,uint64_t a,uint64_t b,
                     uint32_t scratch);
unsigned gt6_pad_active(const Gt6PadLdd *pad);
#endif
