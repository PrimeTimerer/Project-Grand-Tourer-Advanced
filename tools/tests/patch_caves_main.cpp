/* [GT6 0213] test_patch_caves.py's harness: runs gt6_patch_caves_site on a scripted context and memory (stdin), prints the registers
 * and the writes. Lines: RESET | W32 a v | W16 a v | W8 a v | R i v | F i double | SW glare|smoke|wheel|aspect v | LOG | SITE a | SNAP a size |
 * END (prints "R i v" for all gpr, "F i v" for f0 f1, "W addr size value" for each logged write). Numbers in hex, doubles in C notation. */
#include "recompiled/ppu_recomp.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
extern "C" {
void stub_init(void); void stub_reset(void);
struct WriteRec { uint32_t addr, size; uint64_t value; };
extern WriteRec g_wlog[]; extern uint32_t g_wlog_n; extern int g_log_on;
extern int g_gt6p_glare_scale_fix, g_gt6p_smoke_scale_fix, g_gt6p_hide_wheel, g_gt6p_aspect;
extern int g_gt6p_chase_rotation, g_gt6p_chase_rot_milli, g_gt6p_roof_rotation, g_gt6p_roof_rot_milli;   /* [GT6 0223] */
int gt6_patch_caves_site(ppu_context* c, uint32_t site);
void gt6_patch_caves_init(void);
}
/* the fake of the game's key finder: the table at 0x01700000 = { name address, record } pairs, 0x20 entries; 0 if the name is not there */
void func_008DE974(ppu_context* c) {
    const uint32_t name = (uint32_t)c->gpr[4];
    uint32_t rec = 0;
    for (uint32_t i = 0; i < 0x20; ++i) if (vm_read32(0x01700000u + 8 * i) == name && name) rec = vm_read32(0x01700000u + 8 * i + 4);
    c->gpr[3] = rec;
    c->gpr[0] = 0x1234; c->gpr[9] = 0x5678; c->gpr[10] = 0x9ABC;   /* the real one clobbers volatiles; the hook restores the whole context */
}
/* [GT6 0223] the fakes of the guest functions the rotation hooks call; test_patch_caves.py's stubs do exactly the same on the interpreter's state.
 *  0xBB8C80 rotation about Y (r3 = matrix, f1 = angle), 0xBB85C4 matrix multiply (r3 = r3 x r4), 0x2D4FF8 reload the mount data (r3, r4 = status, r5):
 *  small deterministic writes + the volatile registers clobbered like a real callee would. */
static uint32_t fbits(double d) { float f = (float)d; uint32_t u; memcpy(&u, &f, 4); return u; }
void func_00BB8C80(ppu_context* c) {
    const uint32_t a = (uint32_t)c->gpr[3];
    vm_write32(a + 0, fbits(c->fpr[1])); vm_write32(a + 4, (uint32_t)(a ^ 0xA5A5A5A5u)); vm_write32(a + 8, 0x11u); vm_write32(a + 12, 0x22u);
    c->gpr[0] = 0x1234; c->gpr[9] = 0x5678; c->gpr[10] = 0x9ABC; c->gpr[11] = 0x1357; c->fpr[0] = 7.5; c->fpr[2] = 8.5; c->fpr[12] = 9.5; c->fpr[13] = 10.5;
}
void func_00BB85C4(ppu_context* c) {
    const uint32_t a = (uint32_t)c->gpr[3], b = (uint32_t)c->gpr[4];
    vm_write32(a, vm_read32(a) * 3u + vm_read32(b)); vm_write32(a + 4, vm_read32(a + 4) ^ vm_read32(b + 4));
    c->gpr[0] = 0x2345; c->gpr[9] = 0x6789; c->gpr[10] = 0x0BCD; c->gpr[11] = 0x2468; c->fpr[0] = 1.5; c->fpr[2] = 2.5; c->fpr[12] = 3.5; c->fpr[13] = 4.5;
}
void func_002D4FF8(ppu_context* c) {
    const uint32_t r3 = (uint32_t)c->gpr[3], r4 = (uint32_t)c->gpr[4], r5 = (uint32_t)c->gpr[5];
    vm_write32(r4 + 0x124, 0x3F000000u ^ (r3 & 0xFFFFu)); vm_write32(r4 + 0x128, r5 ^ 0xC0DEu);
    c->gpr[3] = 0x4242; c->gpr[0] = 0x3456; c->gpr[9] = 0x789A; c->gpr[10] = 0x0CDE; c->fpr[0] = 5.5; c->fpr[11] = 6.5; c->fpr[12] = 11.5; c->fpr[13] = 12.5;
}
int main() {
    stub_init(); stub_reset();
    static ppu_context ctx; memset(&ctx, 0, sizeof ctx);
    gt6_patch_caves_init();      /* reads the environment (nothing set here) and writes no data: every switch is 0 */
    char line[256];
    while (fgets(line, sizeof line, stdin)) {
        char cmd[16]; unsigned long long a = 0, b = 0; double d = 0; cmd[0] = 0;
        if (sscanf(line, "%15s", cmd) < 1) continue;
        if (!strcmp(cmd, "RESET")) { stub_reset(); memset(&ctx, 0, sizeof ctx); g_gt6p_glare_scale_fix = g_gt6p_smoke_scale_fix = g_gt6p_hide_wheel = g_gt6p_aspect = 0; g_gt6p_chase_rotation = g_gt6p_roof_rotation = 0; ctx.cr = 0; ctx.xer = 0; }
        else if (!strcmp(cmd, "W32") && sscanf(line, "%*s %llx %llx", &a, &b) == 2) { uint32_t v = (uint32_t)b; uint32_t s = _byteswap_ulong(v); memcpy(vm_base + a, &s, 4); }
        else if (!strcmp(cmd, "W16") && sscanf(line, "%*s %llx %llx", &a, &b) == 2) { uint16_t s = _byteswap_ushort((uint16_t)b); memcpy(vm_base + a, &s, 2); }
        else if (!strcmp(cmd, "W8") && sscanf(line, "%*s %llx %llx", &a, &b) == 2) vm_base[a] = (uint8_t)b;
        else if (!strcmp(cmd, "R") && sscanf(line, "%*s %llx %llx", &a, &b) == 2) ctx.gpr[a] = b;
        else if (!strcmp(cmd, "F") && sscanf(line, "%*s %llx %lf", &a, &d) == 2) ctx.fpr[a] = d;
        else if (!strcmp(cmd, "SW") && sscanf(line, "%*s %llx %llx", &a, &b) == 2) {
            int* p = a == 0 ? &g_gt6p_glare_scale_fix : a == 1 ? &g_gt6p_smoke_scale_fix : a == 2 ? &g_gt6p_hide_wheel : a == 3 ? &g_gt6p_aspect :
                     a == 4 ? &g_gt6p_chase_rotation : a == 5 ? &g_gt6p_chase_rot_milli : a == 6 ? &g_gt6p_roof_rotation : &g_gt6p_roof_rot_milli; *p = (int)(long long)b; }
        else if (!strcmp(cmd, "CR") && sscanf(line, "%*s %llx", &a) == 1) ctx.cr = (uint32_t)a;
        else if (!strcmp(cmd, "XER") && sscanf(line, "%*s %llx", &a) == 1) ctx.xer = (uint32_t)a;
        else if (!strcmp(cmd, "LOG")) g_log_on = 1;
        else if (!strcmp(cmd, "SITE") && sscanf(line, "%*s %llx", &a) == 1) { if (!gt6_patch_caves_site(&ctx, (uint32_t)a)) printf("NOSITE %llx\n", a); }
        else if (!strcmp(cmd, "SNAP") && sscanf(line, "%*s %llx %llx", &a, &b) == 2) {
            unsigned long long v = b == 4 ? vm_read32(a) : b == 8 ? vm_read64(a) : vm_read16(a); printf("SNAP %llx %llx\n", a, v); }
        else if (!strcmp(cmd, "END")) {
            for (int i = 0; i < 32; ++i) printf("R %d %llx\n", i, (unsigned long long)ctx.gpr[i]);
            for (int i = 0; i < 32; ++i) { union { double d; unsigned long long u; } u0; u0.d = ctx.fpr[i]; printf("F %d %llx\n", i, u0.u); }
            printf("CR %x\n", (unsigned)ctx.cr);
            for (uint32_t i = 0; i < g_wlog_n; ++i) printf("W %x %u %llx\n", g_wlog[i].addr, g_wlog[i].size, (unsigned long long)g_wlog[i].value);
            printf("DONE\n"); fflush(stdout);
        }
    }
    return 0;
}
