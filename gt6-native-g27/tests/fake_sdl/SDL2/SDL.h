/* Minimal SDL2 Haptic test shim. Only compiled by test_sdl_ffb_backend. */
#ifndef GT6_TEST_FAKE_SDL_H
#define GT6_TEST_FAKE_SDL_H
#include <stdint.h>

typedef uint8_t Uint8;
typedef uint16_t Uint16;
typedef uint32_t Uint32;
typedef int16_t Sint16;
typedef int32_t Sint32;
typedef struct _SDL_Joystick { int alive; } SDL_Joystick;
typedef struct _SDL_Haptic { int alive; } SDL_Haptic;

#define SDL_TRUE 1
#define SDL_HAPTIC_CONSTANT (1u << 0)
#define SDL_HAPTIC_GAIN (1u << 12)
#define SDL_HAPTIC_AUTOCENTER (1u << 13)
#define SDL_HAPTIC_STATUS (1u << 14)
#define SDL_HAPTIC_POLAR 0
#define SDL_HAPTIC_CARTESIAN 1
#define SDL_HAPTIC_STEERING_AXIS 3
#define SDL_HAPTIC_INFINITY 4294967295U
typedef struct { Uint8 type; Sint32 dir[3]; } SDL_HapticDirection;
typedef struct {
    Uint16 type;
    SDL_HapticDirection direction;
    Uint32 length;
    Uint16 delay, button, interval;
    Sint16 level;
    Uint16 attack_length, attack_level, fade_length, fade_level;
} SDL_HapticConstant;
typedef union { Uint16 type; SDL_HapticConstant constant; } SDL_HapticEffect;

int SDL_NumHaptics(void);
const char *SDL_HapticName(int device_index);
SDL_Haptic *SDL_HapticOpen(int device_index);
int SDL_JoystickIsHaptic(SDL_Joystick *joy);
SDL_Haptic *SDL_HapticOpenFromJoystick(SDL_Joystick *joy);
unsigned int SDL_HapticQuery(SDL_Haptic *haptic);
int SDL_HapticSetGain(SDL_Haptic *haptic, int gain);
int SDL_HapticSetAutocenter(SDL_Haptic *haptic, int autocenter);
int SDL_HapticNewEffect(SDL_Haptic *haptic, SDL_HapticEffect *effect);
int SDL_HapticUpdateEffect(SDL_Haptic *haptic, int id, SDL_HapticEffect *effect);
int SDL_HapticRunEffect(SDL_Haptic *haptic, int id, Uint32 iterations);
int SDL_HapticStopEffect(SDL_Haptic *haptic, int id);
int SDL_HapticGetEffectStatus(SDL_Haptic *haptic, int id);
void SDL_HapticDestroyEffect(SDL_Haptic *haptic, int id);
void SDL_HapticClose(SDL_Haptic *haptic);
Uint32 SDL_GetTicks(void);
#endif
