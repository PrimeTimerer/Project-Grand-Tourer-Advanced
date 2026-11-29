/* SPDX-License-Identifier: MIT
 * Included by hle_native_bridge.c after original HLE bindings are available.
 */
#include "pad_hle_binding.h"
#include "wincompat/windows.h"

static Gt6PadLdd s_pad;
static Gt6PadRealFn s_pad_original[GT6_PAD_BASE_COUNT];
static CRITICAL_SECTION s_pad_lock;
static uint32_t s_pad_work_page;

static int32_t original_pad(void *opaque,Gt6PadOp op,uint64_t a,uint64_t b)
{
    (void)opaque;
    if ((unsigned)op>=GT6_PAD_BASE_COUNT || !s_pad_original[op])
        return GT6_PAD_INVALID;
    return s_pad_original[op](a,b);
}

static void call_pad(void *ctx,Gt6PadOp op)
{
    if (!ctx) return;
    uint64_t *gpr=(uint64_t*)ctx;
    EnterCriticalSection(&s_pad_lock);
    /* USB descriptor arena occupies the first 59 bytes of its 64-KiB page.
     * Reserve the separate 124-byte pad-info scratch at +0x200, restore it
     * immediately after querying the original pad service. */
    uint32_t page=__atomic_load_n(&g_hle_guest_descriptor_page,__ATOMIC_ACQUIRE);
    if (op==GT6_PAD_LDD_REGISTER && !page) {
        /* Logical pad registration can happen before the USB driver opens.
         * Use the same existing tracked guest allocator only in that case. */
        if (!s_pad_work_page)
            s_pad_work_page=allocate_usb_guest_descriptors(ctx);
        page=s_pad_work_page;
    }
    const uint32_t scratch=page && page<=UINT32_MAX-0x10000u ? page+0x200u : 0;
    const int32_t result=gt6_pad_call(&s_pad,op,gpr[3],gpr[4],scratch);
    gpr[3]=(uint32_t)result;
    LeaveCriticalSection(&s_pad_lock);
}
#define PAD_WRAP(id,nid,name) static void WIN_ABI pad_##id(void *ctx) {call_pad(ctx,GT6_PAD_##id);}
GT6_PAD_REAL_SERVICES(PAD_WRAP)
GT6_PAD_LOGICAL_SERVICES(PAD_WRAP)
#undef PAD_WRAP

static void register_pad_services(void)
{
#define PAD_REGISTER(id,nid,name) s_hle_register(nid,#name,pad_##id);
    GT6_PAD_REAL_SERVICES(PAD_REGISTER)
    GT6_PAD_LOGICAL_SERVICES(PAD_REGISTER)
#undef PAD_REGISTER
}

static int prepare_pad_services(void)
{
    if (!bind_original_pad_services(&s_layout,s_pad_original)) return 0;
    if (!InitializeCriticalSectionEx(&s_pad_lock,0,0)) return 0;
    gt6_pad_init(&s_pad,0,native_guest_read,native_guest_write,original_pad);
    return 1;
}

static void append_pad_ldd_report(report_buf *report)
{
    EnterCriticalSection(&s_pad_lock);
    append_text(report,"PAD_LDD active=");append_dec(report,gt6_pad_active(&s_pad));
    append_text(report," register_calls=");append_dec(report,s_pad.register_attempts);
    append_text(report," register_ok=");append_dec(report,s_pad.registrations);
    append_text(report," register_result=");append_hex(report,(uint32_t)s_pad.last_register,8);
    append_text(report," data_insert=");append_dec(report,s_pad.inserts);
    append_text(report," data_read=");append_dec(report,s_pad.reads);
    append_text(report," info_merged=");append_dec(report,s_pad.info_calls);
    append_text(report," unregister=");append_dec(report,s_pad.unregistrations);
    append_text(report,"\r\n");
    LeaveCriticalSection(&s_pad_lock);
}
