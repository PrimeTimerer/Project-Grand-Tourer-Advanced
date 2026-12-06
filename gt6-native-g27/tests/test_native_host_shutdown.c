/* SPDX-License-Identifier: MIT
 * Exercise the real patched cellPad shutdown entry point, rather than a
 * reimplementation of its cleanup logic. No SDL library or wheel required.
 * Unused host/guest entry points are discarded by --gc-sections. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#ifndef GT6_PAD_SOURCE
#error "Define GT6_PAD_SOURCE to patched cellPad.c"
#endif
#include GT6_PAD_SOURCE

#ifdef GT6_PERF
uint64_t gt6_perf_stamp(void) { return 1; }
void gt6_perf_record(Gt6PerfMetric metric, uint64_t begin, uint64_t end)
{ (void)metric; (void)begin; (void)end; }
void gt6_perf_event(Gt6PerfMetric metric) { (void)metric; }
#endif

static unsigned detach_count, haptic_close_count, haptic_quit_count;

void gt6_native_g27_detach(void) { ++detach_count; }
void gt6_sdl_ffb_close(Gt6SdlFfbBackend *b)
{
    assert(b == &s_native_haptic);
    ++haptic_close_count;
    b->ready = 0;
    b->haptic = NULL;
}
void SDL_QuitSubSystem(Uint32 flags)
{
    assert(flags == SDL_INIT_HAPTIC);
    ++haptic_quit_count;
}

int main(void)
{
    /* A synthetic identity suffices: shutdown only compares this pointer. */
    SDL_Joystick *const fake = (SDL_Joystick *)(uintptr_t)0x1000u;
    s_native_g29 = fake;
    s_native_haptic.ready = 1;
    s_native_owns_haptic_init = 1;
    s_native_last_sample = 700;

    gt6_native_g27_host_shutdown();
    assert(detach_count == 1 && haptic_close_count == 1 && haptic_quit_count == 1);
    assert(!s_native_g29 && !s_native_haptic.ready && !s_native_owns_haptic_init);
    assert(s_native_last_sample == 0);

    /* Shutdown can be requested repeatedly without a second motor call. */
    gt6_native_g27_host_shutdown();
    assert(detach_count == 1 && haptic_close_count == 1 && haptic_quit_count == 1);

    /* If haptics were already initialized by another subsystem, the cleanup
     * must NOT decrement its SDL_INIT_HAPTIC reference count. */
    s_native_g29 = fake;
    s_native_haptic.ready = 1;
    gt6_native_g27_host_shutdown();
    assert(detach_count == 2 && haptic_close_count == 2 && haptic_quit_count == 1);

    puts("PASS: native host exit disarms exactly once, idempotent and SDL ref-safe");
    return 0;
}
