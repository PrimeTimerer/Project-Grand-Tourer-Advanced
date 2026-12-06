/* SPDX-License-Identifier: MIT — verify real histogram counters and QPC clock. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "perf_metrics.h"
#include <windows.h>

static int64_t qpc_ticks=1000000;
uint64_t GetTickCount64(void) { return 1234; }
int QueryPerformanceFrequency(LARGE_INTEGER *value)
{ value->QuadPart=1000000; return 1; }
int QueryPerformanceCounter(LARGE_INTEGER *value)
{ value->QuadPart=qpc_ticks; return 1; }

int main(void)
{
    gt6_perf_init();
    assert(gt6_perf_frequency()==1000000);
    assert(gt6_perf_ms_clock()==1234);
    qpc_ticks+=1500;
    assert(gt6_perf_ms_clock()==1235);
    qpc_ticks-=300;
    assert(gt6_perf_ms_clock()==1235); /* monotonic despite QPC movement */
    assert(gt6_perf_us(2500)==2500);

    gt6_perf_record(GT6_PERF_SDL_UPDATE,100,150);   /* 50 us */
    gt6_perf_record(GT6_PERF_SDL_UPDATE,100,300);   /* 200 us */
    gt6_perf_record(GT6_PERF_SDL_UPDATE,100,2100);  /* 2000 us */
    Gt6PerfSnapshot sample={0};
    gt6_perf_take(GT6_PERF_SDL_UPDATE,&sample);
    assert(sample.count==3 && sample.sum_us==2250 && sample.max_us==2000);
    assert(sample.histogram[0]==1 && sample.histogram[1]==1 &&
           sample.histogram[3]==1 && sample.over_1ms==1 && !sample.over_8ms);
    assert(!strcmp(gt6_perf_name(GT6_PERF_HOST_LOCK_SKIP),"host_lock_skip"));

    gt6_perf_event(GT6_PERF_HOST_LOCK_SKIP);
    gt6_perf_take(GT6_PERF_HOST_LOCK_SKIP,&sample);
    assert(sample.count==1 && sample.sum_us==0 && sample.histogram[0]==1);
    gt6_perf_take(GT6_PERF_HOST_LOCK_SKIP,&sample);
    assert(sample.count==0); /* reading atomically drains the window */
    gt6_perf_take(GT6_PERF_SDL_UPDATE,&sample);
    assert(sample.count==0 && sample.histogram[3]==0);
    puts("PASS: QPC monotonic clock, timing histogram, named skip event and reset");
    return 0;
}
