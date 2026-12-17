/* SPDX-License-Identifier: MIT
 * GT6-only host binding for virtual G27 USB (no RPCS3 code).
 * Real motor torque is disabled unless separately confirmed by environment.
 */
#include "gt6_native_runtime.h"
#include "gt6_hle_registration.h"
#include "lv2_usb_sync.h"
#include "perf_metrics.h"
#include "lv2_syscall_table.h"
#include "ppu_memory.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#endif
#include <stdatomic.h>

extern uint32_t ppu_vm_size;

static Gt6UsbSync *s_usb;
static Gt6FfbPump s_pump;
static Gt6G29Motion s_motion;
static int s_attached;
static int s_trace_enabled;
static int s_clutch_diag;
static uint64_t s_last_log_ms;
static uint64_t s_last_guest_ffb_ms;
#ifdef GT6_NATIVE_G27_HLE_ABI_COMPLETE
/* Allocated through ps3recomp's tracked sys_memory allocator (patch 0081).
 * Never hardcode an EA or commit outside the memory manager. */
static uint32_t s_guest_descriptors_page;
extern uint32_t gt6_native_guest_alloc_descriptor_page(void);
static int native_usb_callback_worker_start(void);
/* cellPad's existing SDL/PadRig owner implements this entry point (0082).
 * The native worker calls it on a steady host clock, not from the renderer. */
extern void gt6_native_g27_host_tick(void);
extern void gt6_native_g27_host_shutdown(void);
static int native_input_worker_start(void);
#endif

static uint64_t host_now_ms(void)
{
#ifdef _WIN32
    return gt6_perf_ms_clock();
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
#endif
}

static int env_equals(const char *key, const char *value)
{
    const char *env = getenv(key);
    return env && strcmp(env, value) == 0;
}

static const char *env_either(const char *primary, const char *alias)
{
    const char *env = getenv(primary);
    if (env && *env) return env;
    env = getenv(alias);
    return (env && *env) ? env : NULL;
}

static int env_either_equals(const char *primary, const char *alias,
                             const char *value)
{
    return env_equals(primary, value) || env_equals(alias, value);
}

static int native_env_percent(const char *primary, const char *alias,
                              int default_pct)
{
    const char *raw = env_either(primary, alias);
    if (!raw || !*raw) return default_pct;
    char *end = NULL;
    const long percent = strtol(raw, &end, 10);
    if (end == raw || *end || percent < 0 || percent > 100) {
        fprintf(stderr, "[gt6-native-usb] invalid %s/%s; using %d%%\n",
                primary, alias, default_pct);
        return default_pct;
    }
    return (int)percent;
}

/* The motor stays OFF unless GT6_NATIVE_G27_TORQUE=EXPERIMENTAL (or
 * GT6_NATIVE_WHEEL_TORQUE=EXPERIMENTAL). This is a configurable gain,
 * not a hard clamp on native game physics. */
static float native_motor_gain(void)
{
    return (float)native_env_percent("GT6_NATIVE_G27_GAIN",
                                     "GT6_NATIVE_WHEEL_GAIN", 30) / 100.f;
}

int gt6_native_g27_enabled(void)
{
    return s_usb != NULL &&
           env_either_equals("GT6_NATIVE_G27", "GT6_NATIVE_WHEEL", "1");
}

int gt6_native_g27_torque_requested(void)
{
    return gt6_native_g27_enabled() &&
           env_either_equals("GT6_NATIVE_G27_TORQUE",
                             "GT6_NATIVE_WHEEL_TORQUE", "EXPERIMENTAL");
}

#ifdef _WIN32
typedef struct {
    uintptr_t base;
    uintptr_t end;
    int writable;
} GuestPageCacheEntry;

/* 4-entry 4 KB committed-page cache; guest_access() runs under s_usb->mutex,
 * while invalidations from detach/shutdown bump the atomic generation. */
static GuestPageCacheEntry s_guest_page_cache[4];
static unsigned s_guest_page_next;
static uint8_t *s_guest_page_vm_base;
static unsigned s_guest_page_seen_gen;
static atomic_uint s_guest_page_gen;

static void guest_page_cache_invalidate(void)
{
    atomic_fetch_add_explicit(&s_guest_page_gen, 1u, memory_order_release);
}
#endif

/* The runtime reserves a broad guest virtual space; checking only its size
 * does NOT establish that each page is committed and accessible. */
static int guest_access(uint32_t ea, size_t count, int for_write)
{
    if (!count) return 1;
    if (!vm_base || ea < 0x10000u || (uint64_t)ea + count > UINT32_MAX ||
        (ppu_vm_size && (uint64_t)ea + count > ppu_vm_size)) return 0;
#ifdef _WIN32
    const unsigned cur_gen =
        atomic_load_explicit(&s_guest_page_gen, memory_order_acquire);
    if (s_guest_page_vm_base != vm_base || s_guest_page_seen_gen != cur_gen) {
        memset(s_guest_page_cache, 0, sizeof s_guest_page_cache);
        s_guest_page_next = 0;
        s_guest_page_vm_base = vm_base;
        s_guest_page_seen_gen = cur_gen;
    }
    const uintptr_t end = (uintptr_t)(vm_base + ea) + count;
    uintptr_t cursor = (uintptr_t)(vm_base + ea);
    if (end <= cursor) return 0;
    while (cursor < end) {
        int hit = 0;
        for (unsigned i = 0; i < 4u; ++i) {
            const GuestPageCacheEntry *e = &s_guest_page_cache[i];
            if (cursor >= e->base && cursor < e->end &&
                (!for_write || e->writable)) {
                cursor = e->end;
                hit = 1;
                break;
            }
        }
        if (hit) continue;
        MEMORY_BASIC_INFORMATION mem;
        if (!VirtualQuery((const void*)cursor, &mem, sizeof mem) ||
            mem.State != MEM_COMMIT || (mem.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return 0;
        const DWORD access = mem.Protect & 0xffu;
        const int writable = access == PAGE_READWRITE || access == PAGE_WRITECOPY ||
                             access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
        const int readable = writable || access == PAGE_READONLY || access == PAGE_EXECUTE_READ;
        if ((for_write && !writable) || (!for_write && !readable)) return 0;
        const uintptr_t region_base = (uintptr_t)mem.BaseAddress;
        const uintptr_t next = region_base + mem.RegionSize;
        if (next <= cursor) return 0;
        const uintptr_t page_base = cursor & ~(uintptr_t)0xFFFu;
        const uintptr_t page_end = page_base + (uintptr_t)0x1000u;
        const uintptr_t cache_base = region_base > page_base ? region_base : page_base;
        const uintptr_t cache_end = next < page_end ? next : page_end;
        if (cache_end > cache_base) {
            unsigned slot = s_guest_page_next & 3u;
            int found = 0;
            for (unsigned i = 0; i < 4u; ++i) {
                if (s_guest_page_cache[i].base == cache_base &&
                    s_guest_page_cache[i].end == cache_end) {
                    slot = i;
                    found = 1;
                    break;
                }
            }
            if (!found) s_guest_page_next = (s_guest_page_next + 1u) & 3u;
            s_guest_page_cache[slot].base = cache_base;
            s_guest_page_cache[slot].end = cache_end;
            s_guest_page_cache[slot].writable = writable;
        }
        cursor = next;
    }
    return 1;
#else
    (void)for_write;
    /* This adapter is for a Windows GT6 build. No unverified POSIX guest
     * memory mapping may silently pass as accessible. */
    return 0;
#endif
}

static int guest_read(void *ctx, uint32_t ea, void *dst, size_t count)
{
    (void)ctx;
    if (!guest_access(ea, count, 0)) return -1;
    if (count) memcpy(dst, vm_base + ea, count);
    return 0;
}

/* Optional comparison of the delivered report against a caller-supplied
 * current vehicle part. No guessed address or modification of guest input.
 * Restrict reads to the existing guest adapter's checked ranges. */
static uint32_t clutch_be32(const uint8_t* b)
{
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
}
static void clutch_sample(const uint8_t* b)
{
    static _Atomic uint32_t last, serial;
    const uint32_t key = 0x1000000u | b[2] | ((uint32_t)b[10] << 8) | ((uint32_t)(b[7] >> 5) << 16);
    const uint32_t n = atomic_fetch_add_explicit(&serial, 1u, memory_order_relaxed);
    if (atomic_exchange_explicit(&last, key, memory_order_relaxed) == key && n % 512u) return;
    fprintf(stderr, "[gt6-native-usb] wire11 #%u b1=%02X b2=%02X b7=%02X x=%02X y=%02X b10=%02X\n",
            n, (unsigned)b[1], (unsigned)b[2], (unsigned)b[7], (unsigned)b[8], (unsigned)b[9], (unsigned)b[10]);
    const char* addr = getenv("GT6_CLUTCH_PART_EA");
    if (!addr || !*addr) return;
    char* end = NULL;
    const unsigned long long part = strtoull(addr, &end, 16);
    uint8_t pair[8], verify[8], bits[4], mode;
    if (!*end && !(part & 3u) && part >= 0x10000u && part <= UINT32_MAX - 0x14u &&
        !guest_read(NULL, (uint32_t)part + 12u, pair, sizeof pair)) {
        const uint32_t state = clutch_be32(pair), prm = clutch_be32(pair + 4);
        if (state >= 0x10000u && prm >= 0x10000u && !((state | prm) & 3u) &&
            state <= UINT32_MAX - 0x820u && prm <= UINT32_MAX - 0x2c2u &&
            !guest_read(NULL, prm + 0x2c1u, &mode, 1) &&
            !guest_read(NULL, state + 0x81cu, bits, sizeof bits) &&
            !guest_read(NULL, (uint32_t)part + 12u, verify, sizeof verify) && !memcmp(pair, verify, sizeof pair)) {
            fprintf(stderr, "[gt6-native-usb] drive #%u mode=%u gate=%u clutch_bits=%08X\n",
                    n, (unsigned)mode, (unsigned)(mode == 1 || mode == 2), (unsigned)clutch_be32(bits));
            return;
        }
    }
    fprintf(stderr, "[gt6-native-usb] drive #%u unavailable\n", n);
}

static int guest_write(void *ctx, uint32_t ea, const void *src, size_t count)
{
    (void)ctx;
    if (!guest_access(ea, count, 1)) return -1;
    if (count) vm_memcpy_to(ea, src, count); /* guest/SPU coherence */
    if (s_clutch_diag && count == GT6_G27_INPUT_LEN) clutch_sample((const uint8_t*)src);
    return 0;
}

#ifdef GT6_NATIVE_G27_HLE_ABI_COMPLETE
/* Use the same late-Init recovery as the tested 0.7.8 HLE DLL. GT6 can
 * RegisterExtraLdd before ever calling Init; both paths must allocate the
 * stable guest descriptors and start the PPU callback worker atomically
 * with session setup. This function runs under Gt6UsbSync's mutex. */
static uint32_t prepare_guest_usb_session(void *unused)
{
    (void)unused;
    if (!s_guest_descriptors_page)
        s_guest_descriptors_page = gt6_native_guest_alloc_descriptor_page();
    if (!s_guest_descriptors_page || !native_usb_callback_worker_start())
        return 0;
    return s_guest_descriptors_page;
}
#endif

static int64_t native_dispatch(ppu_context *ctx, uint32_t number)
{
    if (!s_usb) return (int64_t)(int32_t)0x80010002u;
    const Gt6UsbAbiResult result = gt6_usb_sync_call(s_usb, number,
        ctx->gpr, host_now_ms(), 1 /* #540 waits on real event */);
    uint32_t guest_status = 0x80010002u;
    if (!gt6_usb_abi_guest_result(result, &guest_status)) {
        fprintf(stderr, "[gt6-native-usb] unhandled/invalid syscall %u result=%d wait=%u\n",
                number, result.value, (unsigned)result.must_wait);
    }
    if (s_trace_enabled &&
        (number != 540 || result.value < 0)) {
        static unsigned trace_count;
        if (trace_count++ < 500) {
            fprintf(stderr, "[gt6-native-usb] #%u r3=%08X result=%08X\n",
                    number, (unsigned)ctx->gpr[3], guest_status);
        }
    }
    return (int64_t)(int32_t)guest_status;
}

int32_t gt6_native_g27_hle_dispatch(Gt6HleUsbOp op, const uint64_t args[8])
{
#ifndef GT6_NATIVE_G27_HLE_ABI_COMPLETE
    /* The upstream cellUsbd stubs have wrong guest ABI prototypes and omit
     * the game's import NIDs for InterruptTransfer, ScanStaticDescriptor and
     * RegisterExtraLdd. A partial bridge must NEVER silently claim success. */
    (void)op;
    (void)args;
    return (int32_t)0x80110001u;
#else
    if (!s_usb || !gt6_native_g27_enabled() || !args)
        return (int32_t)0x80110001u; /* cellUsbd not initialized */
    const int32_t result = gt6_usb_sync_hle_call_prepared(s_usb, op, args,
                              host_now_ms(), prepare_guest_usb_session, NULL);
    if (s_trace_enabled) {
        static unsigned counts[GT6_HLE_USB_OP_COUNT];
        if ((unsigned)op < sizeof counts / sizeof counts[0] &&
            counts[op]++ < 32)
            fprintf(stderr, "[gt6-native-usb/hle] op=%u arg0=%08X arg1=%08X "
                            "arg2=%08X result=%08X\n",
                    (unsigned)op, (unsigned)args[0], (unsigned)args[1],
                    (unsigned)args[2], (unsigned)result);
    }
    return result;
#endif
}

#ifdef GT6_NATIVE_G27_HLE_ABI_COMPLETE
/* Guest USB transfers and joystick input are independent jobs. A render
 * stall or a guest callback waiting on the RSX must not freeze G29 axes.
 * Keep SDL ownership in the existing pad backend, guarded by pad_lock_try(). */
#ifdef GT6_PERF
/* Diagnostic builds only: drain the existing lock-free counters from the
 * input worker after each host poll, never from inside the pad/USB locks.
 * Histogram buckets are ordered <=100, 500, 1000, 2000, 4000, 8000,
 * 16000, 32000 and >32000 us. Quantiles are upper bucket bounds. */
static unsigned perf_percentile_bucket(const Gt6PerfSnapshot *s, unsigned pct)
{
    const uint64_t target=(s->count*pct+99u)/100u;
    uint64_t sum=0;
    for (unsigned i=0;i<9;++i) {
        sum+=s->histogram[i];
        if (sum>=target) return i;
    }
    return 8;
}

static void native_perf_report_if_due(void)
{
    static int enabled=-1;
    static uint64_t last_ms;
    if (enabled<0) enabled=env_either_equals("GT6_NATIVE_G27_PERF",
                                             "GT6_NATIVE_WHEEL_PERF","1");
    if (!enabled) return;
    const uint64_t now_ms=host_now_ms();
    if (!last_ms) { last_ms=now_ms; return; }
    if (now_ms-last_ms<10000u) return;
    last_ms=now_ms;
    static const Gt6PerfMetric selected[]={
        GT6_PERF_SDL_UPDATE, GT6_PERF_SDL_GETTERS,
        GT6_PERF_WHEEL_SAMPLE, GT6_PERF_HOST_LOCK_SKIP,
        GT6_PERF_PAD_LOCK_WAIT, GT6_PERF_PAD_SERVICE,
        GT6_PERF_USB_HLE_SERVICE, GT6_PERF_USB_DONE_IN,
        GT6_PERF_FFB_TICK, GT6_PERF_MOTOR_SEND
    };
    fprintf(stderr,"[gt6-native-perf] window=10s (approx histogram quantiles)\n");
    for (unsigned i=0;i<sizeof selected/sizeof selected[0];++i) {
        Gt6PerfSnapshot s={0};
        gt6_perf_take(selected[i],&s);
        if (!s.count) continue;
        fprintf(stderr,"[gt6-native-perf] %s n=%llu avg_us=%llu max_us=%llu "
                       "over1ms=%llu over8ms=%llu p95bin=%u p99bin=%u\n",
                gt6_perf_name(selected[i]),
                (unsigned long long)s.count,
                (unsigned long long)(s.sum_us/s.count),
                (unsigned long long)s.max_us,
                (unsigned long long)s.over_1ms,
                (unsigned long long)s.over_8ms,
                perf_percentile_bucket(&s,95),
                perf_percentile_bucket(&s,99));
    }
}
#endif
static atomic_int s_input_worker_stop;
#ifdef _WIN32
static HANDLE s_input_worker_handle;
static DWORD s_input_worker_id;
static DWORD WINAPI native_input_worker_entry(LPVOID unused)
#else
static pthread_t s_input_worker_thread;
static int s_input_worker_started;
static void *native_input_worker_entry(void *unused)
#endif
{
    (void)unused;
    while (!atomic_load_explicit(&s_input_worker_stop, memory_order_acquire)) {
        gt6_native_g27_host_tick();
#ifdef GT6_PERF
        native_perf_report_if_due();
#endif
#ifdef _WIN32
        Sleep(4);
#else
        struct timespec interval = {0, 4000000L};
        (void)nanosleep(&interval, NULL);
#endif
    }
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

static void native_input_worker_shutdown(void)
{
    atomic_store_explicit(&s_input_worker_stop, 1, memory_order_release);
#ifdef _WIN32
    if (!s_input_worker_handle) return;
    /* A timed-out driver poll could still own pad_lock. Never block process
     * exit indefinitely while trying to close its joystick; only disarm when
     * the worker is known to have stopped. */
    const DWORD wait_result = GetCurrentThreadId() == s_input_worker_id ?
        WAIT_FAILED : WaitForSingleObject(s_input_worker_handle, 2000);
    if (wait_result == WAIT_OBJECT_0) gt6_native_g27_host_shutdown();
    else fprintf(stderr, "[gt6-native-usb] wheel worker not joined at exit; "
                         "explicit FFB STOP unavailable (wait=%lu)\n",
                 (unsigned long)wait_result);
    CloseHandle(s_input_worker_handle);
    s_input_worker_handle = NULL;
#else
    if (!s_input_worker_started) return;
    if (!pthread_equal(pthread_self(), s_input_worker_thread)) {
        (void)pthread_join(s_input_worker_thread, NULL);
        gt6_native_g27_host_shutdown();
    }
    s_input_worker_started = 0;
#endif
}

static int native_input_worker_start(void)
{
    static int exit_hook_registered;
#ifdef _WIN32
    if (s_input_worker_handle) return 1;
#else
    if (s_input_worker_started) return 1;
#endif
    atomic_store_explicit(&s_input_worker_stop, 0, memory_order_release);
#ifdef _WIN32
    s_input_worker_handle = CreateThread(NULL, 0, native_input_worker_entry,
                                         NULL, 0, &s_input_worker_id);
    if (!s_input_worker_handle) return 0;
#else
    if (pthread_create(&s_input_worker_thread, NULL,
                       native_input_worker_entry, NULL) != 0) return 0;
    s_input_worker_started = 1;
#endif
    if (!exit_hook_registered) {
        if (atexit(native_input_worker_shutdown) != 0) {
            native_input_worker_shutdown();
            return 0;
        }
        exit_hook_registered = 1;
    }
    fprintf(stderr, "[gt6-native-usb] independent 4-ms SDL wheel sampler started\n");
    return 1;
}

/* Exported by the GT6-only, verified pinned-source patch 0080. Unlike raw
 * ppu_guest_call(), this returns 0 if OPD was invalid or not registered. */
extern int gt6_ppu_guest_call_checked(uint32_t opd, const uint64_t args[8],
                                      uint64_t *result_r3);

static int native_invoke_usb_guest(void *opaque, uint32_t opd,
                                   uint32_t device_id, int32_t *guest_result)
{
    (void)opaque;
    if (!guest_result) return 0;
    const uint64_t args[8] = { device_id, 0, 0, 0, 0, 0, 0, 0 };
    uint64_t r3 = 0;
    if (!gt6_ppu_guest_call_checked(opd, args, &r3)) {
        fprintf(stderr, "[gt6-native-usb] LDD PPU callback rejected: "
                        "unregistered/unreadable OPD=%08X\n", opd);
        return 0;
    }
    *guest_result = (int32_t)(uint32_t)r3;
    if (s_trace_enabled) {
        static unsigned log_n;
        if (log_n++ < 32)
            fprintf(stderr, "[gt6-native-usb] LDD callback OPD=%08X "
                            "device=%08X guest_r3=%08X\n",
                    opd, device_id, (uint32_t)r3);
    }
    return 1;
}

unsigned gt6_native_g27_hle_pump_ppu_callbacks(unsigned max_jobs)
{
    if (!s_usb || !gt6_native_g27_enabled()) return 0;
    /* Invoked by the dedicated USB worker. The pinned PPU runtime supports
     * guest callbacks on independent host threads, allocating their own
     * guest callback stack and scratch PPU context. No SDL thread is used. */
    return gt6_usb_sync_hle_pump_callbacks(s_usb, native_invoke_usb_guest,
                                            NULL, max_jobs);
}

static int native_invoke_usb_done(void *opaque, uint32_t opd,
                                   int32_t result, int32_t count,
                                   uint32_t guest_arg)
{
    (void)opaque;
    const uint64_t args[8] = { (uint32_t)result, (uint32_t)count,
                               guest_arg, 0, 0, 0, 0, 0 };
    uint64_t ignored_r3 = 0;
    /* The PPU callback is void(result,count,arg); r3 is intentionally ignored.
     * An unregistered OPD does not count as a delivered completion. */
    const int invoked = gt6_ppu_guest_call_checked(opd, args, &ignored_r3);
    if (!invoked)
        fprintf(stderr, "[gt6-native-usb] USB DoneCallback rejected: "
                        "unregistered/unreadable OPD=%08X\n", opd);
    else if (s_trace_enabled) {
        static unsigned log_n;
        if (log_n++ < 32)
            fprintf(stderr, "[gt6-native-usb] DoneCallback OPD=%08X "
                            "result=%08X bytes=%d arg=%08X\n",
                    opd, (uint32_t)result, count, guest_arg);
    }
    return invoked;
}

unsigned gt6_native_g27_hle_pump_ppu_done(unsigned max_jobs)
{
    if (!s_usb || !gt6_native_g27_enabled()) return 0;
    /* Transfer completion callbacks run asynchronously on the same dedicated
     * host USB worker, never inside the submitting HLE function or SDL poll. */
    return gt6_usb_sync_hle_pump_done(s_usb, native_invoke_usb_done,
                                       NULL, max_jobs);
}

/* The native port already invokes recompiled guest callbacks from independent
 * host threads (ppu_loader.cpp, ppu_cb_stack_sp and guest_call). Reuse that
 * facility; never borrow the SDL polling thread or hold the USB bus mutex
 * while executing guest instructions. */
#ifdef _WIN32
static HANDLE s_usb_worker_handle;
static DWORD s_usb_worker_id;
static DWORD WINAPI native_usb_worker_entry(LPVOID unused)
#else
static pthread_t s_usb_worker_thread;
static int s_usb_worker_started;
static void *native_usb_worker_entry(void *unused)
#endif
{
    (void)unused;
    while (gt6_usb_sync_hle_wait_work(s_usb)) {
        /* Each pump has a finite budget. A new iteration waits if no jobs
         * remain; incoming LDD registrations, transfers and USB hotplug wake
         * the condition variable without timed polling. */
        (void)gt6_native_g27_hle_pump_ppu_callbacks(4);
        (void)gt6_native_g27_hle_pump_ppu_done(GT6_HLE_DONE_CAPACITY);
    }
#ifdef _WIN32
    return 0;
#else
    return NULL;
#endif
}

static void native_usb_worker_shutdown(void)
{
#ifdef _WIN32
    if (!s_usb_worker_handle) return;
#else
    if (!s_usb_worker_started) return;
#endif
    if (s_usb) gt6_usb_sync_shutdown(s_usb);
#ifdef _WIN32
    guest_page_cache_invalidate();
    if (GetCurrentThreadId() != s_usb_worker_id)
        (void)WaitForSingleObject(s_usb_worker_handle, 2000);
    CloseHandle(s_usb_worker_handle);
    s_usb_worker_handle = NULL;
#else
    if (!pthread_equal(pthread_self(), s_usb_worker_thread))
        (void)pthread_join(s_usb_worker_thread, NULL);
    s_usb_worker_started = 0;
#endif
}

static int native_usb_callback_worker_start(void)
{
    static int exit_hook_registered;
#ifdef _WIN32
    if (s_usb_worker_handle) return 1;
    s_usb_worker_handle = CreateThread(NULL, 0, native_usb_worker_entry,
                                       NULL, 0, &s_usb_worker_id);
    if (!s_usb_worker_handle) return 0;
#else
    if (s_usb_worker_started) return 1;
    if (pthread_create(&s_usb_worker_thread, NULL,
                       native_usb_worker_entry, NULL) != 0) return 0;
    s_usb_worker_started = 1;
#endif
    if (!exit_hook_registered) {
        if (atexit(native_usb_worker_shutdown) != 0) {
            native_usb_worker_shutdown();
            return 0;
        }
        exit_hook_registered = 1;
    }
    fprintf(stderr, "[gt6-native-usb] asynchronous PPU USB callback worker started; "
                    "SDL motor still gated separately\n");
    return 1;
}
#endif

#define USB_HANDLER(n) static int64_t native_##n(ppu_context *ctx) { return native_dispatch(ctx, n); }
USB_HANDLER(530)
USB_HANDLER(531)
USB_HANDLER(532)
USB_HANDLER(533)
USB_HANDLER(534)
USB_HANDLER(537)
USB_HANDLER(538)
USB_HANDLER(539)
USB_HANDLER(540)
USB_HANDLER(543)
USB_HANDLER(545)
USB_HANDLER(559)
#undef USB_HANDLER

void gt6_native_g27_register_syscalls(lv2_syscall_table *tbl)
{
    if (!tbl || !env_either_equals("GT6_NATIVE_G27", "GT6_NATIVE_WHEEL", "1")) return;
    s_clutch_diag = env_equals("GT6_CLUTCH_DIAG", "1");
    s_trace_enabled = env_either_equals("GT6_NATIVE_G27_TRACE",
                                        "GT6_NATIVE_WHEEL_TRACE", "1");
#ifndef GT6_NATIVE_G27_HLE_ABI_COMPLETE
    /* Do not consume the G29 as a pad-bypassed 'native wheel' in a binary
     * that cannot announce it through the game's real cellUsbd imports. */
    fprintf(stderr, "[gt6-native-usb] GT6_NATIVE_G27 requested, but native "
                    "cellUsbd HLE was not built; leaving original input "
                    "and USB handlers unchanged\n");
    return;
#else
    if (!s_usb) {
        gt6_perf_init();
        s_usb = gt6_usb_sync_create_with_guest_io(UINT32_MAX, NULL, guest_read, guest_write);
    }
    if (!s_usb) {
        fprintf(stderr, "[gt6-native-usb] bridge init FAILED; existing handlers left intact\n");
        return;
    }
    if (!native_input_worker_start()) {
        fprintf(stderr, "[gt6-native-usb] input sampler start FAILED; native USB not registered\n");
        gt6_usb_sync_destroy(s_usb);
        s_usb = NULL;
        return;
    }
#define REG(n) lv2_syscall_register(tbl, n, native_##n)
    REG(530); REG(531); REG(532); REG(533); REG(534);
    REG(537); REG(538); REG(539); REG(540);
    REG(543); REG(545); REG(559);
#undef REG
    /* Only registers when the entire HLE ABI is explicitly compiled in.
     * Normal builds remain untouched: no unsafe partial cellUsbd handlers. */
    gt6_hle_register_handlers();
    fprintf(stderr, "[gt6-native-usb] virtual G27 LV2 active (046d:c29b); motor torque %s\n",
            gt6_native_g27_torque_requested() ? "opt-in requested" : "DISABLED");
#endif
}

void gt6_native_g27_attach_ex(void *motor_ctx, Gt6FfbPumpSend send,
                              Gt6FfbPumpStop stop, const char *wheel_name,
                              int force_invert)
{
    if (!gt6_native_g27_enabled() || s_attached) return;
    const char *name = (wheel_name && *wheel_name) ? wheel_name : "steering wheel";
    s_clutch_diag = env_equals("GT6_CLUTCH_DIAG", "1");
    s_trace_enabled = env_either_equals("GT6_NATIVE_G27_TRACE",
                                        "GT6_NATIVE_WHEEL_TRACE", "1");
    gt6_g29_motion_init(&s_motion);
    gt6_ffb_pump_init(&s_pump, motor_ctx, send, stop);
    const float gain = native_motor_gain();
    const int damper_pct = native_env_percent("GT6_NATIVE_WHEEL_DAMPER",
                                              "GT6_NATIVE_G27_DAMPER", 15);
    const int smooth_pct = native_env_percent("GT6_NATIVE_WHEEL_SMOOTH",
                                              "GT6_NATIVE_G27_SMOOTH", 15);
    gt6_usb_sync_ffb_set_gain(s_usb, gain);
    gt6_usb_sync_ffb_set_watchdog(s_usb, 0);
    (void)gt6_ffb_pump_configure_native(&s_pump, gain);
    s_pump.extra_damper = (float)damper_pct / 100.f;
    s_pump.smooth_tau_ms = (float)smooth_pct * 0.25f;
    s_pump.polarity = gt6_ffb_resolve_di_polarity(
        env_either("GT6_NATIVE_WHEEL_INVERT", "GT6_NATIVE_G27_INVERT"),
        force_invert);
    (void)gt6_usb_sync_connect_motor(s_usb, &s_pump,
                                     gt6_native_g27_torque_requested() && send && stop);
    s_attached = 1;
    fprintf(stderr,
            "[gt6-native-usb] physical wheel (%s) attached; pad mapping bypassed; "
            "FFB %s; gain=%d%%; invert=%d; damper=%d%%; smooth=%d%%\n",
            name,
            s_pump.enabled ? "ARMED (guest reports only)" : "MUTED",
            (int)(gain * 100.f + .5f),
            s_pump.polarity > 0 ? 1 : 0,
            damper_pct,
            smooth_pct);
}

void gt6_native_g27_attach(void *motor_ctx, Gt6FfbPumpSend send,
                           Gt6FfbPumpStop stop)
{
    gt6_native_g27_attach_ex(motor_ctx, send, stop, "Logitech G29/G923", 0);
}

static void native_poll_finish(const Gt6G27Input *g27, uint64_t now_ms)
{
    if (s_trace_enabled) {
        const uint64_t report = gt6_usb_sync_last_ffb_report_ms(s_usb);
        if (report && report != s_last_guest_ffb_ms) {
            static unsigned reports;
            if (reports++ < 32 || (reports % 128u) == 0)
                fprintf(stderr, "[gt6-native-usb] FFB FROM GUEST #%u at %llu ms; motor %s\n",
                        reports, (unsigned long long)report,
                        s_pump.enabled ? "armed" : "muted");
            s_last_guest_ffb_ms = report;
        }
    }
    if (s_pump.enabled) {
        GT6_PERF_BEGIN(ffb_begin);
        const int status = gt6_usb_sync_ffb_tick(s_usb, &s_pump,
                          s_motion.position, s_motion.vel_smooth, now_ms);
        GT6_PERF_END(GT6_PERF_FFB_TICK,ffb_begin);
        if (status == GT6_PUMP_FAULT) {
            fprintf(stderr, "[gt6-native-usb] motor output FAULT: latched OFF\n");
        }
    }
    if (s_trace_enabled &&
        (!s_last_log_ms || now_ms - s_last_log_ms >= 3000)) {
        fprintf(stderr, "[gt6-native-usb] input steer=%u throttle=%u brake=%u clutch=%u"
                        " gear=%u rev=%u sx=%02X sy=%02X buttons=%08X\n",
                (unsigned)g27->steering, (unsigned)g27->throttle,
                (unsigned)g27->brake, (unsigned)g27->clutch,
                (unsigned)g27->gear, (unsigned)g27->reverse,
                (unsigned)g27->shifter_x, (unsigned)g27->shifter_y, (unsigned)g27->buttons);
        s_last_log_ms = now_ms;
    }
}

void gt6_native_g27_poll(const Gt6G29RawInput *raw, uint64_t now_ms)
{
    if (!s_attached || !raw || !s_usb) return;
    Gt6G27Input g27;
    gt6_g29_to_g27(raw, &g27);
    gt6_usb_sync_set_input(s_usb, &g27);
    gt6_g29_motion_update(&s_motion, raw->steer, now_ms);
    native_poll_finish(&g27, now_ms);
}

void gt6_native_g27_poll_generic(const Gt6GenericWheelInput *in, uint64_t now_ms)
{
    if (!s_attached || !in || !s_usb) return;
    Gt6G27Input g27;
    gt6_generic_wheel_to_g27(in, &g27);
    gt6_usb_sync_set_input(s_usb, &g27);
    gt6_g29_motion_update_norm(&s_motion, in->steer, now_ms);
    native_poll_finish(&g27, now_ms);
}

void gt6_native_g27_detach(void)
{
    if (!s_attached || !s_usb) return;
    (void)gt6_usb_sync_ffb_enable(s_usb, &s_pump, 0);
    gt6_usb_sync_set_connected(s_usb, 0);
#ifdef _WIN32
    guest_page_cache_invalidate();
#endif
    s_attached = 0;
    s_last_guest_ffb_ms = 0;
    gt6_g29_motion_init(&s_motion);
    fprintf(stderr, "[gt6-native-usb] wheel detached: motor STOP + USB detach\n");
}
