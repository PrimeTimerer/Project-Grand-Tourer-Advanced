/* SPDX-License-Identifier: MIT */
#include "perf_metrics.h"
#if defined(GT6_PERF) || defined(GT6_USB_QPC_CLOCK)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static uint64_t frequency;
static uint64_t clock_base_qpc, clock_base_ms;
static uint64_t last_clock_ms;
#ifdef GT6_PERF
static Gt6PerfSnapshot metrics[GT6_PERF_METRIC_COUNT];

static const char *const metric_names[] = {
    "SDL_JoystickUpdate", "wheel_poll_gap", "wheel_sample_total", "SDL_getters",
    "guest_VirtualQuery", "usb_callback_validation", "usb_callback_lookup", "usb_guest_ppu_call",
    "usb_ldd_callback", "usb_done_in", "usb_done_out", "usb_done_control",
    "usb_out_decode", "usb_control_service", "usb_in_gap",
    "usb_in_changed", "usb_in_unchanged", "usb_lock_wait", "usb_hle_service",
    "usb_hle_lock_hold", "usb_condition_wait", "usb_worker_batch",
    "pad_lock_wait", "pad_service_call", "pad_original_call",
    "pad_get_data", "pad_ldd_insert", "pad_info", "ffb_tick",
    "motor_send", "report_io", "host_lock_skip"
};
_Static_assert(sizeof metric_names / sizeof metric_names[0] == GT6_PERF_METRIC_COUNT,
               "metric names mismatch");
#endif

void gt6_perf_init(void)
{
    LARGE_INTEGER f={0}, start={0};
    clock_base_ms=GetTickCount64();
    last_clock_ms=clock_base_ms;
    if (QueryPerformanceFrequency(&f) && f.QuadPart>0 &&
        QueryPerformanceCounter(&start) && start.QuadPart>0) {
        clock_base_qpc=(uint64_t)start.QuadPart;
        __atomic_store_n(&frequency,(uint64_t)f.QuadPart,__ATOMIC_RELEASE);
    }
}

uint64_t gt6_perf_frequency(void)
{
    return __atomic_load_n(&frequency, __ATOMIC_ACQUIRE);
}

uint64_t gt6_perf_stamp(void)
{
    LARGE_INTEGER ticks={0};
    if (gt6_perf_frequency() && QueryPerformanceCounter(&ticks) && ticks.QuadPart>0)
        return (uint64_t)ticks.QuadPart;
    return 0;
}

uint64_t gt6_perf_us(uint64_t ticks)
{
    const uint64_t f=gt6_perf_frequency();
    return f ? (ticks/f)*1000000u + ((ticks%f)*1000000u)/f : 0;
}

/* One shared time domain for all experimental USB/FFB millisecond clocks.
 * QPC frequency is fixed at boot. Initialisation happens before HLE hooks.
 * Windows guarantees QPC availability on supported GT6 systems. */
uint64_t gt6_perf_ms_clock(void)
{
    const uint64_t ticks=gt6_perf_stamp();
    const uint64_t candidate=ticks && ticks>=clock_base_qpc ?
        clock_base_ms+gt6_perf_us(ticks-clock_base_qpc)/1000u : GetTickCount64();
    uint64_t previous=__atomic_load_n(&last_clock_ms,__ATOMIC_RELAXED);
    while (candidate>previous &&
           !__atomic_compare_exchange_n(&last_clock_ms,&previous,candidate,1,
                                       __ATOMIC_RELAXED,__ATOMIC_RELAXED)) {}
    return candidate>previous ? candidate : previous;
}

#ifdef GT6_PERF
static void record_us(Gt6PerfMetric metric, uint64_t us,uint64_t end_qpc)
{
    Gt6PerfSnapshot *m=&metrics[metric];
    __atomic_fetch_add(&m->count,1,__ATOMIC_RELAXED);
    __atomic_fetch_add(&m->sum_us,us,__ATOMIC_RELAXED);
    uint64_t top=__atomic_load_n(&m->max_us,__ATOMIC_RELAXED);
    while (top<us && !__atomic_compare_exchange_n(&m->max_us,&top,us,1,
                                               __ATOMIC_RELAXED,__ATOMIC_RELAXED)) {}
    if (us>1000) {
        __atomic_fetch_add(&m->over_1ms,1,__ATOMIC_RELAXED);
        __atomic_store_n(&m->last_over_1ms_qpc,end_qpc,__ATOMIC_RELAXED);
    }
    if (us>8000) {
        __atomic_fetch_add(&m->over_8ms,1,__ATOMIC_RELAXED);
        __atomic_store_n(&m->last_over_8ms_qpc,end_qpc,__ATOMIC_RELAXED);
    }
    const uint32_t bounds[]={100,500,1000,2000,4000,8000,16000,32000};
    unsigned bucket=0;
    while (bucket<8 && us>bounds[bucket]) ++bucket;
    __atomic_fetch_add(&m->histogram[bucket],1,__ATOMIC_RELAXED);
}

void gt6_perf_record(Gt6PerfMetric metric, uint64_t begin, uint64_t end)
{
    if (begin && end>=begin) record_us(metric,gt6_perf_us(end-begin),end);
}

void gt6_perf_event(Gt6PerfMetric metric)
{
    if (gt6_perf_frequency()) record_us(metric,0,0);
}

void gt6_perf_take(Gt6PerfMetric metric, Gt6PerfSnapshot *out)
{
    Gt6PerfSnapshot *m=&metrics[metric];
    /* Independent exchanges mean a sample crossing the report boundary may
     * split across neighbouring windows. No hot-path mutex or I/O is added. */
    out->count=__atomic_exchange_n(&m->count,0,__ATOMIC_RELAXED);
    out->sum_us=__atomic_exchange_n(&m->sum_us,0,__ATOMIC_RELAXED);
    out->max_us=__atomic_exchange_n(&m->max_us,0,__ATOMIC_RELAXED);
    out->over_1ms=__atomic_exchange_n(&m->over_1ms,0,__ATOMIC_RELAXED);
    out->over_8ms=__atomic_exchange_n(&m->over_8ms,0,__ATOMIC_RELAXED);
    out->last_over_1ms_qpc=__atomic_exchange_n(&m->last_over_1ms_qpc,0,__ATOMIC_RELAXED);
    out->last_over_8ms_qpc=__atomic_exchange_n(&m->last_over_8ms_qpc,0,__ATOMIC_RELAXED);
    for (unsigned i=0;i<9;++i)
        out->histogram[i]=__atomic_exchange_n(&m->histogram[i],0,__ATOMIC_RELAXED);
}

const char *gt6_perf_name(Gt6PerfMetric metric)
{
    return metric_names[metric];
}
#endif
#endif
