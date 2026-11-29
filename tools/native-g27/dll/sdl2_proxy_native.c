/* SPDX-License-Identifier: MIT
 * GT6 20261126-0229: opt-in, actual guest LV2 USB -> virtual G27 -> SDL2 G29.
 * Experimental in-game build. No force without explicit .ENABLE marker,
 * fresh guest OUT report and native indefinite SDL2 FFB with configurable gain.
 */
#define GT6_NATIVE_MODE 1
#include "sdl2_proxy_probe.c"  /* proven exact EXE/SDL2 loader and PE checks */
#include "../lv2_usb_sync.h"
#include "../g29_input.h"
#include <string.h>
#ifdef GT6_NATIVE_HLE_DLL
#include "../integration/gt6_hle_registration.h"
#endif

typedef int64_t (WIN_ABI *lv2_fn)(void* ppu_context);
typedef struct native_sdl {
    int (WIN_ABI *num_joysticks)(void);
    uint16_t (WIN_ABI *vendor)(int);
    uint16_t (WIN_ABI *product)(int);
    void* (WIN_ABI *open)(int);
    void (WIN_ABI *close)(void*);
    int (WIN_ABI *attached)(void*);
    int (WIN_ABI *num_axes)(void*);
    int (WIN_ABI *num_buttons)(void*);
    int16_t (WIN_ABI *axis)(void*,int);
    uint8_t (WIN_ABI *hat)(void*,int);
    uint8_t (WIN_ABI *button)(void*,int);
    void (WIN_ABI *update)(void);
    int (WIN_ABI *init)(uint32_t);
    uint32_t (WIN_ABI *was_init)(uint32_t);
    int (WIN_ABI *is_haptic)(void*);
    void* (WIN_ABI *haptic_open)(void*);
    uint32_t (WIN_ABI *haptic_query)(void*);
    int (WIN_ABI *haptic_new)(void*,void*);
    int (WIN_ABI *haptic_update)(void*,int,void*);
    int (WIN_ABI *haptic_run)(void*,int,uint32_t);
    int (WIN_ABI *haptic_stop)(void*,int);
    void (WIN_ABI *haptic_destroy)(void*,int);
    void (WIN_ABI *haptic_close)(void*);
    const char* (WIN_ABI *error)(void);
} native_sdl;

static native_sdl g_sdl;
static void* g_joy;
static void* g_haptic;
static int g_effect_id = -1;
static uint8_t g_effect_running;
static int16_t g_effect_level;
static uint32_t g_effect_duration_ms;
static uint64_t g_effect_started_ms;
static Gt6UsbSync* g_usb;
static Gt6FfbPump g_pump;
static Gt6G29Motion g_motion;
static uintptr_t g_handlers_base;
static uintptr_t g_guest_base;
static volatile uint32_t g_calls[12];
static volatile uint32_t g_errors[12];
static volatile uint32_t g_first[12][4];
static volatile uint32_t g_last_return[12];
static volatile uint32_t g_ready;
static long g_exit_requested;
static long g_native_exited;
static int g_exit_registered;
#ifdef GT6_NATIVE_HLE_DLL
static volatile uint32_t g_hle_ready;
static volatile uint32_t g_hle_failure;
static uint32_t g_hle_preexisting;
static uint32_t g_hle_calls[GT6_HLE_USB_OP_COUNT];
static uint32_t g_hle_last_args[GT6_HLE_USB_OP_COUNT][4];
static uint32_t g_hle_last_result[GT6_HLE_USB_OP_COUNT];
static uint32_t g_hle_guest_callback_ok;
static uint32_t g_hle_guest_callback_failed;
static uint32_t g_hle_guest_done_ok;
static uint32_t g_hle_guest_done_failed;
static uint32_t g_hle_guest_descriptor_page;
static void append_pad_ldd_report(report_buf *report);
#endif
static uint8_t g_ffb_requested;
static uint8_t g_throttle_calibrated;
static uint8_t g_brake_calibrated;
static uint8_t g_clutch_calibrated;
static uint8_t g_clutch_available;
static uint64_t g_g29_last_scan_ms;
static volatile uint32_t g_motor_sends;
static volatile uint32_t g_motor_errors;
static volatile uint32_t g_motor_stop_errors;
static volatile int32_t g_motor_level;
static uint32_t g_motor_gain_percent = 50;
static char g_ffb_marker_file[2048];

#ifndef GT6_NATIVE_HLE_DLL
static const uint32_t g_nums[12] = {530,531,532,533,534,537,538,539,540,543,545,559};
static lv2_fn g_callbacks[12];
#endif

static void append_line_hex(report_buf* b, const char* label, uintptr_t value)
{
    append_text(b, label); append_hex(b, value, 16); append_text(b, "\r\n");
}

static int native_guest_access(uint32_t ea, uintptr_t count, int writable)
{
    if (!g_guest_base || ea < 0x10000u || !count || count > 0x100000u ||
        (uint64_t)ea + count > 0xffffffffu) return 0;
    uintptr_t begin = g_guest_base + (uintptr_t)ea;
    uintptr_t end = begin + count;
    if (begin < g_guest_base || end < begin) return 0;
    while (begin < end) {
        gt6_mbi info;
        if (VirtualQuery((void*)begin, &info, sizeof info) != sizeof info ||
            info.state != MEM_COMMIT || (info.protect & PAGE_GUARD)) return 0;
        uint32_t p = info.protect & 0xffu;
        int can_read = (p == 2 || p == 4 || p == 8 || p == 0x20 || p == 0x40 || p == 0x80);
        int can_write = (p == 4 || p == 8 || p == 0x40 || p == 0x80);
        if (!(writable ? can_write : can_read)) return 0;
        uintptr_t next = (uintptr_t)info.base_address + info.region_size;
        if (next <= begin) return 0;
        begin = next;
    }
    return 1;
}

static int native_guest_read(void* context, uint32_t ea, void* out, size_t bytes)
{
    (void)context;
    if (!native_guest_access(ea, bytes, 0)) return -1;
    memcpy(out, (const void*)(g_guest_base + ea), bytes);
    return 0;
}

static int native_guest_write(void* context, uint32_t ea, const void* data, size_t bytes)
{
    (void)context;
    if (!native_guest_access(ea, bytes, 1)) return -1;
    /* Direct guest buffer write. SPU reservation coherence is not yet
     * verified for this DLL; only bounded USB buffers are ever written. */
    memcpy((void*)(g_guest_base + ea), data, bytes);
    return 0;
}

static uint64_t now_ms(void)
{
    return GetTickCount64();
}

#ifndef GT6_NATIVE_HLE_DLL
static int64_t native_call(void* ppu, unsigned index)
{
    uint32_t call_number=__sync_add_and_fetch(&g_calls[index], 1);
    const uint64_t* gpr = (const uint64_t*)ppu;
    if (!gpr) return (int64_t)(int32_t)0x80010002u;
    if (call_number == 1) {
        for (unsigned i=0; i<4; i++) g_first[index][i] = (uint32_t)gpr[3+i];
    }
    /* #540 already has a real port handler. Leave other USB handles alone. */
    if (g_nums[index]==540 && (uint32_t)gpr[3] != GT6_LV2_USB_HANDLE)
        return g_callbacks[index](ppu);
    if (!g_usb || !g_ready) return (int64_t)(int32_t)0x80010002u;
    Gt6UsbAbiResult result = gt6_usb_sync_call(g_usb, g_nums[index], gpr,
                                                now_ms(), 1);
    uint32_t guest = 0x80010002u;
    if (!gt6_usb_abi_guest_result(result, &guest)) {
        __sync_fetch_and_add(&g_errors[index], 1);
    }
    g_last_return[index]=guest;
    return (int64_t)(int32_t)guest;
}

#define GEN_CALLBACK(i) static int64_t WIN_ABI handler_##i(void* ctx) {return native_call(ctx,i);}
GEN_CALLBACK(0) GEN_CALLBACK(1) GEN_CALLBACK(2) GEN_CALLBACK(3)
GEN_CALLBACK(4) GEN_CALLBACK(5) GEN_CALLBACK(6) GEN_CALLBACK(7)
GEN_CALLBACK(8) GEN_CALLBACK(9) GEN_CALLBACK(10) GEN_CALLBACK(11)
#undef GEN_CALLBACK

static const lv2_fn g_hook_fns[12] = {handler_0,handler_1,handler_2,handler_3,
    handler_4,handler_5,handler_6,handler_7,handler_8,handler_9,handler_10,handler_11};

static int install_handlers(const uint8_t* base)
{
    lv2_fn* table = (lv2_fn*)(void*)(base + RVA_HANDLERS);
    if (!table_is_readable(table, 1024u*sizeof(void*))) return 0;
    gt6_mbi mbi;
    if (VirtualQuery(table, &mbi, sizeof mbi) != sizeof mbi) return 0;
    uint32_t access = mbi.protect & 0xffu;
    if (!(access == 4 || access == 8 || access == 0x40 || access == 0x80)) return 0;
    for (unsigned i=0; i<12; i++) {
        uintptr_t expected = (uintptr_t)base + (g_nums[i]==540 ? 0x05E887F0u : 0x05E90420u);
        if ((uintptr_t)table[g_nums[i]] != expected) return 0;
    }
    g_handlers_base = (uintptr_t)table;
    for (unsigned i=0; i<12; i++) {
        g_callbacks[i] = table[g_nums[i]];
        if (!__sync_bool_compare_and_swap(&table[g_nums[i]],g_callbacks[i],g_hook_fns[i])) {
            /* Fail closed and undo only entries installed by us. */
            for (unsigned j=0;j<i;j++)
                (void)__sync_bool_compare_and_swap(&table[g_nums[j]],g_hook_fns[j],g_callbacks[j]);
            return 0;
        }
    }
    return 1;
}
#endif

static void* sdl_get(gt6_handle dll, const char* name)
{
    return GetProcAddress(dll,name);
}

#define GETSDL(member,type,name) g_sdl.member = (type)sdl_get(sdl,name); if (!g_sdl.member) return 0
static int init_sdl_functions(void)
{
    gt6_handle sdl=GetModuleHandleA("SDL2_orig.dll");
    if (!sdl) sdl=LoadLibraryA("SDL2_orig.dll");
    if (!sdl) return 0;
    GETSDL(num_joysticks,int (WIN_ABI*)(void),"SDL_NumJoysticks");
    GETSDL(vendor,uint16_t (WIN_ABI*)(int),"SDL_JoystickGetDeviceVendor");
    GETSDL(product,uint16_t (WIN_ABI*)(int),"SDL_JoystickGetDeviceProduct");
    GETSDL(open,void* (WIN_ABI*)(int),"SDL_JoystickOpen");
    GETSDL(close,void (WIN_ABI*)(void*),"SDL_JoystickClose");
    GETSDL(attached,int (WIN_ABI*)(void*),"SDL_JoystickGetAttached");
    GETSDL(num_axes,int (WIN_ABI*)(void*),"SDL_JoystickNumAxes");
    GETSDL(num_buttons,int (WIN_ABI*)(void*),"SDL_JoystickNumButtons");
    GETSDL(axis,int16_t (WIN_ABI*)(void*,int),"SDL_JoystickGetAxis");
    GETSDL(hat,uint8_t (WIN_ABI*)(void*,int),"SDL_JoystickGetHat");
    GETSDL(button,uint8_t (WIN_ABI*)(void*,int),"SDL_JoystickGetButton");
    GETSDL(update,void (WIN_ABI*)(void),"SDL_JoystickUpdate");
    GETSDL(init,int (WIN_ABI*)(uint32_t),"SDL_InitSubSystem");
    GETSDL(was_init,uint32_t (WIN_ABI*)(uint32_t),"SDL_WasInit");
    GETSDL(is_haptic,int (WIN_ABI*)(void*),"SDL_JoystickIsHaptic");
    GETSDL(haptic_open,void* (WIN_ABI*)(void*),"SDL_HapticOpenFromJoystick");
    GETSDL(haptic_query,uint32_t (WIN_ABI*)(void*),"SDL_HapticQuery");
    GETSDL(haptic_new,int (WIN_ABI*)(void*,void*),"SDL_HapticNewEffect");
    GETSDL(haptic_update,int (WIN_ABI*)(void*,int,void*),"SDL_HapticUpdateEffect");
    GETSDL(haptic_run,int (WIN_ABI*)(void*,int,uint32_t),"SDL_HapticRunEffect");
    GETSDL(haptic_stop,int (WIN_ABI*)(void*,int),"SDL_HapticStopEffect");
    GETSDL(haptic_destroy,void (WIN_ABI*)(void*,int),"SDL_HapticDestroyEffect");
    GETSDL(haptic_close,void (WIN_ABI*)(void*),"SDL_HapticClose");
    GETSDL(error,const char* (WIN_ABI*)(void),"SDL_GetError");
    return 1;
}
#undef GETSDL

static void fill_constant(uint8_t effect[128], int16_t level, uint32_t duration)
{
    memset(effect,0,128);
    effect[0]=1;                   /* SDL_HAPTIC_CONSTANT */
    effect[4]=3;                   /* SDL_HAPTIC_STEERING_AXIS */
    effect[8]=1;                   /* X direction */
    effect[20]=(uint8_t)duration;
    effect[21]=(uint8_t)(duration>>8);
    effect[22]=(uint8_t)(duration>>16);
    effect[23]=(uint8_t)(duration>>24);
    effect[30]=(uint8_t)level;
    effect[31]=(uint8_t)((uint16_t)level>>8);
}

static void motor_stop(void* context)
{
    (void)context;
    if (g_haptic && g_effect_id>=0 && g_effect_running &&
        g_sdl.haptic_stop(g_haptic,g_effect_id)<0) {
        /* An indefinite effect has no timeout to rescue a failed STOP.
         * Release the effect and the device; never rearm automatically. */
        __sync_fetch_and_add(&g_motor_stop_errors,1);
        g_sdl.haptic_destroy(g_haptic,g_effect_id);
        g_sdl.haptic_close(g_haptic);
        g_haptic=0;
        g_effect_id=-1;
        g_pump.enabled=0;
        g_pump.faulted=1;
    }
    g_effect_running=0;
    g_effect_level=0;
    g_effect_duration_ms=0;
    g_effect_started_ms=0;
    g_motor_level=0;
}

static int motor_send(void* context, int16_t level, uint32_t duration)
{
    (void)context;
    if (!g_haptic || g_effect_id<0 || duration==0 ||
        (duration>GT6_PUMP_MAX_HOLD_MS && duration!=GT6_PUMP_INFINITE_MS) ||
        level==INT16_MIN ||
        (duration!=GT6_PUMP_INFINITE_MS &&
         (level>16384 || level< -16384))) return -1;
    if (!level) {motor_stop(context); return g_pump.faulted ? -1 : 0;}
    const uint64_t time=now_ms();
    /* Native mode: retain the running SDL effect indefinitely and update
     * only changed force, as in RPCS3/PCSX2. Legacy finite diagnostics
     * still re-arm before expiration. */
    const int needs_update=!g_effect_running || g_effect_level!=level ||
                           g_effect_duration_ms!=duration;
    const int needs_run=!g_effect_running || time<g_effect_started_ms ||
                        (duration!=GT6_PUMP_INFINITE_MS &&
                         time-g_effect_started_ms >= (uint64_t)(duration*3u/4u));
    uint8_t effect[128];
    if (needs_update) fill_constant(effect,level,duration);
    int failed = needs_update && g_sdl.haptic_update(g_haptic,g_effect_id,effect)<0;
    if (!failed && needs_run) {
        /* A failed Run may have partially started the physical effect. */
        g_effect_running=1;
        failed=g_sdl.haptic_run(g_haptic,g_effect_id,1)<0;
    }
    if (failed) {
        __sync_fetch_and_add(&g_motor_errors,1);
        motor_stop(context);
        return -1;
    }
    if (needs_run) g_effect_started_ms=time;
    g_effect_running=1;
    g_effect_level=level;
    g_effect_duration_ms=duration;
    g_motor_level=level;
    if (needs_update || needs_run) __sync_fetch_and_add(&g_motor_sends,1);
    return 0;
}

/* Opt-in file: empty = 50% default; signed decimal percentage -100..100.
 * A negative number reverses the physical force direction. */
static int marker_gain_percent(const char* path, uint32_t* percent, int* invert)
{
    gt6_handle file=CreateFileA(path,0x80000000u,3u,0,3u,0x80u,0);
    if (file==(gt6_handle)(uintptr_t)-1) return 0;
    char data[32];
    uint32_t count=0;
    const int ok=ReadFile(file,data,sizeof data,&count,0);
    (void)CloseHandle(file);
    if (!ok || count==sizeof data) return 0;
    uint32_t i=0;
    while (i<count && (data[i]==' '||data[i]=='\r'||data[i]=='\n'||data[i]=='\t')) i++;
    if (i==count) { *percent=50; *invert=0; return 1; }
    int reverse=0;
    if (data[i]=='-' || data[i]=='+') {
        reverse=(data[i]=='-');
        i++;
    }
    uint32_t value=0, digits=0;
    while (i<count && data[i]>='0' && data[i]<='9') {
        value=value*10u+(uint32_t)(data[i++]-'0');
        digits++;
        if (value>100u) return 0;
    }
    if (!digits) return 0;
    while (i<count && (data[i]==' '||data[i]=='\r'||data[i]=='\n'||data[i]=='\t')) i++;
    if (i!=count) return 0;
    *percent=value;
    *invert=reverse;
    return 1;
}

static int try_open_motor(void)
{
    if (!g_ffb_requested || g_pump.faulted || !g_joy ||
        (!(g_sdl.was_init(0x1000u)&0x1000u) && g_sdl.init(0x1000u)<0) ||
        g_sdl.is_haptic(g_joy)!=1) return 0;
    g_haptic=g_sdl.haptic_open(g_joy);
    if (!g_haptic) return 0;
    if (!(g_sdl.haptic_query(g_haptic)&1u)) {
        g_sdl.haptic_close(g_haptic);g_haptic=0;
        return 0;
    }
    uint8_t effect[128]; fill_constant(effect,0,g_pump.hold_ms);
    g_effect_id=g_sdl.haptic_new(g_haptic,effect);
    if (g_effect_id>=0) return 1;
    g_sdl.haptic_close(g_haptic);g_haptic=0;
    return 0;
}

static void close_motor(void)
{
    motor_stop(0);
    if (g_haptic) {
        if (g_effect_id>=0) g_sdl.haptic_destroy(g_haptic,g_effect_id);
        g_sdl.haptic_close(g_haptic);
    }
    g_haptic=0; g_effect_id=-1;
}

static void reset_pedal_calibration(void)
{
    g_throttle_calibrated=0;
    g_brake_calibrated=0;
    g_clutch_calibrated=0;
    g_clutch_available=0;
}

/* SDL's own joystick enumeration is reused; only one worker owns g_joy.
 * A late plug must be visible to the virtual PS3 USB bus even when the
 * first SDL_InitSubSystem ran before the wheel was connected. */
static int discover_g29(void)
{
    if (g_joy) return 1;
    const int count=g_sdl.num_joysticks();
    for (int i=0;i<count;i++) {
        if (g_sdl.vendor(i)==0x046d && g_sdl.product(i)==0xc24f) {
            g_joy=g_sdl.open(i);
            if (g_joy) break;
        }
    }
    if (!g_joy) return 0;
    reset_pedal_calibration();
    g_clutch_available=g_sdl.num_axes(g_joy)>=4;
    gt6_g29_motion_init(&g_motion);
    if (g_usb) {
        const int motor_open=try_open_motor();
        const int status=gt6_usb_sync_connect_motor(g_usb,&g_pump,motor_open);
        if (motor_open && (status==GT6_PUMP_FAULT || !g_pump.enabled))
            close_motor();
    }
    return 1;
}

static void detach_g29(void)
{
    if (!g_joy) return;
    if (g_usb) {
        (void)gt6_usb_sync_ffb_enable(g_usb,&g_pump,0);
        gt6_usb_sync_set_connected(g_usb,0);
    }
    close_motor();
    g_sdl.close(g_joy);
    g_joy=0;
    reset_pedal_calibration();
}

static void sample_g29_buttons(Gt6G29RawInput *raw)
{
    uint32_t pressed=0;
    const int count=g_sdl.num_buttons(g_joy);
    for (int i=0;i<count && i<23;i++)
        if (g_sdl.button(g_joy,i)) pressed|=1u<<i;
    gt6_g29_decode_buttons(raw,pressed);
}

static void poll_wheel(void)
{
    if (!g_joy) {
        const uint64_t t=now_ms();
        if (t-g_g29_last_scan_ms < 500) return;
        g_g29_last_scan_ms=t;
        if (!discover_g29()) return;
    }
    g_sdl.update();
    if (!g_sdl.attached(g_joy)) {
        detach_g29();
        return;
    }
    Gt6G29RawInput raw;
    memset(&raw,0,sizeof raw);
    raw.steer=g_sdl.axis(g_joy,0);
    raw.throttle=g_sdl.axis(g_joy,1);
    /* Tested G29: wheel, throttle, brake, clutch on axes 0..3.
     * Three-axis fallback has no clutch. */
    raw.brake=g_sdl.axis(g_joy,2);
    if (raw.throttle>28000) g_throttle_calibrated=1;
    if (raw.brake>28000) g_brake_calibrated=1;
    if (!g_throttle_calibrated) raw.throttle=32767;
    if (!g_brake_calibrated) raw.brake=32767;
    raw.throttle_rests_high=raw.brake_rests_high=1;
    if (g_clutch_available) {
        raw.clutch=g_sdl.axis(g_joy,3);
        if (raw.clutch>28000) g_clutch_calibrated=1;
        raw.clutch_present=g_clutch_calibrated;
        raw.clutch_rests_high=1;
    }
    raw.hat_bits=g_sdl.hat(g_joy,0);
    sample_g29_buttons(&raw);
    Gt6G27Input input;
    gt6_g29_to_g27(&raw,&input);
    gt6_usb_sync_set_input(g_usb,&input);
    gt6_g29_motion_update(&g_motion,raw.steer,now_ms());
    if (g_haptic && g_effect_id>=0) {
        int rc=gt6_usb_sync_ffb_tick(g_usb,&g_pump,
               g_motion.position,g_motion.velocity,now_ms());
        if (rc==GT6_PUMP_FAULT) close_motor();
    }
}

#ifndef GT6_NATIVE_HLE_DLL
static void append_counts(report_buf* report)
{
    for (unsigned i=0;i<12;i++) {
        append_text(report,"#"); append_dec(report,g_nums[i]);
        append_text(report," calls="); append_dec(report,g_calls[i]);
        append_text(report," err="); append_dec(report,g_errors[i]);
        append_text(report," first_r3="); append_hex(report,g_first[i][0],8);
        append_text(report," first_r4="); append_hex(report,g_first[i][1],8);
        append_text(report," last_ret="); append_hex(report,g_last_return[i],8);
        append_text(report,"\r\n");
    }
}
#endif

static void WIN_ABI native_process_exit(void)
{
    __atomic_store_n(&g_exit_requested,1,__ATOMIC_RELEASE);
    /* Called by the game's normal CRT exit, before loader notifications.
     * The existing SDL owner performs cleanup. Never join in DllMain. */
    for (unsigned wait=0; wait<250 &&
         !__atomic_load_n(&g_native_exited,__ATOMIC_ACQUIRE); ++wait) Sleep(4);
}

static int register_process_exit(void)
{
    gt6_handle crt=GetModuleHandleA("ucrtbase.dll");
    if (!crt) return 0;
    typedef int (WIN_ABI *register_exit_fn)(void (WIN_ABI *)(void));
    register_exit_fn register_exit=(register_exit_fn)GetProcAddress(crt,"_crt_atexit");
    return register_exit && register_exit(native_process_exit)==0;
}

static uint32_t WIN_ABI gt6_native_worker(void* unused)
{
    (void)unused;
    const uint8_t* base=(const uint8_t*)GetModuleHandleA(0);
    report_buf report; report.used=0;
#ifdef GT6_NATIVE_HLE_DLL
    append_text(&report,"GT6 native virtual G27 DLL v0.7.8: cellUsbd HLE + G29 input\r\n");
#else
    append_text(&report,"GT6 native virtual G27 DLL v0.7.8: LV2 experimental route\r\n");
#endif
    save_report(base,&report);
#ifdef GT6_NATIVE_HLE_DLL
    /* HLE registration can finish before any SDL call, and the first SDL
     * call might be for an unrelated subsystem. Only the HLE worker
     * publishes the guest memory and shared USB model. */
    while (!g_hle_ready && !g_hle_failure) Sleep(10);
    if (!g_hle_ready || !g_usb) {
        append_text(&report,"FAIL: cellUsbd HLE initialization did not complete\r\n");
        save_report(base,&report); return 0;
    }
#else
    if (!check_pe(base)||!check_instruction_signatures(base)||
        !table_is_readable(base+RVA_HANDLERS,8192)) {
        append_text(&report,"FAIL: exact EXE validation\r\n");
        save_report(base,&report); return 0;
    }
    void* bridge=GetProcAddress((gt6_handle)base,"gt6_trainer_bridge");
    if ((uintptr_t)bridge != (uintptr_t)base+RVA_BRIDGE ||
        !same_bytes((const uint8_t*)bridge,(const uint8_t*)"GT6NTR01",8) ||
        read32((const uint8_t*)bridge+8)!=1 ||
        read32((const uint8_t*)bridge+12)!=64) {
        append_text(&report,"FAIL: bridge ABI\r\n");
        save_report(base,&report); return 0;
    }
    uint32_t ready=read32((const uint8_t*)bridge+36);
    if (ready!=1) {
        Sleep(750);
        ready=read32((const uint8_t*)bridge+36);
    }
    if (ready!=1) {
        append_text(&report,"FAIL: guest VM not ready\r\n");
        save_report(base,&report); return 0;
    }
    memcpy(&g_guest_base,(const uint8_t*)bridge+16,8);
    append_line_hex(&report,"guest_base=",g_guest_base);
#endif
    if (!init_sdl_functions()) {
        append_text(&report,"FAIL: SDL2 original exports\r\n");
        save_report(base,&report); return 0;
    }
#ifdef GT6_NATIVE_HLE_DLL
    if (!(g_sdl.was_init(0x200u)&0x200u)) {
        append_text(&report,"WAIT: original SDL joystick subsystem initialization\r\n");
        save_report(base,&report);
    }
    while (!(g_sdl.was_init(0x200u)&0x200u)) Sleep(10);
#else
    g_usb=gt6_usb_sync_create_with_guest_io(0xffffffffu,0,native_guest_read,native_guest_write);
#endif
    if (!g_usb) {
        append_text(&report,"FAIL: virtual USB bridge allocation\r\n");
        save_report(base,&report); if(g_joy)g_sdl.close(g_joy); return 0;
    }
    gt6_g29_motion_init(&g_motion);
    gt6_ffb_pump_init(&g_pump,0,motor_send,motor_stop);
    static const char enable_file[]="GT6-G27-FFB-ENABLE.txt";
    char fn[2048];
    uint32_t n=GetModuleFileNameA((gt6_handle)base,fn,sizeof fn);
    if (n>0 && n<sizeof fn) {
        uint32_t at=0;
        for (uint32_t i=0;i<n;i++) if (fn[i]=='\\'||fn[i]=='/') at=i+1;
        if (at && at+sizeof(enable_file)<sizeof fn) {
            for (unsigned j=0;j<sizeof(enable_file);j++) fn[at+j]=enable_file[j];
            memcpy(g_ffb_marker_file,fn,at+sizeof(enable_file));
            uint32_t attributes=GetFileAttributesA(fn);
            g_ffb_requested=attributes!=0xffffffffu && !(attributes & 0x10u);
            int invert=0;
            if (g_ffb_requested && !marker_gain_percent(fn,&g_motor_gain_percent,&invert)) {
                g_ffb_requested=0;
                append_text(&report,"INVALID: FFB marker should be empty or contain -100..100; motor OFF\r\n");
            }
            if (g_ffb_requested && invert) g_pump.polarity=-1;
        }
    }
    const float native_gain=(float)g_motor_gain_percent/100.f;
    if (gt6_ffb_pump_configure_native(&g_pump,native_gain)!=0) {
        append_text(&report,"FAIL: invalid native FFB gain profile\r\n");
        save_report(base,&report);
#ifndef GT6_NATIVE_HLE_DLL
        gt6_usb_sync_shutdown(g_usb);
#endif
        if(g_joy)g_sdl.close(g_joy);
        return 0;
    }
    gt6_usb_sync_ffb_set_gain(g_usb,native_gain);
    gt6_usb_sync_ffb_set_watchdog(g_usb,0);
    (void)discover_g29();
    if (g_joy)
        append_text(&report,"PASS: G29 open; independent pedal calibration at rest\r\n");
    else
        append_text(&report,"WAIT: G29 not connected; hotplug scan continues every 500ms\r\n");
    if (g_pump.enabled) {
        append_text(&report,"FFB armed: native indefinite effect; gain=");
        append_dec(&report,g_motor_gain_percent);
        append_text(&report,"%; inverted=");append_dec(&report,g_pump.polarity<0);
        append_text(&report,"; no synthetic 500ms TTL; hardware STOP on guest stop/disconnect\r\n");
    } else {
        append_text(&report,"FFB motor OFF (marker missing or haptic unavailable)\r\n");
        if (g_ffb_requested && g_joy && g_sdl.error) {
            append_text(&report,"SDL haptic error: ");
            const char* error=g_sdl.error();
            append_text(&report,error ? error : "unknown");
            append_text(&report,"\r\n");
        }
    }
#ifndef GT6_NATIVE_HLE_DLL
    Sleep(500);
    if (!install_handlers(base)) {
        append_text(&report,"FAIL: syscall pointers changed; NO hook installed\r\n");
        save_report(base,&report);
        close_motor();gt6_usb_sync_shutdown(g_usb);if(g_joy)g_sdl.close(g_joy);
        return 0;
    }
#endif
    g_ready=1;
#ifdef GT6_NATIVE_HLE_DLL
    append_text(&report,"PASS: cellUsbd HLE imports installed through original ps3_hle_register_ctx; no LV2 hook\r\n");
#else
    append_text(&report,"PASS: native G27 handlers installed; no pad emulation\r\n");
#endif
    g_exit_registered=register_process_exit();
    append_text(&report,g_exit_registered ?
        "PASS: normal CRT exit cleanup registered\r\n" :
        "WARN: CRT exit cleanup registration unavailable\r\n");
    save_report(base,&report);
    uint32_t seconds=0;
    /* The DLL stays mapped for the process lifetime. Do not free the USB
     * bridge here: syscall threads can remain blocked on #540. */
    while (!__atomic_load_n(&g_exit_requested,__ATOMIC_ACQUIRE)) {
        for (int i=0;i<250 &&
             !__atomic_load_n(&g_exit_requested,__ATOMIC_ACQUIRE);i++) {
            poll_wheel();Sleep(4);
        }
        seconds++;
        /* Removing the marker while GT6 is running disarms the motor.
         * This is a convenience, not a substitute for unplugging power. */
        if (g_ffb_requested && g_ffb_marker_file[0]) {
            uint32_t attrs=GetFileAttributesA(g_ffb_marker_file);
            if (attrs==0xffffffffu || (attrs & 0x10u)) {
                (void)gt6_usb_sync_ffb_enable(g_usb,&g_pump,0);
                close_motor();
                g_ffb_requested=0;
            }
        }
        if (seconds<=15 || seconds%10==0) {
            report.used=0;
#ifdef GT6_NATIVE_HLE_DLL
            append_text(&report,"GT6 native G27 v0.7.8 cellUsbd HLE live counters\r\n");
#else
            append_text(&report,"GT6 native G27 v0.7.8 LV2 live counters\r\n");
#endif
            append_text(&report,"wheel=G29 046D:C24F | USB=virtual G27 046D:C29B\r\n");
            append_text(&report,"input_ready=");append_dec(&report,
                                      g_throttle_calibrated && g_brake_calibrated);
            append_text(&report," pedal_calibrated_mask=");
            append_hex(&report,(g_throttle_calibrated ? 1u:0u) |
                      (g_brake_calibrated ? 2u:0u) |
                      (g_clutch_calibrated ? 4u:0u),2);
            append_text(&report," clutch_available=");append_dec(&report,g_clutch_available);
            append_text(&report," g29_connected=");append_dec(&report,!!g_joy);
            append_text(&report," ffb_guest_ms=");append_hex(&report,
                    (uintptr_t)gt6_usb_sync_last_ffb_report_ms(g_usb),16);
            append_text(&report," exit_cleanup=");append_dec(&report,g_exit_registered);
            append_text(&report," motor_armed=");append_dec(&report,g_pump.enabled);
            append_text(&report," marker=");append_dec(&report,g_ffb_requested);
            append_text(&report," gain_percent=");append_dec(&report,g_motor_gain_percent);
            append_text(&report," inverted=");append_dec(&report,g_pump.polarity<0);
            append_text(&report," motor_faulted=");append_dec(&report,g_pump.faulted);
            append_text(&report," motor_sends=");append_dec(&report,g_motor_sends);
            append_text(&report," motor_errors=");append_dec(&report,g_motor_errors);
            append_text(&report," motor_stop_errors=");append_dec(&report,g_motor_stop_errors);
            append_text(&report," motor_level=");append_hex(&report,(uint32_t)g_motor_level,8);
            append_text(&report,"\r\n");
            uint32_t accepted=0,unsupported=0;
            uint8_t command=0,type=0,playing=0;
            gt6_usb_sync_ffb_status(g_usb,&accepted,&unsupported,&command,&type,&playing);
            append_text(&report,"ffb_accepted=");append_dec(&report,accepted);
            append_text(&report," ffb_unsupported=");append_dec(&report,unsupported);
            append_text(&report," last_cmd=");append_hex(&report,command,2);
            append_text(&report," last_type=");append_hex(&report,type,2);
            append_text(&report," playing_slots=");append_hex(&report,playing,2);
            append_text(&report,"\r\n");
#ifdef GT6_NATIVE_HLE_DLL
            append_text(&report,"HLE registration ready=");append_dec(&report,g_hle_ready);
            append_text(&report," registered=32 (16 USB + 16 pad/LDD); original LV2 syscall handlers unchanged\r\n");
            append_text(&report,"HLE ctx preexisting=");append_dec(&report,g_hle_preexisting);
            append_text(&report," descriptor_page=");append_hex(&report,__atomic_load_n(&g_hle_guest_descriptor_page,__ATOMIC_ACQUIRE),8);
            append_text(&report," callback_ok=");append_dec(&report,g_hle_guest_callback_ok);
            append_text(&report," callback_fail=");append_dec(&report,g_hle_guest_callback_failed);
            append_text(&report," done_ok=");append_dec(&report,g_hle_guest_done_ok);
            append_text(&report," done_fail=");append_dec(&report,g_hle_guest_done_failed);
            append_text(&report,"\r\n");
            Gt6HleLiveStatus status;
            gt6_usb_sync_hle_live_status(g_usb,&status);
            append_pad_ldd_report(&report);
            append_text(&report,"HLE initialized=");append_dec(&report,status.initialized);
            append_text(&report," late_init_recovered=");append_dec(&report,status.late_init_recovered);
            append_text(&report," wheel_range_deg=");append_dec(&report,status.wheel_range_deg);
            append_text(&report," ldds=");append_dec(&report,status.registered_ldds);
            append_text(&report," match_g27=");append_dec(&report,status.matched_g27);
            append_text(&report," bound_ops=");append_hex(&report,status.bound_ops_ea,8);
            append_text(&report," attached=");append_dec(&report,status.callback_attached);
            append_text(&report," callback_pending=");append_dec(&report,status.callback_pending);
            append_text(&report," callback_in_flight=");append_dec(&report,status.callback_in_flight);
            append_text(&report," callback_kind=");append_dec(&report,status.callback_kind);
            append_text(&report," last_callback_kind=");append_dec(&report,status.last_callback_kind);
            append_text(&report," last_callback_seen=");append_dec(&report,status.last_callback_seen);
            append_text(&report," last_callback_result=");append_hex(&report,
                                          (uint32_t)status.last_callback_result,8);
            append_text(&report," done_pending=");append_dec(&report,status.done_pending);
            append_text(&report,"\r\n");
            for (unsigned i=0;i<status.registered_ldds;i++) {
                const Gt6HleLdd *entry=&status.filters[i];
                append_text(&report,"LDD ops=");append_hex(&report,entry->ops_ea,8);
                append_text(&report," vid=");append_hex(&report,entry->vendor,4);
                append_text(&report," pid_min=");append_hex(&report,entry->product_min,4);
                append_text(&report," pid_max=");append_hex(&report,entry->product_max,4);
                append_text(&report,"\r\n");
            }
            static const char* hle_names[GT6_HLE_USB_OP_COUNT] = {
                "Init","End","List","Open","Close","Bulk","Control",
                "LddAdd","LddRemove","Interrupt","LddAdd2","Scan",
                "GetPrivate","SetPrivate","GetSpeed","GetLocation","SetThreadPriority2"
            };
            for (unsigned op=0;op<GT6_HLE_USB_OP_COUNT;op++)
                if (g_hle_calls[op]) {
                    append_text(&report,"HLE ");append_text(&report,hle_names[op]);
                    append_text(&report," calls=");append_dec(&report,g_hle_calls[op]);
                    for (unsigned a=0;a<4;a++) {
                        append_text(&report," arg");append_dec(&report,a+1);
                        append_text(&report,"=");append_hex(&report,__atomic_load_n(&g_hle_last_args[op][a],__ATOMIC_RELAXED),8);
                    }
                    append_text(&report," result=");append_hex(&report,__atomic_load_n(&g_hle_last_result[op],__ATOMIC_RELAXED),8);
                    append_text(&report,"\r\n");
                }
#else
            append_counts(&report);
#endif
            save_report(base,&report);
        }
    }
    detach_g29();
    gt6_usb_sync_shutdown(g_usb);
    append_text(&report,"shutdown_complete=1 motor_stop_errors=");
    append_dec(&report,g_motor_stop_errors);
    append_text(&report,"\r\n");
    save_report(base,&report);
    __atomic_store_n(&g_native_exited,1,__ATOMIC_RELEASE);
    return 0;
}
#ifdef GT6_NATIVE_HLE_DLL
#include "hle_native_bridge.c"
#endif
