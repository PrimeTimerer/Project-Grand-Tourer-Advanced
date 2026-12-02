/* [GT6 0213] test_patch_caves.py: a flat 32 MB guest memory (big endian) for gt6_patch_caves.cpp, the guest-memory calls the lifted header
 * would route out of line, and a log of the writes. No game code. */
#include <windows.h>
#include <cstdint>
#include <cstring>
extern "C" {
uint8_t* vm_base = nullptr;
int vm_inline_ok = 0, vm_inline_st_ok = 0;
uint32_t ppu_vm_size = 0x02000000u, ppu_hle_inject_base = 0xFFFF0000u, g_barrier_sync_watch = 0, g_null_sweep_hi = 0;
const unsigned char* g_spu_coh_bits = nullptr;
thread_local void (*g_trampoline_fn)(void*) = nullptr;
struct WriteRec { uint32_t addr, size; uint64_t value; };
WriteRec g_wlog[65536]; uint32_t g_wlog_n = 0; int g_log_on = 0;
static void note(uint32_t a, uint32_t s, uint64_t v) { if (g_log_on && g_wlog_n < 65536) g_wlog[g_wlog_n++] = {a, s, v}; }
void stub_init(void) { if (!vm_base) vm_base = (uint8_t*)VirtualAlloc(nullptr, 0x02000000u, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }
void stub_reset(void) { memset(vm_base, 0, 0x02000000u); g_wlog_n = 0; g_log_on = 0; }
uint8_t vm_read8(uint64_t a) { return vm_base[(uint32_t)a]; }
uint16_t vm_read16(uint64_t a) { uint16_t v; memcpy(&v, vm_base + (uint32_t)a, 2); return _byteswap_ushort(v); }
uint32_t vm_read32(uint64_t a) { uint32_t v; memcpy(&v, vm_base + (uint32_t)a, 4); return _byteswap_ulong(v); }
uint64_t vm_read64(uint64_t a) { uint64_t v; memcpy(&v, vm_base + (uint32_t)a, 8); return _byteswap_uint64(v); }
void vm_write8(uint64_t a, uint8_t v) { vm_base[(uint32_t)a] = v; note((uint32_t)a, 1, v); }
void vm_write16(uint64_t a, uint16_t v) { uint16_t b = _byteswap_ushort(v); memcpy(vm_base + (uint32_t)a, &b, 2); note((uint32_t)a, 2, v); }
void vm_write32(uint64_t a, uint32_t v) { uint32_t b = _byteswap_ulong(v); memcpy(vm_base + (uint32_t)a, &b, 4); note((uint32_t)a, 4, v); }
void vm_write64(uint64_t a, uint64_t v) { uint64_t b = _byteswap_uint64(v); memcpy(vm_base + (uint32_t)a, &b, 8); note((uint32_t)a, 8, v); }
int gt6_real_res(void) { return 0; }
int rsx_live_draw_present_aspect_milli = 0;
}
