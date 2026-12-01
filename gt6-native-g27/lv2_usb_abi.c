/* SPDX-License-Identifier: MIT */
#include "lv2_usb_abi.h"

static Gt6UsbAbiResult handled(int32_t value, int wait)
{
    Gt6UsbAbiResult result = { value, 1, (uint8_t)(wait != 0) };
    return result;
}

static Gt6UsbAbiResult unknown(void)
{
    Gt6UsbAbiResult result = { GT6_LV2_UNSUPPORTED, 0, 0 };
    return result;
}

Gt6UsbAbiResult gt6_usb_abi_call(Gt6Lv2Usb *usb, uint32_t syscall_number,
                                  const uint64_t gpr[32], uint64_t now_ms)
{
    if (!usb || !gpr) return unknown();
    /* The PowerPC syscall ABI passes the first arg in r3. Guest effective
     * addresses are 32-bit; masking the register here is intentional. */
    const uint32_t a = (uint32_t)gpr[3], b = (uint32_t)gpr[4];
    const uint32_t c = (uint32_t)gpr[5], d = (uint32_t)gpr[6];
    const uint32_t e = (uint32_t)gpr[7], f = (uint32_t)gpr[8];
    int32_t result;

    switch (syscall_number) {
    case 530: /* sys_usbd_initialize(u32 *handle) */
        return handled(gt6_lv2_usb_initialize(usb, a), 0);
    case 531: /* sys_usbd_finalize(handle) */
        return handled(gt6_lv2_usb_finalize(usb, a), 0);
    case 532: /* sys_usbd_get_device_list(handle, list_ea, max_count) */
        return handled(gt6_lv2_usb_get_device_list(usb, a, b, c), 0);
    case 533: /* sys_usbd_get_descriptor_size(handle, device_id) */
        return handled(gt6_lv2_usb_get_descriptor_size(usb, a, b), 0);
    case 534: /* sys_usbd_get_descriptor(handle, device_id, dst, max) */
        return handled(gt6_lv2_usb_get_descriptor(usb, a, b, c, d), 0);
    case 537: /* sys_usbd_open_pipe: r8 is provisional endpoint */
        if (f > 0xffu) return handled(GT6_LV2_INVALID, 0);
        return handled(gt6_lv2_usb_open_pipe(usb, a, b, (uint8_t)f), 0);
    case 538: /* sys_usbd_open_default_pipe(handle, device_id) */
        return handled(gt6_lv2_usb_open_pipe(usb, a, b, 0), 0);
    case 539: /* sys_usbd_close_pipe(handle, pipe_id) */
        return handled(gt6_lv2_usb_close_pipe(usb, a, b), 0);
    case 540: /* sys_usbd_receive_event(handle, *a, *b, *c) */
        result = gt6_lv2_usb_receive_event(usb, a, b, c, d);
        return handled(result, result == GT6_LV2_NO_EVENT);
    case 543: /* sys_usbd_transfer_data(handle, pipe, data, len, setup, type) */
        return handled(gt6_lv2_usb_transfer_data(usb, a, b, c, d, e, now_ms), 0);
    case 545: /* sys_usbd_get_transfer_status(handle, id, unk, *status, *count) */
        return handled(gt6_lv2_usb_get_transfer_status(usb, a, b, d, e), 0);
    case 559: /* sys_usbd_register_extra_ldd(handle, name, len, vid, pid0, pid1) */
        return handled(gt6_lv2_usb_register_extra_ldd(usb, a, b, (uint16_t)c,
                                                      (uint16_t)d, (uint16_t)e,
                                                      (uint16_t)f), 0);
    /* 535/536/558 name-only LDD functions, 541, 542 attach, 544 and other
     * variants require a real GT6 call trace or another model. Never fake
     * success, especially on sys_usbd_attach. */
    default:
        return unknown();
    }
}

int gt6_usb_abi_guest_result(Gt6UsbAbiResult result, uint32_t *out_result)
{
    if (!result.handled || result.must_wait || !out_result) return 0;
    /* Match the CELL_E* values in ps3recomp's public error_codes.h. */
    switch (result.value) {
    case GT6_LV2_BAD_MEMORY: *out_result = 0x8001000du; break; /* EFAULT */
    case GT6_LV2_BUSY: *out_result = 0x8001000au; break;       /* EBUSY */
    case GT6_LV2_INVALID: *out_result = 0x80010002u; break;    /* EINVAL */
    case GT6_LV2_UNSUPPORTED: *out_result = 0x80010037u; break;/* ENOTSUP */
    case GT6_LV2_NO_EVENT: return 0; /* never fake an empty USB event */
    default:
        if (result.value < 0) return 0; /* unknown private failure */
        *out_result = (uint32_t)result.value;
        break;
    }
    return 1;
}
