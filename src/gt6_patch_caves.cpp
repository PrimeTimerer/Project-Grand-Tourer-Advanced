/* [GT6 0213] AlexHaust's RPCS3 patches for BCES01893 1.22 whose code caves the lifted PPU code cannot run, done by hand.
 *
 * A cave of an RPCS3 patch replaces one instruction by a jump to new code that does the instruction's work and more. Here each cave
 * is a hook of the lifted code (tools\trainer_post_lift.py binds trainer\native_bindings.json's sites: gt6_trainer_after(ctx, site)
 * runs right AFTER the statement of that instruction, gt6_trainer.cpp hands the site to gt6_patch_caves_site below) that does in C
 * what the cave's PowerPC instructions do, on the context registers and guest memory. A cave that does something before a `bl` is
 * hooked after the instruction in front of the `bl` (no branch target lies between the two), one that does something after the call
 * after the `bl`. Only AlexHaust's patches are ported (facts used, no code of anyone else); the patch file stays read only.
 * Public code: every part of this file is in the public build too.
 *
 *   Bloom/Glare Resolution Scale Fix   g_gt6p_glare_scale_fix   GT6_PATCH_GLARE_SCALE_FIX   0x008C9900 `fmr f0,f11` + new glare blur shaders
 *   Smoke and Dust Resolution Scale Fix g_gt6p_smoke_scale_fix  GT6_PATCH_SMOKE_SCALE_FIX   size table, factor tables, sampler, 3 calls of func_004D6088
 *   Disable Steering Wheel Rendering   g_gt6p_hide_wheel        GT6_PATCH_HIDE_WHEEL=1      two key-matrix calls, the display update's key copy,
 *                                                                                           the model job's call at LS 0x1E6BC ([GT6 0225], a lifted SPU hook)
 *   Aspect Ratio                       g_gt6p_aspect (x 1000)   GT6_PATCH_ASPECT=21:9       the aspect getter 0x008A615C + the present's fit
 *   Camera Rotation in Chase View      g_gt6p_chase_rotation    GT6_PATCH_CHASE_ROTATION=1  [GT6 0223] 0x002F9C1C (the cave before the BackView call) + 0x002FBD58
 *   Camera Rotation in Roof/Hood View  g_gt6p_roof_rotation     GT6_PATCH_ROOF_ROTATION=1   [GT6 0223] 0x002F6860 (SideViewMountCamera)
 * The two scale fixes are on by themselves when the port renders at a real resolution (gt6_real_res() > 0, like the auto exposure fix
 * of [GT6 0214]); GT6_PATCH_<NAME>=0 / =1 decides each explicitly, GT6_PATCH_SCALE_FIXES=0 keeps both automatic ones off.
 * The data words of the patches (shader code, tables) come from gt6_patch_caves_data.inc (tools\gen_patch_caves_data.py); they are
 * written when a switch is on and the game's own bytes put back when it goes off (gt6_patch_caves_sync(), for the F2 menu). */
#include "recompiled/ppu_recomp.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "gt6_upscale_cam_0220.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" int gt6_real_res(void);                      /* main.cpp: 0 = off, 1 / 2 / 3 = 1080p / 1440p / 4K real resolution */
extern "C" int rsx_live_draw_present_aspect_milli;      /* rsx_live_draw.c (aspect_present.diff): the present's picture shape x 1000, 0 = the picture's own */
extern "C" int rsx_live_draw_client_aspect_milli(void); /* rsx_live_draw.c: current window client area aspect x 1000 */

extern "C" {
int g_gt6p_glare_scale_fix = 0;
int g_gt6p_smoke_scale_fix = 0;
int g_gt6p_hide_wheel = 0;
int g_gt6p_aspect = 0;          /* the target aspect x 1000 (21:9 = 2333, 16:9 = 1778); 0 = off */
int g_gt6p_chase_rotation = 0;  /* [GT6 0223] Camera Rotation in Chase View: look left / right turns the chase camera round the car */
int g_gt6p_chase_rot_milli = -2000;   /* the patch's "Rotation" x 1000: -2000 = 360 (the patch's default), 2000 = 360 reversed, -1500 = 270, -1000 = 180 */
int g_gt6p_roof_rotation = 0;   /* Camera Rotation in Roof/Hood View */
int g_gt6p_roof_rot_milli = -1000;    /* the same values; the patch's default for this view is -1000 */
void gt6_patch_caves_init(void);
void gt6_patch_caves_sync(void);
int gt6_patch_caves_site(ppu_context* c, uint32_t site);
}

#include "gt6_patch_caves_data.inc"

namespace {
/* A guest address that is mapped (the kernel's copy routine fails for memory that is not there instead of faulting), as gt6_trainer.cpp does */
bool probe(uint32_t a) {
    uint8_t b; SIZE_T n = 0;
    return ReadProcessMemory(GetCurrentProcess(), vm_base + a, &b, 1, &n) && n == 1;
}
bool mapped(uint32_t a, uint32_t size) { return a >= 0x10000u && a < 0xE0000000u && probe(a) && probe(a + size - 1); }

struct Group {
    const PatchWord* words; size_t n; int* sw; bool applied;
    std::vector<uint32_t> orig;     /* the game's own values, taken before the first write */
};
Group g_groups[2] = {
    { k_glare_data, sizeof k_glare_data / sizeof k_glare_data[0], &g_gt6p_glare_scale_fix, false, {} },
    { k_smoke_data, sizeof k_smoke_data / sizeof k_smoke_data[0], &g_gt6p_smoke_scale_fix, false, {} },
};
/* [GT6 0225] The wheel patch's one data word (k_wheel_data: `il $3,0` at 0x0139A6BC, inside the model job module 44ed3fe39dae
 * that is loaded from 0x01380000 to LS 0x4000) is NOT written: it made the module's bytes differ from its lifted code, the image
 * was rejected at every load, the job branched into unlifted code and ended, and the race never finished loading (live2 / live4).
 * The lifted job reads g_gt6p_hide_wheel at that instruction instead (tools\patch_wheel_spu_hook.py). */
static_assert(sizeof k_wheel_data / sizeof k_wheel_data[0] == 1, "the wheel patch's SPU word is done by the lifted hook - check a new one");
std::mutex g_lock;
std::atomic<bool> g_inited{false};

uint32_t get(uint32_t a, uint32_t size) { return size == 4 ? vm_read32(a) : size == 2 ? vm_read16(a) : vm_read8(a); }
void put(uint32_t a, uint32_t v, uint32_t size) { if (size == 4) vm_write32(a, v); else if (size == 2) vm_write16(a, (uint16_t)v); else vm_write8(a, (uint8_t)v); }

/* Written once for a switch that is on, the game's bytes back for one that went off. Called with g_lock. */
void apply_group(Group& g, const char* name) {
    const bool want = *g.sw != 0;
    if (want == g.applied) return;
    if (want) {
        if (g.orig.empty()) { g.orig.resize(g.n); for (size_t i = 0; i < g.n; ++i) g.orig[i] = get(g.words[i].addr, g.words[i].size); }
        for (size_t i = 0; i < g.n; ++i) put(g.words[i].addr, g.words[i].value, g.words[i].size);
    } else {
        for (size_t i = 0; i < g.n; ++i) put(g.words[i].addr, g.orig[i], g.words[i].size);
    }
    g.applied = want;
    fprintf(stderr, "[gt6-patch] %s: %zu data words %s\n", name, g.n, want ? "written" : "put back");
}

/* GT6_PATCH_<NAME>: 1 / 0 decide; unset = by the real resolution unless GT6_PATCH_SCALE_FIXES=0 */
int scale_switch(const char* env, const char* title) {
    const char* e = getenv(env);
    if (e && *e) return *e == '1';
    const char* all = getenv("GT6_PATCH_SCALE_FIXES");
    if (!(all && *all == '0') && gt6_real_res() > 0) {
        fprintf(stderr, "[gt6-patch] %s=1 by the real resolution (%d)  \"%s\" (AlexHaust)\n", env, gt6_real_res(), title);
        return 1;
    }
    return 0;
}

/* "21:9", "2.333" or a value x 1000 (2333) -> x 1000; 0 = off / not understood */
int parse_aspect(const char* s) {
    if (!s || !*s) return 0;
    double v = 0.0;
    const char* colon = strchr(s, ':');
    if (colon) { const double a = atof(s), b = atof(colon + 1); v = b > 0.0 ? a / b : 0.0; }
    else { v = atof(s); if (v >= 100.0) v /= 1000.0; }
    if (v < 1.0 || v > 6.0) return 0;
    return (int)(v * 1000.0 + 0.5);
}

void init_locked() {
    if (g_inited.load(std::memory_order_relaxed)) return;
    g_gt6p_glare_scale_fix = scale_switch("GT6_PATCH_GLARE_SCALE_FIX", "Bloom/Glare Resolution Scale Fix");
    g_gt6p_smoke_scale_fix = scale_switch("GT6_PATCH_SMOKE_SCALE_FIX", "Smoke and Dust Resolution Scale Fix");
    const char* w = getenv("GT6_PATCH_HIDE_WHEEL");
    g_gt6p_hide_wheel = (w && *w == '1') ? 1 : 0;
    const char* a = getenv("GT6_PATCH_ASPECT");
    g_gt6p_aspect = parse_aspect(a);
    if (a && *a && !g_gt6p_aspect) fprintf(stderr, "[gt6-patch] GT6_PATCH_ASPECT=%s not understood (21:9, 2.333 or 2333): off\n", a);
    {   /* [GT6 0223] the two rotation patches: GT6_PATCH_<..>_ROTATION=1 and GT6_PATCH_<..>_ROTATION_VALUE (-2, 2, -1.5, -1; default -2 chase / -1 roof) */
        const char* c1 = getenv("GT6_PATCH_CHASE_ROTATION");
        const char* r1 = getenv("GT6_PATCH_ROOF_ROTATION");
        g_gt6p_chase_rotation = (c1 && *c1 == '1') ? 1 : 0;
        g_gt6p_roof_rotation = (r1 && *r1 == '1') ? 1 : 0;
        const char* cv = getenv("GT6_PATCH_CHASE_ROTATION_VALUE");
        const char* rv = getenv("GT6_PATCH_ROOF_ROTATION_VALUE");
        if (cv && *cv) { const double v = atof(cv); if (std::isfinite(v) && v >= -4.0 && v <= 4.0) g_gt6p_chase_rot_milli = (int)std::lround(v * 1000.0); }
        if (rv && *rv) { const double v = atof(rv); if (std::isfinite(v) && v >= -4.0 && v <= 4.0) g_gt6p_roof_rot_milli = (int)std::lround(v * 1000.0); }
        if (g_gt6p_chase_rotation) fprintf(stderr, "[gt6-patch] GT6_PATCH_CHASE_ROTATION=1 (%d/1000)  \"Camera Rotation in Chase View\" (AlexHaust)\n", g_gt6p_chase_rot_milli);
        if (g_gt6p_roof_rotation) fprintf(stderr, "[gt6-patch] GT6_PATCH_ROOF_ROTATION=1 (%d/1000)  \"Camera Rotation in Roof/Hood View\" (AlexHaust)\n", g_gt6p_roof_rot_milli);
    }
    if (g_gt6p_hide_wheel) fprintf(stderr, "[gt6-patch] GT6_PATCH_HIDE_WHEEL=1  \"Disable Steering Wheel Rendering\" (AlexHaust): key-matrix caves + the model job's lifted call (no data word)\n");
    if (g_gt6p_aspect) fprintf(stderr, "[gt6-patch] GT6_PATCH_ASPECT=%d/1000  \"Aspect Ratio\" (AlexHaust): HUD and menus keep their 16:9 layout\n", g_gt6p_aspect);
    rsx_live_draw_present_aspect_milli = g_gt6p_aspect;
    apply_group(g_groups[0], "Bloom/Glare Resolution Scale Fix");
    apply_group(g_groups[1], "Smoke and Dust Resolution Scale Fix");
    g_inited.store(true, std::memory_order_release);
}

/* ---- Bloom/Glare Resolution Scale Fix: the cave replaces `fmr f0,f11` (0x008C9900, the end of the glare levels' size loop):
 *      fmr f0,f11 ; addi r8,r8,2 ; rlwinm r8,r8,0,0,29 ; addi r10,r10,2 ; rlwinm r10,r10,0,0,29
 *      = the width and the height of the level (r8, r10): +2, then down to a multiple of 4 (the 32-bit result, upper half 0). */
void glare_site(ppu_context* c) {
    gt6_upscale_capture_camera_prio_0220(vm_base, ppu_vm_size, 1);
    if (!g_gt6p_glare_scale_fix) return;
    c->gpr[8]  = (uint32_t)(c->gpr[8]  + 2) & 0xFFFFFFFCu;
    c->gpr[10] = (uint32_t)(c->gpr[10] + 2) & 0xFFFFFFFCu;
}

/* ---- Smoke and Dust Resolution Scale Fix.
 *  size table: `lis r9,0x164 ; addi r9,r9,0x2200` (0x004D6634 / 0x004D6638 and 0x004D67B4 / 0x004D67BC) read the table at 0x0164220E; the
 *  patch makes them `lis r9,0x155 ; addi r9,r9,0xAF2`: r9 = 0x01550AF2 (+ 0xE = the copy at 0x01550B00, data from the .inc). The hook is after the addi.
 *  sampler: `li r5,1` -> `li r5,2` at 0x004E4D34 / 0x004E4D48 (colorMapNearest min / mag filter linear).
 *  the three calls of the smoke renderer func_004D6088 (0x00044838, 0x00215A48, 0x004D0418): before the call, if X = [[r4]+8] has a work
 *  depth surface W = [X+0x30] with pitch [W+0x30] = 0x1000 and CONTROL3 [W+0x84] = 0x00101000, the call sees pitch 0xC00 and CONTROL3 - 0x400
 *  (768 pixel rows for the 720 x 540 levels); afterwards the stock values are put back. The pre part is hooked after the instruction in front
 *  of the bl (0x00044834, 0x00215A44, 0x004D0414), the post part after the bl. The cave also leaves r0 / r9 / r10 as it computed them
 *  (volatile registers; copied so the callee sees what it saw under RPCS3). */
struct SmokeSave { uint32_t surf, pitch, ctl3; };
thread_local SmokeSave t_smoke[4];
thread_local int t_smoke_n = 0;

void smoke_pre(ppu_context* c) {
    if (!g_gt6p_smoke_scale_fix) return;
    if (t_smoke_n >= 4) return;
    SmokeSave s{0, 0, 0};
    uint64_t r9 = 0, r10 = c->gpr[10], r0 = c->gpr[0];
    const uint32_t arg2 = (uint32_t)c->gpr[4];
    do {
        if (!mapped(arg2, 4)) { r9 = c->gpr[9]; break; }
        r9 = vm_read32(arg2);                                   /* lwz r9,0(r4) */
        if (!mapped((uint32_t)r9 + 8, 4)) break;                /* (not the game's case: its renderer reads the same) */
        r9 = vm_read32((uint32_t)r9 + 8);                       /* lwz r9,8(r9)  X */
        if (r9 == 0 || !mapped((uint32_t)r9 + 0x30, 4)) break;
        r9 = vm_read32((uint32_t)r9 + 0x30);                    /* lwz r9,0x30(r9)  work depth surface */
        if (r9 == 0 || !mapped((uint32_t)r9 + 0x30, 0x58)) break;
        const uint32_t w = (uint32_t)r9;
        const uint32_t pitch = vm_read32(w + 0x30);
        if (pitch != 0x1000u) break;
        const uint32_t ctl3 = vm_read32(w + 0x84);
        r10 = 0x00101000u;                                      /* lis r10,0x10 ; addi r10,r10,0x1000 */
        if (ctl3 != 0x00101000u) break;
        s.surf = w; s.pitch = pitch; s.ctl3 = ctl3;
        vm_write32(w + 0x30, 0xC00u);                           /* pitch for 768 pixels */
        r0 = (uint64_t)(int64_t)((int64_t)(int32_t)ctl3 - 0x400);
        vm_write32(w + 0x84, (uint32_t)r0);
    } while (0);
    c->gpr[9] = r9; c->gpr[10] = r10;
    if (s.surf) c->gpr[0] = r0;
    t_smoke[t_smoke_n++] = s;
}

void smoke_post(ppu_context*) {
    if (t_smoke_n <= 0) return;                                  /* (popped whatever the switch says now) */
    const SmokeSave s = t_smoke[--t_smoke_n];
    if (!s.surf) return;
    vm_write32(s.surf + 0x30, s.pitch);
    vm_write32(s.surf + 0x84, s.ctl3);
}

void smoke_site(ppu_context* c, uint32_t site) {
    switch (site) {
    case 0x004D6638: case 0x004D67BC:
        if (g_gt6p_smoke_scale_fix) c->gpr[9] = 0x01550AF2u;
        break;
    case 0x004E4D34: case 0x004E4D48:
        if (g_gt6p_smoke_scale_fix) c->gpr[5] = 2;
        break;
    case 0x00044834: case 0x00215A44: case 0x004D0414: smoke_pre(c); break;
    case 0x00044838: case 0x00215A48: case 0x004D0418: smoke_post(c); break;
    }
}

/* ---- Disable Steering Wheel Rendering.
 *  Cave 1 / 2 (0x003E1E94, 0x003E1ABC: `bl 0x8DF57C`, key records -> external matrices; r3 model, r4 external matrices (= r30), r5 joint records):
 *  after that call, for each of the keys "steering", "shift_P_L", "clutch_P_L", "shift_P_R", "clutch_P_R" (name strings at 0x0113A240 / 220 / 230 / 200 / 210)
 *  rec = func_008DE974(model, name) (key record, 0 if none); if rec != 0 and idx = (int16)[rec+0xA] >= 0, the matrix at (r30 + 48 * idx) becomes
 *  scale 0.00001 (0x37270000) on the diagonal, 0 elsewhere, translation = the joint record's position: [joint + 0x10 / 0x14 / 0x18], where
 *  joint = r5 + 0x20 * ((rec - [model+0x9C]) / 0x80) - the key shrunk to a point at its own place. r5 is gone after the call, so it is taken
 *  after the instruction in front of the bl (0x003E1E90, 0x003E1AB8; r5 is the call's argument there) and kept per thread.
 *  Cave 3 (0x0044DD5C `bl 0x3C6840` in the display update's key copy loop): if (int8)[r27+4] * 0x48 == r31 (the steering entry) r5 -= 0x20
 *  (the entry's rest rotation, not the posed one); hooked after the `rldicl r5,r5,0,32` in front of the bl (0x0044DD58). */
thread_local uint64_t t_wheel_r5 = 0;
const uint32_t k_wheel_keys[5] = { 0x0113A240u, 0x0113A220u, 0x0113A230u, 0x0113A200u, 0x0113A210u };

uint32_t key_record(ppu_context* c, uint32_t model, uint32_t name) {
    const ppu_context saved = *c;                               /* the caller's code goes on from here as if nothing had been called */
    void (*const pending)(void*) = g_trampoline_fn;
    g_trampoline_fn = nullptr;
    c->gpr[1] = saved.gpr[1] - 0x100;                           /* the cave's own frame (stdu r1,-0x80) and room for the callee's */
    c->gpr[3] = model; c->gpr[4] = name;
    c->lr = saved.lr;
    func_008DE974(c);
    while (g_trampoline_fn) { void (*const tf)(void*) = g_trampoline_fn; g_trampoline_fn = nullptr; tf((void*)c); }
    const uint32_t rec = (uint32_t)c->gpr[3];
    *c = saved;
    g_trampoline_fn = pending;
    return rec;
}

void wheel_after_call(ppu_context* c) {
    if (!g_gt6p_hide_wheel) return;
    const uint32_t model = (uint32_t)c->gpr[31];
    const uint64_t extm = c->gpr[30], joints = t_wheel_r5;
    if (!mapped(model, 0xA0)) return;
    for (const uint32_t name : k_wheel_keys) {
        const uint32_t rec = key_record(c, model, name);
        if (!rec || !mapped(rec, 0x10)) continue;                       /* no such key */
        const int64_t idx = (int16_t)vm_read16(rec + 0xA);              /* lha r9,0xa(r3): external matrix index */
        if (idx < 0) continue;
        const uint32_t keys = vm_read32(model + 0x9C);                  /* lwz r0,0x9c(r31) */
        const uint32_t k4 = ((uint32_t)((uint64_t)rec - keys)) >> 2;    /* subf, srwi 2: 0x20 * key */
        const uint32_t joint = (uint32_t)((uint64_t)k4 + joints);       /* add r10,r10,r0 ; clrldi 32 */
        const uint32_t m = (uint32_t)((uint64_t)(idx * 48) + extm);     /* mulli r9,r9,48 ; add r9,r9,r30 ; clrldi 32 */
        if (!mapped(joint, 0x1C) || !mapped(m, 0x30)) continue;
        const uint32_t px = vm_read32(joint + 0x10), py = vm_read32(joint + 0x14), pz = vm_read32(joint + 0x18);
        const uint32_t s = 0x37270000u;
        vm_write32(m + 0x00, s);  vm_write32(m + 0x04, 0); vm_write32(m + 0x08, 0);  vm_write32(m + 0x0C, px);
        vm_write32(m + 0x10, 0);  vm_write32(m + 0x14, s); vm_write32(m + 0x18, 0);  vm_write32(m + 0x1C, py);
        vm_write32(m + 0x20, 0);  vm_write32(m + 0x24, 0); vm_write32(m + 0x28, s);  vm_write32(m + 0x2C, pz);
    }
}

void wheel_site(ppu_context* c, uint32_t site) {
    switch (site) {
    case 0x003E1E90: case 0x003E1AB8: t_wheel_r5 = c->gpr[5]; break;
    case 0x003E1E94: case 0x003E1ABC: wheel_after_call(c); break;
    case 0x0044DD58:
        if (!g_gt6p_hide_wheel) break;
        { const int64_t r0 = (int64_t)(int8_t)vm_read8((uint32_t)c->gpr[27] + 4) * 0x48;      /* lbz, extsb, mulli */
          c->gpr[0] = (uint64_t)r0;
          if ((int32_t)r0 == (int32_t)c->gpr[31]) c->gpr[5] -= 0x20; }                          /* cmpw ; bne ; addi r5,r5,-0x20 */
        break;
    }
}

/* ---- Aspect Ratio: the cave after `ld r0,0x80(r1)` in the aspect getter func_008A6144 (0x008A615C, f1 = the answer of func_008FF168):
 *  if 1.70 <= f1 <= 1.85 (a 16:9 answer; the compares are fcmpu: an unordered f1 counts as inside) f1 = the chosen aspect.
 *  The patch also needs "Stretch To Display Area": the picture is squeezed into the 16:9 buffer and has to fill the window - the present
 *  fits the picture into the target shape (rsx_live_draw_present_aspect_milli, aspect_present.diff). */
void aspect_site(ppu_context* c) {
    int milli = g_gt6p_aspect;
    const int cli = rsx_live_draw_client_aspect_milli();
    if (milli == 2333 && cli >= 2320 && cli <= 2420) milli = cli;
    else if (milli == 3556 && cli >= 3500 && cli <= 3600) milli = cli;
    if (rsx_live_draw_present_aspect_milli != milli) rsx_live_draw_present_aspect_milli = milli;
    if (!milli) return;
    const double f1 = c->fpr[1], lo = (double)1.70f, hi = (double)1.85f;
    if (!(f1 < lo) && !(f1 > hi)) c->fpr[1] = (double)(float)((double)milli / 1000.0);
}

/* ---- [GT6 0223] Camera Rotation in Chase View / Roof-Hood View (AlexHaust, BCES01893 1.22).
 *  The patch's "Rotation" and threshold floats (0x015508A0 / A4, 0x015508C0 / C4 in the patch's own data) are host values here: the
 *  multiplier is g_gt6p_chase_rot_milli / g_gt6p_roof_rot_milli / 1000 as a float, the threshold the float 1.5705 (just under pi/2: the look
 *  BUTTONS give exactly +-90 degrees and stay a fixed 90, only the stick's smaller angles are scaled).
 *  Chase: 0x002FBD14 `mr r3,r25` -> `b 0x2fbd3c` (no side view camera in the chain) and 0x002FBD58 `mr r4,r26` -> `mr r4,r27` (the next camera
 *    attaches to the BackView camera): the branch cannot be made from a hook after a statement, so the lifted code still builds the side view
 *    camera object (alloc 0x14 + func_002F5640: its constructor only stores the vtable, the parent and flags, nothing is registered - checked)
 *    and the hook after 0x002FBD58 sets r4 = r27, so the object is never linked (20 bytes of the game heap per camera chain build are left over).
 *    The cave at 0x002F9C20 replaces `bl 0x2f9750` (RoadCollisionCamera2: r3 this, r4 = r29 status, r5 = r26 BackView, r6 = r27): it runs just
 *    before it, hooked after the `std r0,0x100(r1)` in front of the bl (site 0x002F9C1C), on the context itself, with the cave's own instructions:
 *    stdu r1,-0xC0(r1) ; std r3,0xB0(r1) ; li r0,0 ; stw r0,0x1C8(r29) (side view off, the car stays drawn) ; f1 = [r26+0x100] the look angle ;
 *    f0 = multiplier ; f13 = threshold ; f12 = |f1| ; if |f1| < threshold f1 *= f0 (fmuls) ; f1 = -f1 ; r3 = r1+0x70 ; bl 0xBB8C80 (rotation about
 *    Y, f1 = angle, r3 = the matrix) ; r3 = r26+0x40 (BackView matrix) ; r4 = r1+0x70 ; bl 0xBB85C4 (matrix multiply) ; ld r3,0xB0(r1) ;
 *    addi r1,r1,0xC0 ; r4 = r29 ; r5 = r26 ; r6 = r27 ; then the original call (the lifted statement after the hook).
 *  Roof / hood: 0x002F6860 `clrldi r29,r5,32` in func_002F6820 (SideViewMountCamera update: r3 this, r4 = r27, r5 = r31 status) is followed by the
 *    cave's 25 instructions; every branch of it leads to its last `nop` (the stock continuation); the active path ends with cr7 = (f13 == f13) = equal
 *    and f13 = 0 so the stock side view checks are skipped. The reload of the mount data is a call of func_002D4FF8 made from the hook. */
float f32(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
uint32_t u32(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
uint32_t fcmpu_cr(double a, double b) { return (a != a || b != b) ? 1u : (a < b) ? 8u : (a > b) ? 4u : 2u; }
void set_cr(ppu_context* c, int field, uint32_t v) { const int sh = (7 - field) * 4; c->cr = (c->cr & ~(0xFu << sh)) | (v << sh); }
const float k_rot_threshold = 1.5705f;

/* a guest function called from a hook on the live context (the registers stay as the callee leaves them, as in the cave) */
void call_guest(ppu_context* c, void (*fn)(ppu_context*), uint32_t lr) {
    void (*const pending)(void*) = g_trampoline_fn;
    g_trampoline_fn = nullptr;
    c->lr = lr;
    fn(c);
    while (g_trampoline_fn) { void (*const tf)(void*) = g_trampoline_fn; g_trampoline_fn = nullptr; tf((void*)c); }
    g_trampoline_fn = pending;
}

void chase_cave(ppu_context* c) {
    if (!g_gt6p_chase_rotation) return;
    const uint32_t r26 = (uint32_t)c->gpr[26], r29 = (uint32_t)c->gpr[29];
    if (!mapped(r26 + 0x100, 4) || !mapped(r26 + 0x40, 0x30) || !mapped(r29 + 0x1C8, 4)) return;      /* not a camera: the stock call */
    const float mult = (float)g_gt6p_chase_rot_milli / 1000.0f;
    const uint64_t sp = c->gpr[1] - 0xC0;
    vm_write64(sp, c->gpr[1]);                                  /* stdu r1,-0xC0(r1) */
    c->gpr[1] = sp;
    vm_write64(sp + 0xB0, c->gpr[3]);                           /* std r3,0xB0(r1) */
    c->gpr[0] = 0;                                              /* li r0,0 */
    vm_write32(r29 + 0x1C8, 0);                                 /* stw r0,0x1C8(r29) */
    double f1 = (double)f32(vm_read32(r26 + 0x100));            /* lfs f1,0x100(r26) */
    c->gpr[9] = 0x01550000;                                     /* lis r9,0x155 */
    const double f0 = (double)mult, f13 = (double)k_rot_threshold;
    const double f12 = std::fabs(f1);                           /* fabs f12,f1 */
    const uint32_t cr7 = fcmpu_cr(f12, f13);                    /* fcmpu cr7,f12,f13 */
    set_cr(c, 7, cr7);
    if (cr7 & 8u) f1 = (double)(float)(f1 * f0);                /* bge cr7,+8 ; fmuls f1,f1,f0 */
    f1 = -f1;                                                   /* fneg f1,f1 */
    c->fpr[0] = f0; c->fpr[12] = f12; c->fpr[13] = f13; c->fpr[1] = f1;
    c->gpr[3] = sp + 0x70;                                      /* addi r3,r1,0x70 */
    call_guest(c, func_00BB8C80, 0x002F9C20);                   /* bl 0xBB8C80: rotation about Y */
    c->gpr[3] = (uint64_t)r26 + 0x40;                           /* addi r3,r26,0x40 */
    c->gpr[4] = sp + 0x70;                                      /* addi r4,r1,0x70 */
    call_guest(c, func_00BB85C4, 0x002F9C20);                   /* bl 0xBB85C4: BackView matrix = BackView x rotation */
    c->gpr[3] = vm_read64(c->gpr[1] + 0xB0);                    /* ld r3,0xB0(r1) */
    c->gpr[1] = c->gpr[1] + 0xC0;                               /* addi r1,r1,0xC0 */
    c->gpr[4] = c->gpr[29]; c->gpr[5] = c->gpr[26]; c->gpr[6] = c->gpr[27];
}

void roof_cave(ppu_context* c) {
    if (!g_gt6p_roof_rotation) return;
    const uint32_t r27 = (uint32_t)c->gpr[27], r30 = (uint32_t)c->gpr[30], r31 = (uint32_t)c->gpr[31];
    if (!mapped(r27 + 0x1C0, 12) || !mapped(r31 + 0x100, 0x28) || !mapped(r30 + 0xC, 4)) return;     /* not the camera: stock */
    const float mult = (float)g_gt6p_roof_rot_milli / 1000.0f;
    uint64_t r9 = vm_read32(r27 + 0x1C0);                       /* lwz r9,0x1C0(r27): camera type */
    r9 = (uint64_t)((int64_t)r9 + -5);                          /* addi r9,r9,-5 */
    {   const uint32_t a = (uint32_t)r9;                        /* cmplwi cr6,r9,1 */
        set_cr(c, 6, (a < 1u ? 8u : a > 1u ? 4u : 2u) | (uint32_t)((c->xer >> 31) & 1u));
        c->gpr[9] = r9;
        if (a > 1u) return;                                     /* bgt cr6: other view, stock */ }
    if (c->cr & 2u) return;                                     /* beq cr7: no look angle, stock */
    c->gpr[9] = 0x01550000;                                     /* lis r9,0x155 */
    const double thr = (double)k_rot_threshold;
    c->fpr[12] = thr;                                           /* lfs f12,0x8C4(r9) */
    c->fpr[11] = std::fabs(c->fpr[13]);                         /* fabs f11,f13 */
    const uint32_t cr6 = fcmpu_cr(c->fpr[11], thr);             /* fcmpu cr6,f11,f12 */
    set_cr(c, 6, cr6);
    if (!(cr6 & 8u)) return;                                    /* bge cr6: look button, stock */
    c->gpr[3] = vm_read32(r30 + 0xC);                           /* lwz r3,0xC(r30): car info */
    c->gpr[4] = c->gpr[29];                                     /* mr r4,r29 */
    c->gpr[5] = vm_read32(r27 + 0x1C0);                         /* lwz r5,0x1C0(r27): mount id */
    call_guest(c, func_002D4FF8, 0x002F6860);                   /* bl 0x2D4FF8: reload the mount data (the yaw does not add up) */
    c->gpr[9] = 0x01550000;
    const float f0 = mult;                                      /* lfs f0,0x8C0(r9) */
    const float f12 = f32(vm_read32(r31 + 0x100));              /* lfs f12,0x100(r31): look angle */
    const float f13 = f32(vm_read32(r31 + 0x124));              /* lfs f13,0x124(r31): mount yaw */
    const float yaw = fmaf(f12, f0, f13);                       /* fmadds f13,f12,f0,f13 */
    vm_write32(r31 + 0x124, u32(yaw));                          /* stfs f13,0x124(r31) */
    c->fpr[0] = (double)f0; c->fpr[12] = (double)f12;
    c->gpr[0] = 0;                                              /* li r0,0 */
    vm_write32(r27 + 0x1C8, 0);                                 /* stw r0,0x1C8(r27): side view off */
    const float z = yaw - yaw;                                  /* fsubs f13,f13,f13 */
    c->fpr[13] = (double)z;
    set_cr(c, 7, fcmpu_cr((double)z, (double)z));               /* fcmpu cr7,f13,f13: equal, the side view checks are skipped */
}

void rotation_site(ppu_context* c, uint32_t site) {
    switch (site) {
    case 0x002F9C1C: chase_cave(c); break;
    case 0x002FBD58: if (g_gt6p_chase_rotation) c->gpr[4] = c->gpr[27]; break;     /* mr r4,r27 (was mr r4,r26) */
    case 0x002F6860: roof_cave(c); break;
    }
}
}  // namespace

extern "C" void gt6_patch_caves_init(void) {
    std::lock_guard<std::mutex> lk(g_lock);
    init_locked();
}

/* The F2 menu sets the g_gt6p_* switches and calls this: data words written or put back, the present's shape follows the aspect. */
extern "C" void gt6_patch_caves_sync(void) {
    std::lock_guard<std::mutex> lk(g_lock);
    init_locked();
    apply_group(g_groups[0], "Bloom/Glare Resolution Scale Fix");
    apply_group(g_groups[1], "Smoke and Dust Resolution Scale Fix");
    rsx_live_draw_present_aspect_milli = g_gt6p_aspect;
}

/* From gt6_trainer_after: 1 = the site is one of these caves' */
extern "C" int gt6_patch_caves_site(ppu_context* c, uint32_t site) {
    switch (site) {
    case 0x008C9900: case 0x004D6638: case 0x004D67BC: case 0x004E4D34: case 0x004E4D48:
    case 0x00044834: case 0x00044838: case 0x00215A44: case 0x00215A48: case 0x004D0414: case 0x004D0418:
    case 0x003E1E90: case 0x003E1E94: case 0x003E1AB8: case 0x003E1ABC: case 0x0044DD58:
    case 0x008A615C:
    case 0x002F9C1C: case 0x002FBD58: case 0x002F6860:
        break;
    default:
        return 0;
    }
    if (!c) return 1;
    if (!g_inited.load(std::memory_order_acquire)) gt6_patch_caves_init();
    switch (site) {
    case 0x008C9900: glare_site(c); break;
    case 0x008A615C: aspect_site(c); break;
    case 0x002F9C1C: case 0x002FBD58: case 0x002F6860: rotation_site(c, site); break;
    case 0x003E1E90: case 0x003E1E94: case 0x003E1AB8: case 0x003E1ABC: case 0x0044DD58: wheel_site(c, site); break;
    default: smoke_site(c, site); break;
    }
    return 1;
}
