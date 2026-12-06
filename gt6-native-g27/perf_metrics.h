/* SPDX-License-Identifier: MIT */
#ifndef GT6_PERF_METRICS_H
#define GT6_PERF_METRICS_H
#include <stdint.h>

/* The experimental monotonic clock can be used without instrumentation. */
#if defined(GT6_PERF) || defined(GT6_USB_QPC_CLOCK)
void gt6_perf_init(void);
uint64_t gt6_perf_frequency(void);
uint64_t gt6_perf_stamp(void);
uint64_t gt6_perf_us(uint64_t ticks);
uint64_t gt6_perf_ms_clock(void);
#endif

/* All instrumentation is compiled out of the ordinary native build. */
#ifdef GT6_PERF
typedef enum {
    GT6_PERF_SDL_UPDATE,
    GT6_PERF_WHEEL_GAP,
    GT6_PERF_WHEEL_SAMPLE,
    GT6_PERF_SDL_GETTERS,
    GT6_PERF_GUEST_VIRTUALQUERY,
    GT6_PERF_CALLBACK_VALIDATION,
    GT6_PERF_CALLBACK_LOOKUP,
    GT6_PERF_PPU_CALL,
    GT6_PERF_LDD_CALLBACK,
    GT6_PERF_USB_DONE_IN,
    GT6_PERF_USB_DONE_OUT,
    GT6_PERF_USB_DONE_CONTROL,
    GT6_PERF_USB_OUT_DECODE,
    GT6_PERF_USB_CONTROL_SERVICE,
    GT6_PERF_USB_IN_GAP,
    GT6_PERF_USB_IN_CHANGED,
    GT6_PERF_USB_IN_UNCHANGED,
    GT6_PERF_USB_LOCK_WAIT,
    GT6_PERF_USB_HLE_SERVICE,
    GT6_PERF_USB_HLE_LOCK_HOLD,
    GT6_PERF_USB_COND_WAIT,
    GT6_PERF_USB_WORK_BATCH,
    GT6_PERF_PAD_LOCK_WAIT,
    GT6_PERF_PAD_SERVICE,
    GT6_PERF_PAD_ORIGINAL,
    GT6_PERF_PAD_DATA,
    GT6_PERF_PAD_INSERT,
    GT6_PERF_PAD_INFO,
    GT6_PERF_FFB_TICK,
    GT6_PERF_MOTOR_SEND,
    GT6_PERF_REPORT_IO,
    GT6_PERF_HOST_LOCK_SKIP,
    GT6_PERF_METRIC_COUNT
} Gt6PerfMetric;

typedef struct {
    uint64_t count, sum_us, max_us, over_1ms, over_8ms;
    uint64_t last_over_1ms_qpc, last_over_8ms_qpc;
    /* Exclusive bins: <=100us, <=500us, <=1ms, <=2ms, <=4ms,
     * <=8ms, <=16ms, <=32ms, >32ms. */
    uint64_t histogram[9];
} Gt6PerfSnapshot;

void gt6_perf_record(Gt6PerfMetric metric, uint64_t begin, uint64_t end);
void gt6_perf_event(Gt6PerfMetric metric);
void gt6_perf_take(Gt6PerfMetric metric, Gt6PerfSnapshot *out);
const char *gt6_perf_name(Gt6PerfMetric metric);
#define GT6_PERF_BEGIN(name) const uint64_t name = gt6_perf_stamp()
#define GT6_PERF_END(metric, name) gt6_perf_record(metric, name, gt6_perf_stamp())
#define GT6_PERF_EVENT(metric) gt6_perf_event(metric)
#else
#define GT6_PERF_BEGIN(name) ((void)0)
#define GT6_PERF_END(metric, name) ((void)0)
#define GT6_PERF_EVENT(metric) ((void)0)
#endif

#endif
