/* SPDX-License-Identifier: MIT
 * Force SDL_IsGameController() to TRUE for G29. Confirm that the real
 * patched cellPad scanner still claims it as a native wheel, while normal
 * non-native behavior and other controllers stay unchanged. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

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

static int native_enabled = 1;
static Uint16 device_product = 0xc24f;
static unsigned wheel_opens, pad_opens;
static SDL_Joystick *const fake_wheel = (SDL_Joystick *)(uintptr_t)0x1000u;
static SDL_GameController *const fake_pad = (SDL_GameController *)(uintptr_t)0x2000u;

int gt6_native_g27_enabled(void) { return native_enabled; }
int SDL_NumJoysticks(void) { return 1; }
SDL_bool SDL_IsGameController(int idx) { assert(idx==0); return SDL_TRUE; }
SDL_JoystickID SDL_JoystickGetDeviceInstanceID(int idx)
{ assert(idx==0); return 42; }
Uint16 SDL_JoystickGetDeviceVendor(int idx) { assert(idx==0); return 0x046d; }
Uint16 SDL_JoystickGetDeviceProduct(int idx) { assert(idx==0); return device_product; }
SDL_JoystickType SDL_JoystickGetDeviceType(int idx)
{ assert(idx==0); return SDL_JOYSTICK_TYPE_WHEEL; }
SDL_Joystick *SDL_JoystickOpen(int idx)
{ assert(idx==0); ++wheel_opens; return fake_wheel; }
const char *SDL_JoystickName(SDL_Joystick *joy)
{ assert(joy==fake_wheel); return "G29 synthetic"; }
const char *SDL_JoystickNameForIndex(int idx)
{ assert(idx==0); return "G29 synthetic"; }
int SDL_JoystickNumAxes(SDL_Joystick *joy) { assert(joy==fake_wheel); return 4; }
int SDL_JoystickNumButtons(SDL_Joystick *joy) { assert(joy==fake_wheel); return 23; }
int SDL_JoystickNumHats(SDL_Joystick *joy) { assert(joy==fake_wheel); return 1; }
SDL_JoystickGUID SDL_JoystickGetDeviceGUID(int idx)
{ SDL_JoystickGUID guid; assert(idx==0); memset(&guid,0,sizeof guid); return guid; }
SDL_GameController *SDL_GameControllerOpen(int idx)
{ assert(idx==0); ++pad_opens; return fake_pad; }
const char *SDL_GameControllerName(SDL_GameController *pad)
{ assert(pad==fake_pad); return "mapped synthetic pad"; }
Uint16 SDL_GameControllerGetVendor(SDL_GameController *pad)
{ assert(pad==fake_pad); return 0x046d; }
Uint16 SDL_GameControllerGetProduct(SDL_GameController *pad)
{ assert(pad==fake_pad); return device_product; }
SDL_bool SDL_GameControllerHasRumble(SDL_GameController *pad)
{ assert(pad==fake_pad); return SDL_FALSE; }
int SDL_GameControllerRumble(SDL_GameController *pad, Uint16 lo, Uint16 hi, Uint32 ms)
{ assert(pad==fake_pad && !lo && !hi && !ms); return 0; }

static void reset_devices(void)
{
    memset(s_rig,0,sizeof s_rig);
    memset(s_sdl_controllers,0,sizeof s_sdl_controllers);
    memset(s_sdl_had,0,sizeof s_sdl_had);
    for (int i=0;i<PAD_MAX_HOST_PORTS;i++) s_sdl_ids[i]=-1;
    wheel_opens=pad_opens=0;
}

int main(void)
{
    reset_devices();
    native_enabled=1; device_product=0xc24f;
    pad_sdl_scan();
    assert(wheel_opens==1 && pad_opens==0);
    assert(s_rig[0].joy==fake_wheel && !s_sdl_controllers[0]);

    reset_devices();
    native_enabled=0; device_product=0xc24f;
    pad_sdl_scan();
    assert(wheel_opens==0 && pad_opens==1 && !s_rig[0].joy);

    reset_devices();
    native_enabled=1; device_product=0xc266; /* Logitech G923 PS/PC */
    pad_sdl_scan();
    assert(wheel_opens==1 && pad_opens==0);
    assert(s_rig[0].joy==fake_wheel && !s_sdl_controllers[0]);
    assert(s_rig[0].map.throttle.rests_high==1 && s_rig[0].map.brake.rests_high==1);
    assert(s_rig[0].map.btn[15].index==1 && s_rig[0].map.btn[13].index==2); /* PS layout */

    reset_devices();
    native_enabled=1; device_product=0xc26e; /* Logitech G923 Xbox/PC */
    pad_sdl_scan();
    assert(wheel_opens==1 && pad_opens==0);
    assert(s_rig[0].joy==fake_wheel && !s_sdl_controllers[0]);
    assert(s_rig[0].map.throttle.rests_high==1 && s_rig[0].map.brake.rests_high==1);
    assert(s_rig[0].map.btn[13].index==1 && s_rig[0].map.btn[15].index==2); /* Xbox layout */

    reset_devices();
    native_enabled=1; device_product=0xc260;
    pad_sdl_scan();
    assert(wheel_opens==0 && pad_opens==1 && !s_rig[0].joy);

    puts("PASS: native G29/G923 takes priority over SDL mapping; default/other pads unchanged");
    return 0;
}
