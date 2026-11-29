#include "../sdl_ffb_backend.h"
#include "../ffb_pump.h"
#include "fake_sdl/SDL2/SDL.h"
#include <assert.h>
#include <stdio.h>
#include <stddef.h>
#include <string.h>

/* Check the P/Invoke test package's explicitly marshalled Windows x64
 * SDL_HapticConstant fields against the public SDL2 C ABI layout. */
_Static_assert(offsetof(SDL_HapticConstant, direction)==4, "direction offset");
_Static_assert(offsetof(SDL_HapticConstant, direction.dir[0])==8, "X axis offset");
_Static_assert(offsetof(SDL_HapticConstant, length)==20, "duration offset");
_Static_assert(offsetof(SDL_HapticConstant, level)==30, "force offset");
_Static_assert(offsetof(SDL_HapticConstant, attack_length)==32, "attack duration offset");
_Static_assert(offsetof(SDL_HapticConstant, attack_level)==34, "attack force offset");
_Static_assert(offsetof(SDL_HapticConstant, fade_length)==36, "fade duration offset");
_Static_assert(offsetof(SDL_HapticConstant, fade_level)==38, "fade force offset");

static SDL_Haptic device = {1};
static SDL_Joystick joystick = {1};
static SDL_HapticEffect effect_seen;
static int open_count, close_count, create_count, update_count, run_count;
static int stop_count, destroy_count, supports_constant=1, fail_update, fail_run, fail_stop;
static Uint32 fake_now_ms;

Uint32 SDL_GetTicks(void) { return fake_now_ms; }

int SDL_JoystickIsHaptic(SDL_Joystick *j) { return j && j->alive; }
SDL_Haptic *SDL_HapticOpenFromJoystick(SDL_Joystick *j)
{ if (!j || !j->alive) return NULL; ++open_count; return &device; }
unsigned int SDL_HapticQuery(SDL_Haptic *h)
{ return h && supports_constant ? SDL_HAPTIC_CONSTANT : 0; }
int SDL_HapticNewEffect(SDL_Haptic *h, SDL_HapticEffect *e)
{ assert(h && e && e->constant.level == 0 && e->constant.length == GT6_PUMP_HOLD_MS); ++create_count; return 7; }
int SDL_HapticUpdateEffect(SDL_Haptic *h, int id, SDL_HapticEffect *e)
{ assert(h && id == 7 && e); effect_seen=*e; ++update_count; return fail_update ? -1 : 0; }
int SDL_HapticRunEffect(SDL_Haptic *h, int id, Uint32 iterations)
{ assert(h && id == 7 && iterations == 1); ++run_count; return fail_run ? -1 : 0; }
int SDL_HapticStopEffect(SDL_Haptic *h, int id)
{ assert(h && id == 7); ++stop_count; return fail_stop ? -1 : 0; }
void SDL_HapticDestroyEffect(SDL_Haptic *h, int id)
{ assert(h && id == 7); ++destroy_count; }
void SDL_HapticClose(SDL_Haptic *h) { assert(h); ++close_count; }

int main(void)
{
    Gt6SdlFfbBackend b;
    memset(&b, 0xFE, sizeof b);
    supports_constant=0;
    assert(gt6_sdl_ffb_open(&b,&joystick)<0);
    assert(!b.ready && !b.haptic);
    assert(open_count==1 && close_count==1 && create_count==0);

    supports_constant=1;
    assert(gt6_sdl_ffb_open(&b,&joystick)==0);
    assert(b.ready && b.effect_id==7 && !b.running);
    assert(run_count==0); /* Opening must never move hardware. */
    assert(gt6_sdl_ffb_send(&b,1000,0)<0);
    assert(gt6_sdl_ffb_send(&b,1000,1001)<0);
    assert(gt6_sdl_ffb_send(&b,16385,100)<0);
    assert(gt6_sdl_ffb_send(&b,-16385,100)<0);
    assert(run_count==0);
    assert(gt6_sdl_ffb_send(&b,16384,250)==0);
    assert(effect_seen.constant.length==250 && effect_seen.constant.level==16384);
    gt6_sdl_ffb_stop(&b); /* Exercise 50% separately from legacy 20% counters. */
    run_count = stop_count = 0;
    assert(gt6_sdl_ffb_send(&b,6553,100)==0);
    assert(effect_seen.type==SDL_HAPTIC_CONSTANT);
    assert(effect_seen.constant.direction.type==SDL_HAPTIC_STEERING_AXIS);
    assert(effect_seen.constant.direction.dir[0]==1);
    assert(effect_seen.constant.length==100 && effect_seen.constant.level==6553);
    assert(b.running && run_count==1);
    assert(gt6_sdl_ffb_send(&b,-5000,60)==0);
    assert(effect_seen.constant.length==60 && effect_seen.constant.level==-5000);
    assert(run_count==1); /* Change force without restarting active effect. */
    const int updates_after_change=update_count;
    assert(gt6_sdl_ffb_send(&b,-5000,60)==0);
    assert(run_count==1 && update_count==updates_after_change);
    fake_now_ms=50; /* Re-arm once before the 60-ms finite effect expires. */
    assert(gt6_sdl_ffb_send(&b,-5000,60)==0);
    assert(run_count==2);
    gt6_sdl_ffb_stop(&b);
    assert(!b.running && stop_count==1);
    assert(gt6_sdl_ffb_send(&b,0,50)==0 && stop_count==1 && run_count==2);
    fail_run=1;
    assert(gt6_sdl_ffb_send(&b,1000,100)<0 && !b.running);
    assert(stop_count==2);
    fail_run=0; fail_update=1;
    assert(gt6_sdl_ffb_send(&b,1000,100)<0 && !b.running);
    assert(stop_count==2);
    fail_update=0;
    gt6_sdl_ffb_close(&b);
    assert(close_count==2 && destroy_count==1 && b.haptic==NULL && !b.ready);
    assert(gt6_sdl_ffb_send(&b,1000,100)<0);
    /* Native mode uses a single indefinite effect, updated without restarts. */
    assert(gt6_sdl_ffb_open(&b,&joystick)==0);
    const int runs_before_native=run_count;
    fake_now_ms=1000;
    assert(gt6_sdl_ffb_send(&b,32767,GT6_PUMP_INFINITE_MS)==0);
    assert(effect_seen.constant.length==GT6_PUMP_INFINITE_MS);
    assert(effect_seen.constant.level==32767 && run_count==runs_before_native+1);
    fake_now_ms=2000000;
    assert(gt6_sdl_ffb_send(&b,-32767,GT6_PUMP_INFINITE_MS)==0);
    assert(effect_seen.constant.level==-32767 && run_count==runs_before_native+1);
    fail_stop=1;
    gt6_sdl_ffb_stop(&b);
    assert(!b.running && !b.ready && !b.haptic && b.effect_id==-1);
    assert(close_count==3 && destroy_count==2);
    assert(gt6_sdl_ffb_send(&b,32767,GT6_PUMP_INFINITE_MS)<0);
    gt6_sdl_ffb_close(&b);
    assert(close_count==3 && destroy_count==2);
    puts("SDL FFB backend: all tests passed (mock SDL2)");
    return 0;
}
