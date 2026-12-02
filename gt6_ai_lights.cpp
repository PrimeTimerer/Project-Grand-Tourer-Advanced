/* [GT6 0208] (made for the AI cars' night headlights, issue #24) The game's LightCarControl pool, logged and - with GT6_AI_LIGHTS=1 -
 * created with room for four cars. [GT6 0229]: OFF by default - "Light" there is LIGHTWEIGHT, not lamps (below); it does not help #24.
 *
 * The pool is GTVehicle::LightCarControl (vtable 0x01595730; ctor 0x00401178, resize 0x00401208, update 0x00400E80).
 * Layout read from the decompiled code (guest addresses, big-endian 32-bit words):
 *   +0x08 begin, +0x0C end of an array of 8-byte entries {car object pointer, refcount}; capacity = (end - begin) / 8
 *   +0x34 head of the free list, +0x38 number of registered cars (400E80 loops i < *(+0x38) over entries[i].car and calls
 *   car->vtbl[+0x1D8](car, 0, 1) - GTVehicle::CarObject's func_003D0B54, the car's general step: speed history, stuck count).
 * GTVehicle::CarControl (vtable 0x015937E0) keeps it at CarControl+0x74 and updates it once a frame in func_003CBC00 (the
 * bl at 0x003CBCBC). One CarControl serves every car of a race.
 *
 * func_003CB6EC(CarControl, count) (virtual slot 4) creates the pool only when count > 0 and resizes it to `count` entries.
 * The call that runs in a race is in func_0046E324 (lr 0x0046E394; the code at 0x0028E760 / 0x0028E87C with a literal 0 is another
 * path): count = the race parameter's byte +0x3F8, which the game's scripts know as MRaceParameter "large_entry_max"
 * (func_0015AB8C reads / writes it; func_00464FD4 reads it), and func_0046E324 calls again whenever the state word at +0x174 of
 * its object changes. In the test drives' arcade races (day and SSR7 night) it was 0, so no pool existed; widened to four, no car was
 * ever added (registered 0 all race, day and night). GT6_AI_LIGHTS=1: fewer than four asked -> four (the old [GT6 0208] default).
 * The AI cars' missing road light (#24) is elsewhere: every car's light mask is drawn each frame ([GT6 0229] GT6_LIGHTMASK_LOG in
 * gt6_trainer.cpp), so what is missing is the beam inside the AI cars' light cubes.
 *
 * Both sites are lifted-code hooks called from gt6_trainer_after (gt6_trainer.cpp) with c->gpr and vm_base:
 *   0x003CB6EC  after `stdu r1,-0xA0(r1)` at the entry of func_003CB6EC: r3 = CarControl, r4 = count (LR is still the caller's)
 *   0x003CBCB8  after `clrldi r3,r3,0x20` in func_003CBC00, right before `bl func_00400E80`: r3 = the LightCarControl pool */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
inline uint32_t rd32(const uint8_t* vm, uint32_t a) { uint32_t v; memcpy(&v, vm + a, 4); return __builtin_bswap32(v); }
}

/* The log line, called with the LightCarControl pointer (r3 at the site 0x003CBCBC).
 * Prints: [gt6] carlights: pool=<addr> capacity=<n> registered=<m> cars=<ptr,ptr,..> */
static void gt6_ailights_log(const uint8_t* vm, uint32_t lcc) {
    if (!lcc || lcc >= 0xE0000000u) return;
    const uint32_t b = rd32(vm, lcc + 8), e = rd32(vm, lcc + 0xC), reg = rd32(vm, lcc + 0x38);
    if (!b || e < b || e - b > 8u * 64u || reg > 64u) { fprintf(stderr, "[gt6] carlights: pool=%08X not sane (begin %08X end %08X reg %u)\n", lcc, b, e, reg); return; }
    char buf[256]; int n = 0;
    for (uint32_t i = 0; i < reg && i < 8 && n < 230; ++i) n += snprintf(buf + n, sizeof buf - n, "%s%08X", i ? "," : "", rd32(vm, b + 8 * i));
    buf[n] = 0;
    fprintf(stderr, "[gt6] carlights: pool=%08X capacity=%u registered=%u cars=%s\n", lcc, (e - b) / 8, reg, buf);
}

extern "C" void gt6_ai_lights_site(uint32_t site, uint64_t* gpr, const uint8_t* vm, uint64_t lr) {
    if (site == 0x003CB6ECu) {
        const int32_t asked = (int32_t)(uint32_t)gpr[4];
        /* [GT6 0229] OFF by default again (GT6_AI_LIGHTS=1 raises): LightCarControl is the LIGHTWEIGHT car control - its update calls
         * every registered car's general step (vtable slot 0x1D8 of GTVehicle::CarObject = func_003D0B54: speed history, stuck count),
         * nothing about lamps, and its size is the race's large_entry_max; raising it changed the game for nothing (no car is ever added
         * in the races seen, day or night). The log lines stay. */
        static const bool raise = [] { const char* e = getenv("GT6_AI_LIGHTS"); return e && *e == '1'; }();
        static uint32_t calls;
        const int32_t used = (raise && asked >= 0 && asked < 4) ? 4 : asked;
        if (++calls <= 40u || (calls % 256u) == 0u)
            fprintf(stderr, "[gt6] carlights: pool asked for %d (CarControl %08X, call %u, caller lr %08X)%s\n", asked, (uint32_t)gpr[3], calls, (uint32_t)lr,
                    used != asked ? ", raised to 4 (GT6_AI_LIGHTS=1)" : ", unchanged");
        if (used != asked) gpr[4] = (uint64_t)(uint32_t)used;
        return;
    }
    if (site == 0x003CBCB8u) {                       /* once per CarControl step: the first 40, then every 600th */
        static uint32_t n;
        if (n < 40u || (n % 600u) == 0u) gt6_ailights_log(vm, (uint32_t)gpr[3]);
        ++n;
    }
}
