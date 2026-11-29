/* SPDX-License-Identifier: MIT
 * Optional SDL2 / Windows wheel diagnostics and an opt-in, gentle motor pulse.
 * No force is sent unless BOTH --pulse=INDEX and --i-understand are specified.
 */
#include "ffb_core.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *program)
{
    fprintf(stderr, "Usage: %s [--details=INDEX | --pulse=INDEX --i-understand]\n"
                    "Without flags: no motor or haptic handle opened.\n"
                    "Details: open haptic handle; may affect wheel autocenter.\n"
                    "Pulse: 250ms, at most 10%%.\n",
            program);
}

static void print_capabilities(Uint32 caps)
{
    printf("    haptic effects: constant=%s spring=%s damper=%s sine=%s ramp=%s\n",
           (caps & SDL_HAPTIC_CONSTANT) ? "yes" : "no",
           (caps & SDL_HAPTIC_SPRING) ? "yes" : "no",
           (caps & SDL_HAPTIC_DAMPER) ? "yes" : "no",
           (caps & SDL_HAPTIC_SINE) ? "yes" : "no",
           (caps & SDL_HAPTIC_RAMP) ? "yes" : "no");
}

static int probe_device(int index, int details, int pulse)
{
    SDL_Joystick *wheel = SDL_JoystickOpen(index);
    if (!wheel) {
        fprintf(stderr, "[%d] joystick open failed: %s\n", index, SDL_GetError());
        return -1;
    }

    const int haptic_present = SDL_JoystickIsHaptic(wheel);
    printf("[%d] %s  VID:PID=%04x:%04x  axes=%d buttons=%d hats=%d  haptic=%s\n",
           index, SDL_JoystickName(wheel),
           SDL_JoystickGetVendor(wheel), SDL_JoystickGetProduct(wheel),
           SDL_JoystickNumAxes(wheel), SDL_JoystickNumButtons(wheel),
           SDL_JoystickNumHats(wheel),
           haptic_present < 0 ? "query-error" : haptic_present ? "yes" : "no");

    if (haptic_present < 0) printf("    haptic query error: %s\n", SDL_GetError());
    if (!details) {
        SDL_JoystickClose(wheel);
        return 0;
    }
    if (haptic_present != SDL_TRUE) {
        SDL_JoystickClose(wheel);
        return pulse ? -1 : 0;
    }

    SDL_Haptic *haptic = SDL_HapticOpenFromJoystick(wheel);
    if (!haptic) {
        printf("    haptic open failed: %s\n", SDL_GetError());
        SDL_JoystickClose(wheel);
        return pulse ? -1 : 0;
    }

    const Uint32 caps = SDL_HapticQuery(haptic);
    print_capabilities(caps);
    printf("    axes=%d  effect slots=%d\n",
           SDL_HapticNumAxes(haptic), SDL_HapticNumEffects(haptic));

    int result = 0;
    if (pulse) {
        if (!(caps & SDL_HAPTIC_CONSTANT)) {
            fprintf(stderr, "    Pulse skipped: constant-force effect unsupported.\n");
            result = -1;
        } else {
            Gt6Ffb ffb;
            gt6_ffb_init(&ffb);
            gt6_ffb_enable(&ffb, 1);
            /* A small original protocol fixture: half-strength constant force.
             * The core's 20%% safety gain yields about 10%% at the host. */
            const uint8_t report[7] = { 0x11, 0, 192, 0, 0, 0, 0 };
            if (gt6_ffb_report(&ffb, report, 7, 0) != GT6_FFB_ACCEPTED) {
                result = -1;
            } else {
                const float force = gt6_ffb_force(&ffb, 0.f, 0.f, 0);
                SDL_HapticEffect effect;
                SDL_zero(effect);
                effect.type = SDL_HAPTIC_CONSTANT;
                effect.constant.direction.type = SDL_HAPTIC_CARTESIAN;
                effect.constant.direction.dir[0] = 1;
                effect.constant.length = 250;
                effect.constant.level = (Sint16)(force * 32767.f);
                const int id = SDL_HapticNewEffect(haptic, &effect);
                if (id < 0) {
                    fprintf(stderr, "    Effect creation failed: %s\n", SDL_GetError());
                    result = -1;
                } else {
                    printf("    Sending ~10%% constant force for 250ms; keep hands clear.\n");
                    fflush(stdout);
                    if (SDL_HapticRunEffect(haptic, id, 1) < 0) {
                        fprintf(stderr, "    Effect start failed: %s\n", SDL_GetError());
                        result = -1;
                    } else {
                        SDL_Delay(260);
                    }
                    SDL_HapticStopEffect(haptic, id);
                    SDL_HapticStopAll(haptic);
                    SDL_HapticDestroyEffect(haptic, id);
                    printf("    Motor test finished and effect stopped.\n");
                }
            }
        }
    }

    SDL_HapticClose(haptic); /* Must be closed before joystick. */
    SDL_JoystickClose(wheel);
    return result;
}

int main(int argc, char **argv)
{
    int index = -1;
    int details_index = -1;
    int consent = 0;
    for (int i = 1; i < argc; ++i) {
        if (!strncmp(argv[i], "--pulse=", 8)) {
            char *end = NULL;
            const long parsed = strtol(argv[i] + 8, &end, 10);
            if (!end || *end || end == argv[i] + 8 || parsed < 0 || parsed > 128) {
                usage(argv[0]);
                return 2;
            }
            index = (int)parsed;
        } else if (!strncmp(argv[i], "--details=", 10)) {
            char *end = NULL;
            const long parsed = strtol(argv[i] + 10, &end, 10);
            if (!end || *end || end == argv[i] + 10 || parsed < 0 || parsed > 128) {
                usage(argv[0]);
                return 2;
            }
            details_index = (int)parsed;
        } else if (!strcmp(argv[i], "--i-understand")) {
            consent = 1;
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if ((index >= 0) != consent || (index >= 0 && details_index >= 0)) {
        usage(argv[0]);
        return 2;
    }

    if (SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC) < 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 2;
    }
    const int count = SDL_NumJoysticks();
    printf("SDL %d.%d.%d, %d joystick(s) found\n",
           SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL, count);
    int result = 0;
    const int chosen = index >= 0 ? index : details_index;
    if (chosen >= count) {
        fprintf(stderr, "Device index %d not present (0..%d).\n", chosen, count - 1);
        result = 2;
    } else if (index >= 0) {
        if (probe_device(index, 1, 1) < 0) result = 1;
    } else if (details_index >= 0) {
        if (probe_device(details_index, 1, 0) < 0) result = 1;
    } else {
        for (int i = 0; i < count; ++i) probe_device(i, 0, 0);
    }
    SDL_Quit();
    return result;
}
