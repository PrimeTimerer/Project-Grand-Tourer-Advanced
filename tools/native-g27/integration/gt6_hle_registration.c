/* SPDX-License-Identifier: MIT
 * Context-aware HLE imports: r3..r10 are raw PPC guest-register values.
 * Do not use ps3recomp's old cellUsbd.c prototypes or cast host pointers.
 * This is inert unless GT6_NATIVE_G27_HLE_ABI_COMPLETE is deliberately
 * defined AFTER real guest callbacks and stable descriptor allocation work.
 */
#include "gt6_hle_registration.h"

#if defined(GT6_NATIVE_G27_HLE_ABI_COMPLETE)
#include "gt6_native_runtime.h"
#if defined(GT6_NATIVE_HLE_DLL)
/* The EXE-free DLL uses only the first 32 GPRs, matching the actual pinned
 * ppu_context offset zero. It must not pull in the game's generated headers. */
#include "gt6_hle_dll_context.h"
#else
#include "ppu_context.h"
#endif
#include <stdint.h>

extern void ps3_hle_register_ctx(uint32_t nid, const char *name,
                                 void (*function)(ppu_context *));

static void call_usb(ppu_context *ctx, Gt6HleUsbOp op)
{
    if (!ctx) return;
    uint64_t a[8];
    for (unsigned i = 0; i < 8; ++i) a[i] = ctx->gpr[i + 3];
    /* Asynchronous USB transfer callbacks are queued for the dedicated PPU
     * worker. The integration remains behind its compile-time safety gate. */
#if defined(GT6_NATIVE_HLE_DLL)
    extern int32_t gt6_native_g27_hle_dispatch_ctx(Gt6HleUsbOp,
                                                    const uint64_t[8], void *);
    const int32_t result = gt6_native_g27_hle_dispatch_ctx(op, a, ctx);
#else
    const int32_t result = gt6_native_g27_hle_dispatch(op, a);
#endif
    ctx->gpr[3] = (uint32_t)result;
    /* The asynchronous worker observes the signal emitted by HLE dispatch.
     * Never invoke a guest callback inside the submitting firmware import. */
}

#define USB_ENTRY(symbol, op) \
    static void symbol(ppu_context *ctx) { call_usb(ctx, op); }
USB_ENTRY(hle_usbd_init, GT6_HLE_USB_INIT)
USB_ENTRY(hle_usbd_end, GT6_HLE_USB_END)
USB_ENTRY(hle_usbd_ldd, GT6_HLE_USB_LDD_ADD)
USB_ENTRY(hle_usbd_ldd2, GT6_HLE_USB_LDD_ADD2)
USB_ENTRY(hle_usbd_unldd, GT6_HLE_USB_LDD_REMOVE)
USB_ENTRY(hle_usbd_scan, GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR)
USB_ENTRY(hle_usbd_open, GT6_HLE_USB_OPEN)
USB_ENTRY(hle_usbd_close, GT6_HLE_USB_CLOSE)
USB_ENTRY(hle_usbd_interrupt, GT6_HLE_USB_INTERRUPT)
USB_ENTRY(hle_usbd_control, GT6_HLE_USB_CONTROL)
USB_ENTRY(hle_usbd_bulk, GT6_HLE_USB_BULK)
USB_ENTRY(hle_usbd_getprivate, GT6_HLE_USB_GET_PRIVATE_DATA)
USB_ENTRY(hle_usbd_setprivate, GT6_HLE_USB_SET_PRIVATE_DATA)
USB_ENTRY(hle_usbd_getspeed, GT6_HLE_USB_GET_DEVICE_SPEED)
USB_ENTRY(hle_usbd_getlocation, GT6_HLE_USB_GET_DEVICE_LOCATION)
USB_ENTRY(hle_usbd_priority, GT6_HLE_USB_SET_THREAD_PRIORITY2)
#undef USB_ENTRY

void gt6_hle_register_handlers(void)
{
    /* NIDs are documented PS3 firmware imports; ABI declarations are from
     * independent PS3DK. Location is the seven-byte virtual USB port path,
     * not a copy of the host's topology. Gate stays OFF pending live trace. */
    ps3_hle_register_ctx(0xD0E766FEu, "gt6/cellUsbdInit", hle_usbd_init);
    ps3_hle_register_ctx(0x35F22AC3u, "gt6/cellUsbdEnd", hle_usbd_end);
    ps3_hle_register_ctx(0x7FE92C54u, "gt6/cellUsbdRegisterExtraLdd", hle_usbd_ldd);
    ps3_hle_register_ctx(0xBD554BCBu, "gt6/cellUsbdRegisterExtraLdd2", hle_usbd_ldd2);
    ps3_hle_register_ctx(0x90460081u, "gt6/cellUsbdUnregisterExtraLdd", hle_usbd_unldd);
    ps3_hle_register_ctx(0x2FB08E1Eu, "gt6/cellUsbdScanStaticDescriptor", hle_usbd_scan);
    ps3_hle_register_ctx(0x254289ACu, "gt6/cellUsbdOpenPipe", hle_usbd_open);
    ps3_hle_register_ctx(0x9763E962u, "gt6/cellUsbdClosePipe", hle_usbd_close);
    ps3_hle_register_ctx(0x0F411262u, "gt6/cellUsbdInterruptTransfer", hle_usbd_interrupt);
    ps3_hle_register_ctx(0x97CF128Eu, "gt6/cellUsbdControlTransfer", hle_usbd_control);
    ps3_hle_register_ctx(0xAC77EB78u, "gt6/cellUsbdBulkTransfer", hle_usbd_bulk);
    ps3_hle_register_ctx(0x5DE3AF36u, "gt6/cellUsbdGetPrivateData", hle_usbd_getprivate);
    ps3_hle_register_ctx(0x63BFDB97u, "gt6/cellUsbdSetPrivateData", hle_usbd_setprivate);
    ps3_hle_register_ctx(0xBDBD2428u, "gt6/cellUsbdGetDeviceSpeed", hle_usbd_getspeed);
    ps3_hle_register_ctx(0xDB819E03u, "gt6/cellUsbdGetDeviceLocation", hle_usbd_getlocation);
    ps3_hle_register_ctx(0x5C832BD7u, "gt6/cellUsbdSetThreadPriority2", hle_usbd_priority);
}

#else
void gt6_hle_register_handlers(void) { /* compiled but never registers */ }
#endif
