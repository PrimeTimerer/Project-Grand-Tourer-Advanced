/* SPDX-License-Identifier: MIT */
#include "../lv2_usb_sync.h"
#include <assert.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef HANDLE TestThread;
typedef void *(*TestThreadFn)(void *);
typedef struct { TestThreadFn fn; void *arg; } WinThreadThunk;
static DWORD WINAPI win_thread_entry(LPVOID raw)
{
    WinThreadThunk *t = (WinThreadThunk *)raw;
    (void)t->fn(t->arg);
    HeapFree(GetProcessHeap(), 0, t);
    return 0;
}
static int test_thread_create(TestThread *th, TestThreadFn fn, void *arg)
{
    WinThreadThunk *t = (WinThreadThunk *)HeapAlloc(GetProcessHeap(), 0, sizeof *t);
    if (!t) return -1;
    t->fn = fn; t->arg = arg;
    *th = CreateThread(NULL, 0, win_thread_entry, t, 0, NULL);
    if (!*th) { HeapFree(GetProcessHeap(), 0, t); return -1; }
    return 0;
}
static int test_thread_join(TestThread th)
{
    const DWORD rc = WaitForSingleObject(th, INFINITE);
    CloseHandle(th);
    return rc == WAIT_OBJECT_0 ? 0 : -1;
}
static void test_yield(void) { SwitchToThread(); }
#else
#include <pthread.h>
#include <sched.h>
typedef pthread_t TestThread;
typedef void *(*TestThreadFn)(void *);
static int test_thread_create(TestThread *th, TestThreadFn fn, void *arg)
{
    return pthread_create(th, NULL, fn, arg);
}
static int test_thread_join(TestThread th)
{
    return pthread_join(th, NULL);
}
static void test_yield(void) { sched_yield(); }
#endif
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define HANDLE GT6_LV2_USB_HANDLE
#define DEV GT6_WHEEL_BUS_DEVICE_ID
static uint8_t vm[1024];

typedef struct {
    int sent, stopped;
    int16_t last;
    Gt6UsbSync *probe_sync;
    int peer_completed;
} Motor;

static void *peer_usb_touch(void *arg)
{
    Gt6UsbSync *s = (Gt6UsbSync *)arg;
    Gt6G27Input in = {0};
    in.hat = 8;
    in.steering = 8192;
    gt6_usb_sync_set_input(s, &in);
    (void)gt6_usb_sync_last_ffb_report_ms(s);
    return NULL;
}

static int motor_send(void *ctx, int16_t level, uint32_t ms)
{
    Motor *m=(Motor*)ctx;
    assert(ms==GT6_PUMP_HOLD_MS && level>=-6553 && level<=6553);
    ++m->sent; m->last=level;
    if (m->probe_sync) {
        /* Prove ctx->mutex is NOT held during motor_send: a peer thread
         * acquiring ctx->mutex must complete BEFORE motor_send returns. */
        TestThread peer;
        assert(test_thread_create(&peer, peer_usb_touch, m->probe_sync) == 0);
        assert(test_thread_join(peer) == 0);
        m->peer_completed = 1;
    }
    return 0;
}
static void motor_stop(void *ctx)
{
    Motor *m=(Motor*)ctx;
    ++m->stopped; m->last=0;
}

static Gt6UsbAbiResult call(Gt6UsbSync *s, uint32_t nr, uint32_t a,
                            uint32_t b, uint32_t c, uint32_t d, int block)
{
    uint64_t regs[32]={0};
    regs[3]=a; regs[4]=b; regs[5]=c; regs[6]=d;
    return gt6_usb_sync_call(s,nr,regs,100,block);
}

static uint64_t u64be(unsigned ea)
{
    uint64_t value=0;
    for (unsigned i=0;i<8;i++) value=(value<<8)|vm[ea+i];
    return value;
}

typedef struct {
    Gt6UsbSync *sync;
    atomic_int started, finished;
    Gt6UsbAbiResult result;
} Waiter;

static void *waiter(void *arg)
{
    Waiter *w=(Waiter*)arg;
    atomic_store_explicit(&w->started,1,memory_order_release);
    w->result=call(w->sync,540,HANDLE,40,48,56,1);
    atomic_store_explicit(&w->finished,1,memory_order_release);
    return NULL;
}

static void wait_started(Waiter *w)
{
    for (unsigned tries=0;tries<1000000;tries++) {
        if (atomic_load_explicit(&w->started,memory_order_acquire)) return;
        test_yield();
    }
    assert(!"waiter thread did not start");
}

int main(void)
{
    Gt6UsbSync *s=gt6_usb_sync_create(vm,sizeof vm);
    assert(s);
    assert(!gt6_usb_sync_create(NULL,sizeof vm));
    assert(!gt6_usb_sync_create(vm,0));
    assert(!gt6_usb_sync_create_with_guest_io(1024,0,NULL,NULL));
    Gt6G27Input input={0};
    input.hat=8;
    gt6_usb_sync_set_input(s,&input);
    gt6_usb_sync_set_connected(s,1);
    assert(call(s,530,20,0,0,0,0).value==0);
    memcpy(vm+80,"lgFF_c283_c29b",14);
    uint64_t ldd[32]={0};
    ldd[3]=HANDLE; ldd[4]=80; ldd[5]=14;
    ldd[6]=0x046d; ldd[7]=0xc283; ldd[8]=0xc29b;
    Gt6UsbAbiResult r=gt6_usb_sync_call(s,559,ldd,100,0);
    assert(r.handled && !r.must_wait && r.value==0);
    r=call(s,540,HANDLE,40,48,56,0);
    assert(r.handled && !r.must_wait && r.value==0);
    assert(u64be(40)==GT6_LV2_USB_ATTACH && u64be(48)==DEV);
    r=call(s,540,HANDLE,40,48,56,0);
    assert(r.handled && r.must_wait && r.value==GT6_LV2_NO_EVENT);

    /* Full synchronized guest USB OUT -> decoded FFB -> bounded pump.
     * The motor is a mock, so hardware never moves in this regression. */
    uint64_t pipe_regs[32]={0};
    pipe_regs[3]=HANDLE; pipe_regs[4]=DEV; pipe_regs[8]=GT6_G27_EP_OUT;
    r=gt6_usb_sync_call(s,537,pipe_regs,105,0);
    assert(r.handled && r.value>0);
    const uint32_t outpipe=(uint32_t)r.value;
    Motor motor={0}; Gt6FfbPump pump;
    motor.probe_sync = s;
    gt6_ffb_pump_init(&pump,&motor,motor_send,motor_stop);
    assert(gt6_usb_sync_ffb_enable(s,&pump,1)==GT6_PUMP_IDLE);
    assert(gt6_usb_sync_ffb_tick(s,&pump,0,0,106)==GT6_PUMP_IDLE);
    const uint8_t force_report[7]={0x11,0,0,0,0,0,0};
    memcpy(vm+128,force_report,sizeof force_report);
    uint64_t out_regs[32]={0};
    out_regs[3]=HANDLE; out_regs[4]=outpipe;
    out_regs[5]=128; out_regs[6]=sizeof force_report;
    r=gt6_usb_sync_call(s,543,out_regs,110,0);
    assert(r.handled && r.value>0);
    assert(gt6_usb_sync_last_ffb_report_ms(s)==110);
    assert(gt6_usb_sync_ffb_tick(s,&pump,0,0,111)==GT6_PUMP_SENT);
    assert(motor.sent==1 && motor.last>0 && motor.peer_completed==1);

    /* Phase 1 -> Phase 2 clock-skew regression: a fresh guest OUT burst stamped
     * at t=200 while Phase 1 captured now_ms=198 must clamp forward to 200 and
     * continue producing force without a spurious force_zero() / motor_stop(). */
    r=gt6_usb_sync_call(s,543,out_regs,200,0);
    assert(r.handled && r.value>0);
    assert(gt6_usb_sync_last_ffb_report_ms(s)==200);
    const int stops_before_skew=motor.stopped;
    const int sends_before_skew=motor.sent;
    assert(gt6_usb_sync_ffb_tick(s,&pump,0,0,198)==GT6_PUMP_SENT);
    assert(motor.stopped==stops_before_skew && motor.sent==sends_before_skew+1 && motor.last>0);
    assert(gt6_usb_sync_ffb_tick(s,&pump,0,0,208)==GT6_PUMP_SENT);
    assert(motor.stopped==stops_before_skew && motor.last>0);
    r=call(s,540,HANDLE,40,48,56,0); /* drain transfer-complete event for t=200 OUT */
    assert(r.handled && r.value==0 && u64be(40)==GT6_LV2_USB_TRANSFER_COMPLETE);

    assert(gt6_usb_sync_ffb_tick(s,&pump,.90f,0,212)==GT6_PUMP_IDLE);
    assert(motor.stopped==stops_before_skew+1 && motor.last==0);
    assert(gt6_usb_sync_ffb_enable(s,&pump,0)==GT6_PUMP_IDLE);
    r=call(s,540,HANDLE,40,48,56,0); /* drain transfer-complete event */
    assert(r.handled && r.value==0 && u64be(40)==GT6_LV2_USB_TRANSFER_COMPLETE);
    r=call(s,539,HANDLE,outpipe,0,0,0);
    assert(r.handled && r.value==0);

    Waiter first={ .sync=s };
    TestThread th;
    assert(test_thread_create(&th,waiter,&first)==0);
    wait_started(&first);
    assert(!atomic_load_explicit(&first.finished,memory_order_acquire));
    gt6_usb_sync_set_connected(s,0);
    assert(gt6_usb_sync_last_ffb_report_ms(s)==0);
    assert(test_thread_join(th)==0);
    assert(first.result.handled && !first.result.must_wait && first.result.value==0);
    assert(u64be(40)==GT6_LV2_USB_DETACH && u64be(48)==DEV);

    /* A blocked #540 guest waiter must be woken during shutdown, not hang
     * or return a fake successful no-event response. */
    Waiter last={ .sync=s };
    assert(test_thread_create(&th,waiter,&last)==0);
    wait_started(&last);
    assert(!atomic_load_explicit(&last.finished,memory_order_acquire));
    gt6_usb_sync_shutdown(s);
    assert(test_thread_join(th)==0);
    assert(last.result.handled && !last.result.must_wait &&
           last.result.value==GT6_LV2_INVALID);
    r=call(s,530,20,0,0,0,0);
    assert(r.handled && r.value==GT6_LV2_INVALID);
    gt6_usb_sync_set_connected(s,1); /* ignored after shutdown */
    gt6_usb_sync_set_input(s,&input);
    gt6_usb_sync_shutdown(s); /* idempotent */
    gt6_usb_sync_destroy(s);  /* valid only after both pthread_join calls */
    puts("Thread-safe USB event wait: all tests passed");
    return 0;
}
