/* SPDX-License-Identifier: MIT
 * GT6 in-process cellUsbd integration for the SDL2 forwarding
 * proxy. Included by sdl2_proxy_native.c only for GT6_NATIVE_HLE_DLL.
 * This intentionally uses ps3recomp's ORIGINAL HLE registration API instead
 * of patching executable instructions, changing the LV2 syscall table, or
 * pretending that an SDL joystick is a DualShock game controller.
 */
#ifndef GT6_NATIVE_HLE_DLL
#error This adapter is only built as the opt-in HLE DLL variant
#endif

#include "gt6_runtime_layout.h"

static Gt6RuntimeLayout s_layout;
#define GT6_HLE_CTX_CAP         256u
#define GT6_HLE_HOOKS           16u
#include "../pad_ldd.h"
#define GT6_HLE_TOTAL (GT6_HLE_HOOKS+GT6_PAD_OP_COUNT)
#define GT6_PPU_HASH_CAP        0x40000u

typedef void (WIN_ABI *gt6_hle_register_func)(uint32_t, const char*,
                                              void (WIN_ABI *)(void*));
typedef uint64_t (WIN_ABI *gt6_ppu_guest_call_func)(uint32_t,
              uint64_t,uint64_t,uint64_t,uint64_t,
              uint64_t,uint64_t,uint64_t,uint64_t);

static gt6_hle_register_func s_hle_register;
static gt6_ppu_guest_call_func s_ppu_guest_call;
static volatile uint32_t s_hle_worker_started;
static uint32_t allocate_usb_guest_descriptors(void *guest_ppu);
#include "pad_hle_adapter.c"

/* Exact pinned ps3recomp HLE context record: 24 bytes, fields at 0/8/16. */
typedef struct gt6_hle_context_entry {
    uint32_t nid;
    uint32_t unused;
    void (WIN_ABI *fn)(void*);
    const char *name;
} gt6_hle_context_entry;
_Static_assert(sizeof(gt6_hle_context_entry)==24, "HLE context ABI changed");

static uint32_t guest_be32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0]<<24) | ((uint32_t)bytes[1]<<16) |
           ((uint32_t)bytes[2]<<8) | bytes[3];
}

static int host_executable_address(const uint8_t *base, uintptr_t address)
{
    (void)base;
    return within_region(s_layout.text,s_layout.text_size,(const void*)address,1);
}

/* ppu_guest_call() at 080A6930 contains the host PPU hash-table lookup.
 * The verified instruction layout uses (code*0x379B1)&0x3FFFF and
 * two resolved arrays. This is only a precheck: the original function
 * still creates the actual PPU stack/TLS/trampoline context. */
static int guest_code_registered(uint32_t guest_code)
{
    if (!guest_code || !g_handlers_base) return 0;
    const uint8_t *base=(const uint8_t*)GetModuleHandleA(0);
    if (!base) return 0;
    const uintptr_t *functions=(const uintptr_t*)(const void*)s_layout.ppu_functions;
    const uint32_t *keys=(const uint32_t*)(const void*)s_layout.ppu_keys;
    uint32_t slot=(guest_code*0x379B1u)&(GT6_PPU_HASH_CAP-1u);
    for (unsigned n=0;n<GT6_PPU_HASH_CAP;n++) {
        const uintptr_t fn=functions[slot];
        if (!fn) return 0;
        if (keys[slot]==guest_code) return host_executable_address(base,fn);
        slot=(slot+1u)&(GT6_PPU_HASH_CAP-1u);
    }
    return 0;
}

static int safe_guest_opd(uint32_t opd)
{
    uint8_t raw[8];
    if (!opd || native_guest_read(0,opd,raw,sizeof raw)!=0) return 0;
    const uint32_t code=guest_be32(raw);
    return guest_code_registered(code);
}

static int invoke_guest_ldd(void *unused, uint32_t opd,
                            uint32_t device_id, int32_t *guest_result)
{
    (void)unused;
    if (!guest_result || !s_ppu_guest_call || !safe_guest_opd(opd)) {
        __sync_fetch_and_add(&g_hle_guest_callback_failed,1);
        return 0;
    }
    *guest_result=(int32_t)(uint32_t)s_ppu_guest_call(opd,device_id,
                                     0,0,0,0,0,0,0);
    __sync_fetch_and_add(&g_hle_guest_callback_ok,1);
    return 1;
}

static int invoke_guest_done(void *unused, uint32_t opd,
                             int32_t result, int32_t length, uint32_t arg)
{
    (void)unused;
    if (!s_ppu_guest_call || !safe_guest_opd(opd)) {
        __sync_fetch_and_add(&g_hle_guest_done_failed,1);
        return 0;
    }
    (void)s_ppu_guest_call(opd,(uint32_t)result,(uint32_t)length,arg,
                           0,0,0,0,0);
    __sync_fetch_and_add(&g_hle_guest_done_ok,1);
    return 1;
}

static uint32_t WIN_ABI guest_usb_worker(void *unused)
{
    (void)unused;
    while (g_usb && gt6_usb_sync_hle_wait_work(g_usb)) {
        (void)gt6_usb_sync_hle_pump_callbacks(g_usb,invoke_guest_ldd,0,4);
        (void)gt6_usb_sync_hle_pump_done(g_usb,invoke_guest_done,0,
                                          GT6_HLE_DONE_CAPACITY);
    }
    return 0;
}

static int start_guest_usb_worker(void)
{
    if (s_hle_worker_started) return 1;
    gt6_handle thread=CreateThread(0,0,guest_usb_worker,0,0,0);
    if (!thread) return 0;
    (void)CloseHandle(thread); /* Lives until GT6 exits; no DLL unmapping. */
    s_hle_worker_started=1;
    return 1;
}

/* Reserve the required guest descriptor page through the EXISTING tracked
 * LV2 #348 allocator. No guessed guest EA, no VirtualAlloc at a game address.
 * A four-byte scratch lives below the currently executing guest stack pointer
 * only for this synchronous call. Its previous bytes are restored. */
static uint32_t allocate_usb_guest_descriptors(void *guest_ppu)
{
    if (!guest_ppu || !g_guest_base || !g_handlers_base) return 0;
    const uint64_t *gpr=(const uint64_t*)guest_ppu;
    if (gpr[1]>UINT32_MAX || gpr[1]<0x10200u) return 0;
    const uint32_t scratch=(uint32_t)gpr[1]-0x80u;
    uint8_t before[4],out[4];
    if (native_guest_read(0,scratch,before,4)!=0 ||
        !native_guest_access(scratch,4,1)) return 0;

    lv2_fn *handlers=(lv2_fn*)(uintptr_t)g_handlers_base;
    const uint8_t *base=(const uint8_t*)GetModuleHandleA(0);
    if (!base || !host_executable_address(base,(uintptr_t)handlers[348])) return 0;
    const uint8_t zero[4]={0,0,0,0};
    if (native_guest_write(0,scratch,zero,4)!=0) return 0;
    uint64_t temp_gpr[32]={0};
    temp_gpr[3]=0x10000u;    /* allocate one real 64-KiB page */
    temp_gpr[4]=0x200u;      /* SYS_MEMORY_PAGE_SIZE_64K */
    temp_gpr[5]=scratch;
    const int64_t status=handlers[348](temp_gpr);
    const int got=native_guest_read(0,scratch,out,4)==0;
    (void)native_guest_write(0,scratch,before,4);
    const uint32_t ea=got ? guest_be32(out):0;
    if (status!=0 || !ea || !native_guest_access(ea,0x10000u,1)) return 0;
    return ea;
}

static uint32_t prepare_guest_usb_session(void *guest_ppu)
{
    /* Serialized by the existing USB model. Use the same descriptor
     * allocator and worker as the ordinary Init path. */
    uint32_t page=__atomic_load_n(&g_hle_guest_descriptor_page,__ATOMIC_ACQUIRE);
    if (!page) {
        page=allocate_usb_guest_descriptors(guest_ppu);
        __atomic_store_n(&g_hle_guest_descriptor_page,page,__ATOMIC_RELEASE);
    }
    if (!page || !start_guest_usb_worker()) return 0;
    return page;
}

int32_t gt6_native_g27_hle_dispatch_ctx(Gt6HleUsbOp op,
                                        const uint64_t args[8], void *guest_ppu)
{
    if ((unsigned)op>=GT6_HLE_USB_OP_COUNT || !g_hle_ready || !g_usb)
        return op==GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR ||
               op==GT6_HLE_USB_GET_PRIVATE_DATA ? 0 : (int32_t)0x80110001u;
    __sync_fetch_and_add(&g_hle_calls[op],1);
    for (unsigned i=0;i<4;i++)
        __atomic_store_n(&g_hle_last_args[op][i],(uint32_t)args[i],__ATOMIC_RELAXED);
    const int32_t status=gt6_usb_sync_hle_call_prepared(g_usb,op,args,now_ms(),
                                      prepare_guest_usb_session,guest_ppu);
    __atomic_store_n(&g_hle_last_result[op],(uint32_t)status,__ATOMIC_RELAXED);
    return status;
}

/* This is a DLL-local shim used by the original, shared NID registration
 * file. The resolved ps3recomp implementation owns the HLE table. */
void ps3_hle_register_ctx(uint32_t nid,const char *name,
                          void (*handler)(void*))
{
    if (s_hle_register)
        s_hle_register(nid,name,(void (WIN_ABI *)(void*))handler);
}

static const uint32_t s_usbd_nids[GT6_HLE_HOOKS]={
    0xD0E766FEu,0x35F22AC3u,0x7FE92C54u,0xBD554BCBu,
    0x90460081u,0x2FB08E1Eu,0x254289ACu,0x9763E962u,
    0x0F411262u,0x97CF128Eu,0xAC77EB78u,0x5DE3AF36u,
    0x63BFDB97u,0xBDBD2428u,0xDB819E03u,0x5C832BD7u
};

static uint32_t WIN_ABI gt6_hle_preinit_worker(void *unused)
{
    (void)unused;
    const uint8_t *base=(const uint8_t*)GetModuleHandleA(0);
    report_buf log;log.used=0;
    append_text(&log,"GT6 G29 native G27 cellUsbd DLL HLE v0.7.8; MOTOR OFF by default\r\n");
    /* Write as soon as this worker starts, before image/VM validation or
     * waiting for guest readiness. Kept separate from the live report. */
    save_boot_report(base,&log);
    if (!resolve_runtime_layout(base,&s_layout)) {
        append_text(&log,"FAIL: supported HLE/LV2 runtime layout not found; game update requires ABI review\r\n");
        goto failed;
    }
    append_text(&log,"PASS: HLE/LV2 runtime layout identified without EXE SHA/size pin\r\n");
    append_line_hex(&log,"register_ctx_rva=",(uintptr_t)s_layout.register_ctx-(uintptr_t)base);
    append_line_hex(&log,"ppu_guest_call_rva=",(uintptr_t)s_layout.ppu_guest_call-(uintptr_t)base);
    append_line_hex(&log,"lv2_handlers_rva=",(uintptr_t)s_layout.lv2_handlers-(uintptr_t)base);
    save_boot_report(base,&log);
    void *bridge=GetProcAddress((gt6_handle)base,"gt6_trainer_bridge");
    if (!bridge || !runtime_data(&s_layout,bridge,64) ||
        !same_bytes((const uint8_t*)bridge,(const uint8_t*)"GT6NTR01",8) ||
        read32((const uint8_t*)bridge+8)!=1 ||
        read32((const uint8_t*)bridge+12)!=64) {
        append_text(&log,"FAIL: trainer bridge ABI\r\n");goto failed;
    }
    append_text(&log,"WAIT: guest VM readiness\r\n");
    save_boot_report(base,&log);
    for (;;) {
        if (read32((const uint8_t*)bridge+36)==1) {
            memcpy(&g_guest_base,(const uint8_t*)bridge+16,8);
            if (g_guest_base) break;
        }
        Sleep(10);
    }

    uint32_t *count=(uint32_t*)(void*)s_layout.ctx_count;
    const gt6_hle_context_entry *entries=(const gt6_hle_context_entry*)
                                     (const void*)s_layout.ctx_table;
    const uint32_t old=*count;
    g_hle_preexisting=old;
    if (old>GT6_HLE_CTX_CAP-GT6_HLE_TOTAL) {
        append_text(&log,"FAIL: insufficient free HLE context entries\r\n");
        goto failed;
    }
    for (unsigned i=0;i<old;i++) {
        for (unsigned j=0;j<GT6_HLE_HOOKS;j++)
            if (entries[i].nid==s_usbd_nids[j]) {
                append_text(&log,"FAIL: target cellUsbd NID already in context table\r\n");
                goto failed;
            }
        for (unsigned j=0;j<GT6_PAD_OP_COUNT;j++)
            if (entries[i].nid==pad_services[j].nid) {
                append_text(&log,"FAIL: original cellPad service uses a different context ABI\r\n");
                goto failed;
            }
    }
    append_text(&log,"WAIT: original cellPad services\r\n");
    save_boot_report(base,&log);
    if (!prepare_pad_services()) {
        append_text(&log,"FAIL: cannot validate original cellPad service registry\r\n");
        goto failed;
    }
    append_text(&log,"PASS: all 12 original cellPad services bound\r\n");

    g_handlers_base=(uintptr_t)s_layout.lv2_handlers; /* raw LV2 remains intact */
    s_ppu_guest_call=(gt6_ppu_guest_call_func)(void*)
                                          s_layout.ppu_guest_call;
    s_hle_register=(gt6_hle_register_func)(void*)
                                          s_layout.register_ctx;
    g_usb=gt6_usb_sync_create_with_guest_io(0xffffffffu,0,
                                           native_guest_read,native_guest_write);
    if (!g_usb) {
        append_text(&log,"FAIL: virtual G27 USB model init\r\n");goto failed;
    }

    /* All 16 existing PS3 HLE wrappers are reused, not reimplemented. The
     * game's genuine register_ctx() stores the entries and publishes count. */
    gt6_hle_register_handlers();
    register_pad_services();
    if (*count!=old+GT6_HLE_TOTAL) {
        append_text(&log,"FAIL: HLE registration count mismatch\r\n");goto failed;
    }
    __sync_synchronize();
    g_hle_ready=1;
    append_text(&log,"PASS: registered 16 cellUsbd + 16 cellPad/LDD services before SDL input\r\n");
    append_text(&log,"Original LV2 syscall entries unchanged; USB connected only on G29 attach\r\n");
    save_boot_report(base,&log);
    start_native_worker();
    return 0;
failed:
    g_hle_failure=1;
    save_boot_report(base,&log);
    return 0;
}
