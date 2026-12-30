/*
 * GT6 native port -- host runner (ps3recomp project).
 *
 * Boots the lifted EMAIN (Gran Turismo 6, BCES01893 1.22) through the ps3recomp
 * PPU scaffold: flat guest VM, ELF load, lifted function table, HLE handlers,
 * frame clock, entry dispatch.
 *
 * The host parts are the generic ones of the Sakatsuku port's main.cpp
 * (PS3Recomp_StarterKit\host\MAIN_CPP_MAP.md, first table): write-watch guest
 * memory, live-draw init, present on flip, vblank on its own timer thread,
 * frame clock, freeze watchdog. Game-specific code lives in stubs.cpp and gt6_*.
 *
 *   GT6Recomp.exe <EMAIN.ELF>
 *   PS3_VFS_ROOT   host dir that holds PS3_GAME (the disc)
 *   PS3_HDD0_ROOT  host dir that /dev_hdd0 maps to
 *   PS3_DEV_FLASH  host dir that /dev_flash maps to
 *   RSX_LIVE_DRAW=1  live NV4097 -> D3D12 renderer (the working path)
 */

#include <algorithm>
#include <exception>
#include "ppu_recomp.h"
#include "gt6_trainer.h"
#include "rsx_live_draw.h"
#include "gt6_shds_scanner.h"
#include "gt6_upscale_host.h"
#include "gt6_autodetail_0242.h"
#define GT6_PERF_CTX_IMPLEMENTATION
#include "gt6_perf_ctx.h"
#include "gt6_wave2_0186.h"
#include "gt6_perf_0190.h"
#include "gt6_owner_trace_0190.h"
#include "gt6_job_0189.h"
extern "C" void gt6_menu_install(void);
extern "C" void gt6_menu_apply_boot_video_settings(void);

#include "win32_compat.h"
#include "ps3recomp/include/ps3emu/ps3_ftrace.h"
#include "ps3recomp/include/ps3emu/ps3_ab.h"   /* [GT6 0164] the in-run A/B */
#include "ps3recomp/libs/video/cellGcmSys.h"   /* [GT6 0154] cellGcm_kick_stats_take */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <timeapi.h>
#endif

extern "C" {
uint32_t ppu_load_elf(const char* path);      /* ELF -> guest RAM, returns entry OPD */
void     ppu_recomp_register(void);           /* generated: lifted table -> address map */
void     ppu_hle_init(void);                  /* firmware import NID -> HLE handler */
void     ppu_sysprx_register(void);           /* boot-critical CRT */
void     ppu_fs_register(void);               /* cellFs over the real game directory */
void     lv2_init_syscalls(void);             /* the lv2 syscall table */
void     rsx_live_draw_set_present_nowait(int on);
void     rsx_live_draw_set_video_active(int active);
int      ps3_vdec_has_open_decoder(void);
unsigned long long ps3_qpc_us(void);
void     rsx_d3d12_set_present_nowait(int on);
unsigned rsx_d3d12_last_frame_draws(void);
void     ppu_report_guest_lrs(void);          /* every guest thread's lr/r3/sp */
void     ps3_fiber_contexts_report(void);     /* cellFiber.c: active fiber stacks */
extern void (*g_ppu_fs_open_hook)(const char* guest_path);
void     cellfs_check_baked_pdipfs_mod(const char* guest_path);
static void gt6_fs_open_combined_hook(const char* guest_path) {
    cellfs_check_baked_pdipfs_mod(guest_path);
    gt6_perf_ctx_note_fs_path(guest_path);
}
extern "C++" void ps3_sampler_start(void);    /* PS3_SAMPLE profiler; C++ linkage in ppu_loader.cpp */
int      ppu_run(uint32_t entry_opd, uint32_t stack_top);

void     ps3_load_prx_modules(void);          /* stubs.cpp */
void     gt6_install(void);                   /* gt6_host.cpp: syscalls and hooks GT6 needs */

extern const char* ppu_vfs_root;
void     ps3_host_quit(const char* why);
int      ps3_host_quitting(void);
void     ps3_stdio_init(void);

extern uint32_t g_ppu_main_stack_addr;
extern uint32_t g_ppu_main_stack_size;
extern int     g_sys_process_exit_called;
extern int32_t g_sys_process_exit_code;

uint8_t* vm_base = nullptr;
volatile int g_gt6_user_speed = 1;            /* game speed multiplier (overlay keys, later) */
extern uint32_t ppu_vm_size;

typedef void (*ps3_guest_caller_fn)(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                    uint64_t, uint64_t, uint64_t, uint64_t);
extern ps3_guest_caller_fn g_ps3_guest_caller;
uint64_t ppu_guest_call(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                        uint64_t, uint64_t, uint64_t, uint64_t);

void     cellGcmTickVBlank(void);
void     cellGcmTickFlip(void);
int      cellGcm_take_flip_pending(void);
void     cellGcm_rsx_process_fifo(void);
unsigned cellGcm_flip_request_count(void);
void     cellGcm_fifo_kick_wait(unsigned ms);
extern unsigned (*g_ps3_samp_frame_fn)(void); /* runtime/ppu/ppu_loader.cpp: the frame PS3_SAMPLE_MULTI stamps a sample with */
}

/* ---------------------------------------------------------------------------
 * RSX present backend
 * -----------------------------------------------------------------------*/
extern "C" int  rsx_d3d12_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_d3d12_backend_present(void);
extern "C" int  rsx_d3d12_backend_pump_messages(void);

extern "C" int      rsx_live_draw_enabled(void);
extern "C" int      rsx_live_draw_init(void* hwnd, uint32_t w, uint32_t h,
                                       const uint8_t* (*guest_ptr)(void*, uint32_t, uint32_t, uint32_t),
                                       void* user);
extern "C" void     rsx_live_draw_present(uint32_t buffer_id);
extern "C" uint32_t rsx_live_draw_get_last_draws(void);
extern "C" unsigned long long rsx_live_draw_fence_wait_us(unsigned* waits);
extern "C" int g_spu_fix_count;                     /* [GT6 0175] spu_helpers.h (selectany), SPU_FIX_COUNT */
extern "C" volatile long long g_spu_fix_lanes[9];
extern "C" volatile uintptr_t g_spu_fix_ring[4096];   /* [GT6 0180] SPU_FIX_COUNT=2 */
extern "C" int g_spu_ib_count;                        /* [GT6 0186] spu_channels.c, SPU_IB_COUNT=1 */
extern "C" volatile uintptr_t g_spu_ib_ring[4096 * 2];
extern "C" volatile unsigned g_spu_ib_ring_n;
extern "C" int      rsx_null_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" int      rsx_null_backend_pump_messages(void);
extern "C" void*    rsx_null_backend_get_hwnd(void);
extern "C" uint32_t rsx_live_draw_get_frames(void);       /* [GT6 0211] boot caption */
extern "C" double   rsx_live_draw_get_present_fps(void);
extern "C" void     rsx_null_backend_suppress_present(int on);
extern "C" uint32_t cellGcmResolveLocated(int local, uint32_t offset);
extern "C" uint32_t cellGcmResolveIO(uint32_t offset);
extern "C" unsigned cellGcmGetCurrentDisplayBufferId(void);
static int s_rsx_live = 0;   /* live engine selected AND up */

/* (location, offset) -> host memory for the live engine: location 0 is RSX local
 * VRAM, 1 main memory through the IO table. */
static const uint8_t* rsx_live_guest_ptr(void* user, uint32_t location,
                                         uint32_t offset, uint32_t min_bytes)
{
    (void)user;
    if (!vm_base) return nullptr;
    uint32_t ea;
    /* [GT6 0143] RSX local memory is at most 256 MB. An offset beyond it used to be added to the local base all the
     * same and wrapped round the 32 bits into main memory: at the start of the Sierra Time Rally a draw asks for
     * offset 0x809F0000, which became 0x409F0000 - a block of the game's heap that it had given back two minutes
     * earlier - and the drawing thread then waited for good for an answer to a page fault that nobody handles
     * (public issue #16, the second stop after the course's own; gt6_host.cpp names the instruction). Such an
     * offset is no memory of the RSX: the read is refused and the draw goes without that array, as it does for
     * every other address that resolves to nothing.
     * What the game means by it: the offsets seen there (0x80901640, 0x80973390, 0x809E50E0 ...) are ADDRESSES of
     * its heap, in a megabyte it has mapped for the RSX (0x80900000 <-> IO 0x00900000). On the console that heap is
     * at 0x40000000 and the code that turns an address into an offset there assumes so; here the heap is at
     * 0x80000000 and the address came through unchanged. So when the IO table itself says that this very address
     * is what the offset's low 28 bits map to, the address is used: the draw gets the data it was made for. */
    /* GT6_RSX_HEAP_OFFSET=old (a test switch): resolve as before [GT6 0143] - for comparing a scene with and without
     * it (the replay's triangle, [GT6 0145]). How often the heap-address reads happen is said at 1, 10, 100 ... */
    static const bool old_way = []() { const char* e = getenv("GT6_RSX_HEAP_OFFSET"); return e && !strcmp(e, "old"); }();
    static LONG heap_reads;
    const bool beyond_local = offset >= 0x10000000u;
    if (old_way) {
        if (beyond_local) {
            const LONG k = InterlockedIncrement(&heap_reads);
            if (k == 1 || k == 10 || k == 100 || k == 1000 || k == 10000 || k == 100000 || k == 1000000)
                fprintf(stderr, "[gt6] RSX offsets beyond local memory, resolved the old way: %ld so far (location %u offset 0x%08X)\n",
                        (long)k, location, offset);
        }
        if (location == 0) ea = cellGcmResolveLocated(1, offset);
        else { ea = cellGcmResolveIO(offset); if (!ea) ea = cellGcmResolveLocated(0, offset); }
        if (!ea || ea == 0xFFFFFFFFu || (uint64_t)ea + min_bytes > 0x100000000ull) return nullptr;
        return (const uint8_t*)vm_base + ea;
    }
    if (location == 0) {
        ea = beyond_local ? 0u : cellGcmResolveLocated(1, offset);
    } else {
        ea = cellGcmResolveIO(offset);
        if (!ea && beyond_local && cellGcmResolveIO(offset & 0x0FFFFFFFu) == offset) {
            ea = offset;
            const LONG k = InterlockedIncrement(&heap_reads);
            if (k == 1)
                fprintf(stderr, "[gt6] RSX offset 0x%08X is an address of the game's heap that the RSX has mapped: read there "
                                "(the console's heap is at 0x40000000, this one's at 0x80000000)\n", offset);
            else if (k == 10 || k == 100 || k == 1000 || k == 10000 || k == 100000 || k == 1000000)
                fprintf(stderr, "[gt6] RSX heap-address reads: %ld so far\n", (long)k);
        }
        if (!ea) ea = beyond_local ? 0u : cellGcmResolveLocated(0, offset);
    }
    if (!ea && beyond_local) {
        static LONG said;
        if (InterlockedIncrement(&said) <= 8)
            fprintf(stderr, "[gt6] RSX read refused: location %u offset 0x%08X (%u bytes) is not RSX memory (frame %u)\n",
                    location, offset, min_bytes, rsx_live_draw_get_last_draws());
        return nullptr;
    }
    if (!ea || ea == 0xFFFFFFFFu || (uint64_t)ea + min_bytes > 0x100000000ull) return nullptr;
    return (const uint8_t*)vm_base + ea;
}

static unsigned last_draws(void)
{
    return s_rsx_live ? rsx_live_draw_get_last_draws() : rsx_d3d12_last_frame_draws();
}

/* ---------------------------------------------------------------------------
 * Configuration
 * -----------------------------------------------------------------------*/
#define VM_SIZE       0x100010000ull   /* the full 32-bit guest space + a 64K guard */
#define STACK_TOP     0x0FF00000u      /* main-thread stack, below the 0x10000000 segment */
#define STACK_SIZE    0x00100000u
#define WINDOW_WIDTH  1280
#define WINDOW_HEIGHT 720

/* ---------------------------------------------------------------------------
 * Frame clock
 * -----------------------------------------------------------------------*/
static volatile LONG g_frames_presented = 0;

extern "C" unsigned ppu_boot_frames_presented(void)
{
    return (unsigned)g_frames_presented;
}

static unsigned           g_present_n = 0;
static unsigned long long g_present_sum_us = 0, g_present_max_us = 0;
/* [perf] sema=/kick=(i,h,o) come from cellGcm_kick_stats_take (0154): exact per-class wait microsecond split inside
 * cellGcm_fifo_kick_wait. busy=: time inside the FIFO passes themselves (drawing, texture work, GPU waits). */
static unsigned long long g_fifo_busy_us = 0;
extern "C" void cellfs_add_path_mapping(const char* ps3_prefix, const char* host_path);   /* libs/filesystem/cellFs.c */
extern "C" void cellVideoOut_set_resolution(unsigned char resolutionId);                  /* libs/video/cellVideoOut.c */
/* GT6_RES=1080 (2026-11-20: a higher resolution, up to Full HD): the video output is reported as 1080p, so the game
 * takes its own 1080p mode - it asks cellVideoOutGetState what the console puts out and sizes its buffers by that.
 * The window opens at 1920x1080. Unset / 720 = 720p, as before.
 * Without GT6_RES the switch of the F2 menu decides (Settings -> Display -> Resolution Full HD, kept in the menu's settings file
 * and read here before the game boots). First run 2026-11-20: the game configures resolution 11 (1440x1080, pitch
 * 6144) - its own 1080p mode -, three 1440x1080 display buffers, 59.9 fps in a Free Run. */
static int g_gt6_res_1080 = 0;
extern "C" int gt6_menu_setting_full_hd(void);      /* gt6_menu_engine.cpp */
extern "C" int rsx_live_draw_present_stretch;       /* rsx_live_draw.c: the scanout is stretched over the window */
extern "C" void rsx_live_draw_upscale(float ux, float uy);       /* rsx_live_draw.c [GT6 0102] */
extern "C" void rsx_live_draw_upscale_size(unsigned w, unsigned h);
extern "C" int gt6_res_1080(void) { return g_gt6_res_1080; }   /* (the menu shows which mode this run is in) */
static int g_gt6_real_res = 0;                      /* [GT6 0102] 0 = off, 1 = 1920x1080, 2 = 2560x1440, 3 = 3840x2160 */
extern "C" int gt6_real_res(void) { return g_gt6_real_res; }
static int g_gt6_lan = 0;                             /* [GT6 0114] this run boots with "lanmode" */
extern "C" int gt6_lan_mode(void) { return g_gt6_lan; }
extern "C" int gt6_menu_setting_real_res(void);     /* gt6_menu_engine.cpp */
extern "C" int gt6_menu_setting_lan_mode(void);     /* gt6_menu_engine.cpp [GT6 0114] */
extern "C" int gt6_menu_setting_mirror_half(void);  /* gt6_menu_engine.cpp [GT6 0265] */
extern "C" int gt6_menu_setting_smooth_lod(void);   /* gt6_menu_engine.cpp [GT6 0277] */
extern "C" void gt6_smooth_lod_set_mode(int mode);  /* gt6_frame_timing.h [GT6 0277] */
extern "C" int  gt6_scene_interval_game(void);      /* gt6_frame_timing.h [GT6 0145] */
extern "C" void gt6_spurs_bg_race_tick(int in_race, unsigned draws, int flip_advanced, int flip_stalled);
extern "C" int gt6_menu_setting_game_language(char* out, int n);   /* gt6_menu_engine.cpp [GT6 0141] */
extern "C" void rsx_live_draw_reports_tick(void);   /* rsx_live_draw.c: ZPASS counts the title may be waiting for [0056] */
extern "C" int g_spu_force_ch_block;        /* runtime/spu/spu_channels.c: an empty SPU channel read sleeps */
static long long s_last_pending_present = 0;

/* GCM interrupts at once [0036, 2026-11-16]. The game's frame is a relay between its main thread, its SPU jobs and
 * the RSX, and two of the hand-overs are RSX interrupts: user command 1 runs a callback that releases a GPU ring the
 * SPU jobs wait for, user command 0 wakes the thread that waits to start the next display list (the game's handler
 * at 0xC4797C signals the event at 0x17E7F40). The runtime runs guest handlers on whichever guest thread reaches an
 * HLE call or a sleep, and the threads that wait in real waits pump only when nudged - which this port did on the
 * 60 Hz beat alone. Sampled over a lap (run238), the main thread stood 1.6 to 5 ms in that wait AFTER the drawing
 * thread had reached the end of the frame. Now the drawing thread nudges the waiters whenever a pass has left a
 * handler pending. GT6_GCM_NUDGE=0 = the beat alone, as before. */
extern "C" int  cellGcm_handlers_pending(void);
extern "C" void ppu_lwcond_wake_all(void);
static volatile LONG g_gt6_gcm_nudge = -1;
static unsigned long long g_gcm_nudges = 0;

/* GT6_AB=<s>:<name>=<value>[,<name>=<value>...][/<s>:...] - switches for measuring, set when the [perf] line of that
 * second prints (entries by ascending second; "/" between them, because tools\freerun.ps1 splits -Env at ";"). One
 * test drive then compares laps: names nudge (GCM interrupts at once), wd (precise clock in the SPU transfer-repeat
 * watchdog), usleep (precise sys_timer_usleep), spin (microseconds an SPU spins before it parks on a channel). */
extern "C" int g_spu_dma_repeat_precise;    /* runtime/spu/spu_channels.c */
extern "C" int g_spu_ch_spin_us;            /* runtime/spu/spu_channels.c */
extern "C" int g_sys_usleep_precise;        /* runtime/syscalls/sys_timer.c */
extern "C" int g_spu_float_rz;              /* runtime/spu/spu_channels.c: SPU code under MXCSR round toward zero */
extern "C" int g_spu_coh_unmark_ms;         /* runtime/spu/spu_coherency.c: idle time after which a line's mark goes */
extern "C" int g_ld_vreuse_stats;           /* libs/video/rsx_live_draw.c: the [vreuse] census of vertex-cache misses */
extern "C" int g_gcm_method_run;            /* libs/video/cellGcmSys.c: runs of FIFO method words taken in one call */
extern "C" int g_ld_vslab_ab;               /* libs/video/rsx_live_draw.c: vertex arrays resident on the GPU, in use or not */
extern "C" int g_ld_gpu_aa_ab;              /* ...: completed-display GPU AA, for diagnosis */
extern "C" int g_gt6p_no_dof;              /* existing guest effect guards, for diagnosis */
extern "C" int g_gt6_diag_skip_dof;         /* skip GPU DoF executor only when explicitly diagnosing */
extern "C" int g_gt6p_no_motion_blur;
extern "C" int g_ld_vslab_mb;               /* ...: their memory limit lowered to this many MB (it can only go down) */
extern "C" int g_ld_vrun_ab;                /* ...: runs of elements converted by rsx_vertex_fetch_run (1) or through a list (0) */
extern "C" int g_ld_vdir_ab;                /* ...: the direct way chosen by span against index count alone (1) */
extern "C" int g_ld_vspr_ab;                /* ...: sparse groups pulled on the GPU (1) or fetched the old way (0) */
extern "C" int g_ld_fast_ab;                /* ...: the cheaper per-draw forms of [GT6 0051] (1) or the old ones (0) */
extern "C" int g_ld_wws_ab;                 /* ...: long-clean blocks of guest memory asked about once a frame (1) or once a pass (0) */
extern "C" int g_ld_wwsub_ab;               /* ...: the write watch harvested by 256 KB sub-block [GT6 0054] (1) or by whole 4 MB block (0) */
extern "C" int g_gcm_fast_blit;             /* libs/video/cellGcmSys.c: a scaled 2D blit by row (1) or by pixel (0) */
extern "C" int g_gcm_fifo_burst;            /* ...: consecutive state headers of the FIFO taken in one call [GT6 0055] (1) or one by one (0) */
extern "C" int g_gcm_wait_spin_us;          /* ...: the walker looks for new work before its timed wait and spins this long [GT6 0056]; 0 = the timed wait alone */
extern "C" int g_rsx_vp_gen_on_change;      /* libs/video/rsx_dispatch.c: an unchanged vertex program word leaves the program's memo valid (1) */
/* spu_jobs\jobmod_9039b3cc346b_e0030 (tools\optimize_pdi_leaves.py): six leaves of the car vertex job on their fast
 * paths (1) or on the lifted bodies (0); -1 = not read yet (GT6_NATIVE_PDI_LEAVES=1 and not GT6_PDI_LEAVES2=0).
 * selectany on both sides, so the port links whether or not the tool was applied. */
extern "C" { __declspec(selectany) int g_gt6_pdi_leaves2 = -1; }

/* The end-of-frame wait. Gran Turismo 6 ends every frame's RSX list with two user commands - 1: run the next callback
 * of the frame's list (the flip, or the release of a command ring), 0: wake the render thread - and its render thread
 * waits for that wake on the event at 0x017E7F40 (mutex id at +0, condition variable id at +4) for at most five
 * seconds (FUN_00c451f8 and FUN_00c44670, both with 5000000). On the console the RSX never takes five seconds. Here a
 * frame can: a first visit to a track built pipelines for ten seconds inside one frame. The wait then timed out,
 * FUN_00c451f8 dropped the frame's pending object (DAT_017e7df4 = 0) and the game went on; when the renderer finally
 * reached that frame's user command 1, the handler (func_00C4797C) popped a callback from whatever object was
 * pending by then - the next frame's, or none (the NULL reads at 0x00C4797C) - so a ring release or a flip ran for
 * the wrong frame and the one it belonged to never came: the main thread then waited for ring space for ever
 * (b9_as_on: no FIFO kick for the rest of the run). The wait is therefore given ten minutes: a stall of the host
 * renderer is not the dead RSX the game's five seconds are meant to catch. GT6_FRAME_WAIT=0 keeps the five. */
extern "C" uint64_t (*g_sys_cond_timeout_hook)(uint32_t id, uint32_t id_address, uint64_t timeout_us);
static uint64_t gt6_frame_wait_timeout(uint32_t id, uint32_t id_address, uint64_t timeout_us)
{
    if (timeout_us != 5000000ull) return timeout_us;
    uint32_t at_event = 0;
    if (vm_base) { memcpy(&at_event, vm_base + 0x017E7F44u, 4); at_event = _byteswap_ulong(at_event); }
    if (id_address != 0x017E7F44u && !(id && id == at_event)) return timeout_us;
    static LONG said;
    if (InterlockedIncrement(&said) == 1)
        fprintf(stderr, "[gt6] end-of-frame wait: the game's 5 s limit is 600 s here (condition variable %u; "
                        "GT6_FRAME_WAIT=0 keeps 5 s)\n", id);
    return 600000000ull;
}
/* GT6_SPURS_DUMP=<from>,<to>[,<hex ea>] (diagnostic, reads guest memory only): how the game's SPURS instance (the
 * PDI one, CellSpurs at 0x80100000 = r4 of its SPU threads) hands its workloads to the SPUs. From <from> to <to>
 * seconds after start the instance's first lines are read once a millisecond; every ten seconds one line a
 * workload says: the per-SPU priority table and min/max contention it was added with, how many SPUs were on it
 * (average, and how often each count), and how many it asked for (ready count). That is what decides whether more
 * SPU threads than the game's five could shorten the frame: a job chain capped at five SPUs, or a table with no
 * priority for SPU 5..7, would not use them. Offsets: RPCS3's CellSpurs (cellSpurs.h). */
static bool gt6_guest_readable(uint32_t ea, uint32_t n)
{
    MEMORY_BASIC_INFORMATION mi;
    if (!vm_base || !VirtualQuery(vm_base + ea, &mi, sizeof mi)) return false;
    return mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
           (const uint8_t*)mi.BaseAddress + mi.RegionSize >= vm_base + ea + n;
}
static DWORD WINAPI spurs_dump_thread(LPVOID)
{
    int from = 80, to = 130; unsigned ea = 0x80100000u;
    sscanf(getenv("GT6_SPURS_DUMP"), "%d,%d,%x", &from, &to, &ea);
    Sleep((DWORD)from * 1000u);
    if (!gt6_guest_readable(ea, 0x1000)) { fprintf(stderr, "[spurs-dump] 0x%08X is not readable\n", ea); return 0; }
    const uint8_t* s = vm_base + ea;
    auto be32 = [](const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; };
    const bool two = (s[0x74] & 0x40) != 0 && gt6_guest_readable(ea + 0x1000, 0x1000);   /* SF1_32_WORKLOADS */
    fprintf(stderr, "[spurs-dump] ea=0x%08X nSpus=%u flags1=0x%02X (%d workloads) wklEnabled=0x%08X spus:", ea, s[0x76], s[0x74],
            two ? 32 : 16, be32(s + 0xB0));
    for (int i = 0; i < 8; i++) fprintf(stderr, " %X", be32(s + 0xD34 + i * 4));
    fprintf(stderr, "\n");
    struct Acc { unsigned long long cur, ready, idle, hist[9]; unsigned maxready; } acc[32];
    for (int t = from; t < to; t += 10) {
        memset(acc, 0, sizeof acc);
        unsigned n = 0;
        for (const ULONGLONG until = GetTickCount64() + 10000; GetTickCount64() < until; n++) {
            for (int w = 0; w < (two ? 32 : 16); w++) {
                const int i = w & 15, hi = w >> 4;
                const unsigned cur = hi ? s[0x20 + i] >> 4 : s[0x20 + i] & 15;
                const unsigned ready = hi ? s[0x10 + i] : s[0x00 + i];
                acc[w].cur += cur; acc[w].hist[cur > 8 ? 8 : cur]++; acc[w].ready += ready;
                if (ready > acc[w].maxready) acc[w].maxready = ready;
                if (!hi && !two) acc[w].idle += s[0x10 + i];
            }
            Sleep(1);
        }
        fprintf(stderr, "[spurs-dump] t=%d..%d s, %u samples\n", t, t + 10, n);
        for (int w = 0; w < (two ? 32 : 16) && n; w++) {
            const int i = w & 15, hi = w >> 4;
            const unsigned state = s[(hi ? 0xD0 : 0x80) + i];
            if (!state) continue;
            const uint8_t* info = s + (hi ? 0x1000 : 0xB00) + i * 0x20;
            const unsigned mn = hi ? s[0x40 + i] >> 4 : s[0x40 + i] & 15, mx = hi ? s[0x50 + i] >> 4 : s[0x50 + i] & 15;
            char name[40] = "";
            const uint32_t np = be32(s + (hi ? 0x1E00 : 0xE00) + i * 0x10 + 4);
            if (np && gt6_guest_readable(np, 32)) { memcpy(name, vm_base + np, 31); for (char* c = name; *c; c++) if (*c < 32 || *c > 126) { *c = 0; break; } }
            fprintf(stderr, "[spurs-dump]  wkl %2d st=%u prio=%u%u%u%u%u%u%u%u min=%u max=%u | on it: avg %.2f SPUs, share by count 0..8:", w, state,
                    info[0x18], info[0x19], info[0x1A], info[0x1B], info[0x1C], info[0x1D], info[0x1E], info[0x1F], mn, mx, (double)acc[w].cur / n);
            for (int k = 0; k <= 8; k++) fprintf(stderr, " %.0f", 100.0 * acc[w].hist[k] / n);
            fprintf(stderr, " | ready avg %.2f max %u | pm=0x%08X size=0x%X arg=0x%08X %s\n", (double)acc[w].ready / n, acc[w].maxready,
                    be32(info + 4), be32(info + 0x10), be32(info + 0xC), name);
        }
    }
    return 0;
}
static void gt6_ab_tick(int sec)
{
    static const char* p = (const char*)-1; static int next = -1;
    if (p == (const char*)-1) { p = getenv("GT6_AB"); if (p && !*p) p = NULL; }
    while (p) {
        if (next < 0) next = atoi(p);
        if (sec < next) return;
        const char* q = strchr(p, ':');
        const char* end = strchr(p, '/');
        if (q && (!end || q < end)) {
            for (q++; q && *q && *q != '/'; ) {
                char name[16] = ""; int v = 0, n = 0;
                if (sscanf(q, "%15[a-z]=%d%n", name, &v, &n) < 2) break;
                if (!strcmp(name, "nudge")) InterlockedExchange(&g_gt6_gcm_nudge, v);
                else if (!strcmp(name, "wd")) g_spu_dma_repeat_precise = v;
                else if (!strcmp(name, "usleep")) g_sys_usleep_precise = v;
                else if (!strcmp(name, "spin")) g_spu_ch_spin_us = v;
#if defined(GT6_SPU_ASSUME_RZ) && GT6_SPU_ASSUME_RZ
                /* [GT6 0272, Phase 6B-1] this build's lifted SPU code has no per-op float mode test: the mode cannot be switched. */
                else if (!strcmp(name, "rz")) {
                    static int s_rz_note = 0;
                    if (!s_rz_note++) fprintf(stderr, "[gt6] A/B \"rz\" ignored: this build assumes the SPU float mode (rebuild with -DGT6_SPU_ASSUME_RZ=OFF to switch it)\n");
                }
#else
                else if (!strcmp(name, "rz")) g_spu_float_rz = v ? 1 : 0;
#endif
                else if (!strcmp(name, "unmark")) g_spu_coh_unmark_ms = v < 0 ? 0 : v;
                else if (!strcmp(name, "vreuse")) g_ld_vreuse_stats = v ? 1 : 0;
                else if (!strcmp(name, "frun")) g_gcm_method_run = v ? 1 : 0;
                else if (!strcmp(name, "vslab")) g_ld_vslab_ab = v ? 1 : 0;
                else if (!strcmp(name, "gpuab")) g_ld_gpu_aa_ab = v ? 1 : 0;
                else if (!strcmp(name, "nodof")) g_gt6p_no_dof = v ? 1 : 0;
                else if (!strcmp(name, "skipdof")) g_gt6_diag_skip_dof = v ? 1 : 0;
                else if (!strcmp(name, "noblur")) g_gt6p_no_motion_blur = v ? 1 : 0;
                else if (!strcmp(name, "vsmb")) g_ld_vslab_mb = v;
                else if (!strcmp(name, "vrun")) g_ld_vrun_ab = v ? 1 : 0;
                else if (!strcmp(name, "vdir")) g_ld_vdir_ab = v ? 1 : 0;
                else if (!strcmp(name, "vspr")) g_ld_vspr_ab = v ? 1 : 0;
                else if (!strcmp(name, "fast")) { g_ld_fast_ab = v ? 1 : 0; g_gcm_fast_blit = v ? 1 : 0; }
                else if (!strcmp(name, "wws")) g_ld_wws_ab = v ? 1 : 0;
                else if (!strcmp(name, "wwsub")) g_ld_wwsub_ab = v < 0 ? 0 : v > 3 ? 3 : v;
                else if (!strcmp(name, "vleaves")) g_gt6_pdi_leaves2 = v ? 1 : 0;
                else if (!strcmp(name, "burst")) g_gcm_fifo_burst = v ? 1 : 0;
                else if (!strcmp(name, "gspin")) g_gcm_wait_spin_us = v < 0 ? 0 : v > 20000 ? 20000 : v;
                else if (!strcmp(name, "vpgen")) g_rsx_vp_gen_on_change = v ? 1 : 0;
                fprintf(stderr, "[gt6] GT6_AB at %d s: %s=%d\n", sec, name, v);
                if (PS3_FT_ON()) {              /* a mark in a PS3_FTRACE timeline (kind 99, a = the value): tools\ftrace_walker.py */
                    const uint64_t t = ps3_ft_now();
                    ps3_ft_span(99, 0, (uint32_t)v, 0, t, t);
                }
                q += n;
                if (*q == ',') q++; else break;
            }
        }
        p = end ? end + 1 : NULL;
        next = -1;
    }
}

static void present_guest_frame(void)
{
    if (s_rsx_live) {
        const unsigned long long p0 = ps3_qpc_us();
        rsx_live_draw_present(cellGcmGetCurrentDisplayBufferId());
        gt6_autodetail_frame_0242();
        const unsigned long long pd = ps3_qpc_us() - p0;
        g_present_n++; g_present_sum_us += pd; if (pd > g_present_max_us) g_present_max_us = pd;
        static unsigned slow_presents = 0;
        if (pd > 80000ull && ++slow_presents <= 200)
            fprintf(stderr, "[slow] present %.0f ms (draws %u, t=%.3f)\n", pd / 1000.0,
                    rsx_live_draw_get_last_draws(), ps3_qpc_us() / 1e6);
    } else {
        rsx_d3d12_backend_present();
    }
    InterlockedIncrement(&g_frames_presented);
}

/* [freeze] watchdog: no guest frame for 1.2 s (after the first one) prints where
 * every guest thread is, and whether the frame clock itself still turns. */
static volatile LONG g_frame_clock_beats = 0;
static DWORD WINAPI freeze_watchdog(LPVOID)
{
    unsigned flips = 0; LONG beats = 0;
    ULONGLONG since = GetTickCount64(), next = 0, beat_t = since;
    int reports = 0;
    for (;;) {
        if (ps3_host_quitting()) return 0;
        Sleep(200);
        if (ps3_host_quitting()) return 0;
        const ULONGLONG now = GetTickCount64();
        const LONG b = g_frame_clock_beats;
        if (b != beats) { beats = b; beat_t = now; }
        const unsigned fc = cellGcm_flip_request_count();
        if (fc != flips) {
            if (next) fprintf(stderr, "[freeze] over after %.1f s\n", (now - since) / 1000.0);
            flips = fc; since = now; next = 0;
            continue;
        }
        if (fc && now - since > 1200 && (!next || now >= next) && reports < 40) {
            fprintf(stderr, "[freeze] no frame for %.1f s (t=%.3f, last draws %u, frame clock %s); guest threads:\n",
                    (now - since) / 1000.0, ps3_qpc_us() / 1e6, last_draws(),
                    now - beat_t > 1000 ? "STUCK (GPU wait / Present?)" : "running");
            ppu_report_guest_lrs();
            ps3_fiber_contexts_report();
            fflush(stderr);
            next = now + 3000; reports++;
        }
    }
    return 0;
}

/* GT6_BOOT_WATCH=<seconds>: before the first frame exists the freeze watchdog is
 * silent, so a boot that stalls says nothing. This prints every guest thread's
 * lr every n seconds until the first flip. */
static DWORD WINAPI boot_watch(LPVOID p)
{
    const unsigned secs = (unsigned)(uintptr_t)p;
    for (int i = 0; i < 20; i++) {
        Sleep(secs * 1000u);
        if (cellGcm_flip_request_count()) return 0;
        fprintf(stderr, "[bootwatch] t=%.1f no flip yet; guest threads:\n", ps3_qpc_us() / 1e6);
        ppu_report_guest_lrs();
        fflush(stderr);
    }
    return 0;
}

/* GT6_THREADS_AT=<seconds>[,<repeat seconds>]: every guest thread's lr and callers at that time, and again every
 * <repeat> seconds (twelve times at most). For a thread that spins or waits while the frames go on - the freeze
 * watchdog only speaks when the frames stop (the game's own installation of a new copy, [GT6 0089]). */
static DWORD WINAPI threads_at(LPVOID p)
{
    const char* e = (const char*)p;
    const double at = atof(e);
    const char* c = strchr(e, ',');
    const double every = c ? atof(c + 1) : 0.0;
    Sleep((DWORD)(at * 1000.0));
    for (int i = 0; i < 12; i++) {
        fprintf(stderr, "[threads] t=%.3f guest threads:\n", ps3_qpc_us() / 1e6);
        ppu_report_guest_lrs();
        fflush(stderr);
        if (every <= 0.0) break;
        Sleep((DWORD)(every * 1000.0));
    }
    return 0;
}

/* [GT6 0164, 2026-11-27] The in-run A/B (ps3recomp/include/ps3emu/ps3_ab.h): GT6_AB=<names or a hex mask> puts those
 * switches in it - names ra (PPU_RA_CACHE), hle (PPU_HLE_SLOT), pump (GCM_PUMP_PEEK), lockline (SPU_LOCKLINE_SLEEP),
 * comma-separated - and they go OFF (phase A) / ON (phase B) every GT6_AB_PERIOD seconds (default 10), starting with A,
 * for the whole run. Each flip is logged ("[ab] ..."); the frame trace writes the phase on every row (column "ab");
 * tools\abprof.py compares the phases, each one against the two around it (a slow drift of the scene cancels out). */
/* [GT6 0165] the SPU forms of an AB build (spu_context.h): SPU_LS_VEC_ON=1 / SPU_CG_ON=1, or the A/B's lsvec / cg. */
extern "C" int g_spu_ls_vec;
extern "C" int g_spu_cg_on;
extern "C" int g_spu_fix_vec;      /* [GT6 0176] spu_helpers.h: on unless GT6_SPU_FIX_VEC=0 ([GT6 0188]) / the A/B's fixvec */
extern "C" int g_spu_intsw;        /* [GT6 0186] spu_helpers.h: on unless SPU_INTSW=0 / the A/B's intsw */
extern "C" int g_spu_fast_irq;     /* [GT6 0187] spu_channels.c: SPU_FAST_IRQ=1 / the A/B's fastirq */
static int s_spu_ls_vec_env = 0, s_spu_cg_env = 0, s_spu_fix_vec_env = 0, s_spu_intsw_env = 0, s_spu_fast_irq_env = 0;
static void ab_apply_spu(void)
{
    g_spu_ls_vec = ps3_ab_on(PS3_AB_SPU_LS_VEC, s_spu_ls_vec_env);
    g_spu_cg_on = ps3_ab_on(PS3_AB_SPU_CG, s_spu_cg_env);
    g_spu_fix_vec = ps3_ab_on(PS3_AB_SPU_FIX_VEC, s_spu_fix_vec_env);
    g_spu_intsw = ps3_ab_on(PS3_AB_SPU_INTSW, s_spu_intsw_env);
    g_spu_fast_irq = ps3_ab_on(PS3_AB_SPU_FAST_IRQ, s_spu_fast_irq_env);
}
/* [GT6 0172] GT6_AB_EACH=1: the switches of the list one at a time - A (all OFF), B1 (the first alone ON), A, B2 (the
 * second alone), ..., A, Bn, A, B1, ... - so one run measures each against the A phases around it (tools\abprof.py
 * prints one paired estimate per switch). The frame trace's "ab" column is then 0 for A and k for the k-th switch. */
static unsigned s_ab_each_bits[16];
static int s_ab_each_n = 0, s_ab_each_next = 0;
static DWORD WINAPI ab_toggle(LPVOID p)
{
    const DWORD period_ms = (DWORD)(uintptr_t)p;
    for (;;) {
        Sleep(period_ms);
        if (s_ab_each_n) {
            if (g_ps3_ab_phase) { g_ps3_ab_phase = 0; g_ps3_ab_on_bits = 0; }
            else {
                const int k = s_ab_each_next;
                s_ab_each_next = (k + 1) % s_ab_each_n;
                g_ps3_ab_on_bits = s_ab_each_bits[k];
                g_ps3_ab_phase = k + 1;
            }
        } else {
            g_ps3_ab_phase = g_ps3_ab_phase ? 0 : 1;
            g_ps3_ab_on_bits = g_ps3_ab_phase ? g_ps3_ab_mask : 0u;
        }
        g_ps3_ab_gen = g_ps3_ab_gen + 1u;
        ab_apply_spu();
        if (s_ab_each_n && g_ps3_ab_phase)
            fprintf(stderr, "[ab] phase B%d (switch 0x%X on alone) at t=%.3f\n", g_ps3_ab_phase, g_ps3_ab_on_bits,
                    ps3_qpc_us() / 1e6);
        else
            fprintf(stderr, "[ab] phase %c (switches 0x%X %s) at t=%.3f\n", g_ps3_ab_phase ? 'B' : 'A', g_ps3_ab_mask,
                    g_ps3_ab_phase ? "on" : "off", ps3_qpc_us() / 1e6);
    }
}
static void ab_start(void)
{
    s_spu_ls_vec_env = getenv("SPU_LS_VEC_ON") && *getenv("SPU_LS_VEC_ON") == '1';
    s_spu_cg_env = getenv("SPU_CG_ON") && *getenv("SPU_CG_ON") == '1';
    /* [GT6 0188] on by default (ab189 with the native fill: start -1.50 +- 0.56 ms); GT6_SPU_FIX_VEC=0 = off */
    s_spu_fix_vec_env = !(getenv("GT6_SPU_FIX_VEC") && *getenv("GT6_SPU_FIX_VEC") == '0');
    /* [GT6 0186] on by default (ab186: start -1.90 +- 0.56 ms, whole race -0.82 +- 0.32); SPU_INTSW=0 = off */
    s_spu_intsw_env = !(getenv("SPU_INTSW") && *getenv("SPU_INTSW") == '0');
    s_spu_fast_irq_env = getenv("SPU_FAST_IRQ") && *getenv("SPU_FAST_IRQ") == '1';
    ab_apply_spu();
    const char* e = getenv("GT6_AB");
    if (!e || !*e) return;
    /* The older form of GT6_AB, "<s>:<name>=<value>[,...][/<s>:...]" (gt6_ab_tick above: switches set at given seconds),
     * is the same variable: a value with ':' in it is that form, and this one leaves it alone (and gt6_ab_tick finds
     * no "<s>:" in a value of this form, so each ignores the other's). */
    if (strchr(e, ':')) return;
    unsigned mask = 0;
    if (e[0] == '0' && (e[1] == 'x' || e[1] == 'X')) mask = (unsigned)strtoul(e + 2, NULL, 16);
    else {
        static const struct { const char* name; unsigned bit; } names[] = {
            {"ra", PS3_AB_RA_CACHE}, {"hle", PS3_AB_HLE_SLOT}, {"pump", PS3_AB_PUMP_PEEK}, {"lockline", PS3_AB_LOCKLINE},
            {"lsvec", PS3_AB_SPU_LS_VEC}, {"cg", PS3_AB_SPU_CG}, {"live", PS3_AB_LIVE_HOLDERS},
            {"cull", PS3_AB_NATIVE_CULL},   /* [GT6 0168] the native cull of the car vertex job (gt6_native_cull.c) */
            {"bww", PS3_AB_GCM_BWW},        /* [GT6 0169] an SPU PUT over the parked word wakes the walker */
            {"fpmemo", PS3_AB_FP_SEEDLESS}, /* [GT6 0170] the fragment program memo by program alone */
            {"fill", PS3_AB_NATIVE_FILL},   /* [GT6 0171] the job CRT's local-store fill as one memset */
            {"wrch", PS3_AB_SPU_WRCH},      /* [GT6 0173] inline channel stores (a GT6_SPU_WRCH_INLINE=AB build) */
            {"a8dec1", PS3_AB_NATIVE_A8DEC1}, /* [GT6 0174] the native a8dec1 vertex loop */
            {"fixvec", PS3_AB_SPU_FIX_VEC},   /* [GT6 0176] the SPU float fix-up four lanes at once */
            {"rec", PS3_AB_LD_REC},           /* [GT6 0183] the drawing thread's D3D12 calls on a thread of their own */
            {"a8avx", PS3_AB_A8DEC1_AVX2},    /* [GT6 0185] the a8dec1 loop eight vertices at once (AVX2) */
            {"intsw", PS3_AB_SPU_INTSW},      /* [GT6 0186] the SPU interrupt-switch idiom branches on directly */
            {"fastirq", PS3_AB_SPU_FAST_IRQ},  /* [GT6 0187] the fast dispatch inside an SPU interrupt handler too */
            {"mirhalf", PS3_AB_MIRROR_HALF},    /* [GT6 0265] the rear-view mirror pass every other frame */
            {"lowprio", PS3_AB_LOWCORE_PRIO}};  /* [GT6 0266] the pipeline warm-up stands back on a busy low-core CPU */
        char buf[256];
        strncpy(buf, e, sizeof(buf) - 1); buf[sizeof(buf) - 1] = 0;
        for (char* t = strtok(buf, ",; "); t; t = strtok(NULL, ",; ")) {
            unsigned bit = 0;
            for (const auto& n : names) if (!_stricmp(t, n.name)) bit = n.bit;
            if (!bit) fprintf(stderr, "[ab] unknown switch name '%s' - ignored\n", t);
            else if (!(mask & bit) && s_ab_each_n < 16) s_ab_each_bits[s_ab_each_n++] = bit;   /* in the list's order */
            mask |= bit;
        }
    }
    const char* each = getenv("GT6_AB_EACH");
    if (!(each && each[0] == '1') || s_ab_each_n < 2) s_ab_each_n = 0;   /* one switch, or a hex mask: the plain A/B */
    if (!mask) return;
    double period = 10.0;
    if (const char* pe = getenv("GT6_AB_PERIOD")) { const double v = atof(pe); if (v >= 1.0 && v <= 600.0) period = v; }
    g_ps3_ab_phase = 0;
    g_ps3_ab_on_bits = 0;
    g_ps3_ab_mask = mask;
    ab_apply_spu();
    if (s_ab_each_n) {
        char list[160] = ""; int at = 0;
        for (int k = 0; k < s_ab_each_n && at < (int)sizeof(list) - 16; ++k)
            at += snprintf(list + at, sizeof(list) - (size_t)at, "%sB%d=0x%X", k ? " " : "", k + 1, s_ab_each_bits[k]);
        fprintf(stderr, "[ab] in-run A/B, one switch at a time: A (0x%X OFF) / %s, every %.1f s, A first, at t=%.3f\n",
                mask, list, period, ps3_qpc_us() / 1e6);
    } else
    fprintf(stderr, "[ab] in-run A/B: switches 0x%X OFF (A) / ON (B) every %.1f s, A first, at t=%.3f\n", mask, period,
            ps3_qpc_us() / 1e6);
    HANDLE h = CreateThread(NULL, 0, ab_toggle, (LPVOID)(uintptr_t)(DWORD)(period * 1000.0), 0, NULL);
    if (h) { SetThreadPriority(h, THREAD_PRIORITY_ABOVE_NORMAL); CloseHandle(h); }
}

/* vblank on its own timer thread (a busy drain must not delay the 60 Hz beat). */
extern "C" volatile uint32_t g_step_census_frame;
extern "C" void ppu_lwcond_wake_all(void);
static volatile long long s_vbt_period = 0;
static volatile LONG s_vbt_resync = 0;
static volatile LONG s_vbt_ticks = 0;
static volatile LONG s_vbt_maxgap_us = 0;
static int s_vbt_on = 0;

static void vbt_note_beat(long long now, long long qpf)
{
    static long long last = 0;
    if (last) {
        const LONG gap = (LONG)(((now - last) * 1000000) / qpf);
        if (gap > s_vbt_maxgap_us) s_vbt_maxgap_us = gap;
    }
    last = now;
    InterlockedIncrement(&s_vbt_ticks);
}

static DWORD WINAPI vblank_thread(LPVOID)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    HANDLE tmr = CreateWaitableTimerExW(NULL, NULL, 0x00000002, TIMER_ALL_ACCESS);   /* high resolution */
    if (!tmr) tmr = CreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);
    LARGE_INTEGER qpf, q;
    QueryPerformanceFrequency(&qpf);
    QueryPerformanceCounter(&q);
    long long next = q.QuadPart;
    for (;;) {
        QueryPerformanceCounter(&q);
        if (InterlockedExchange(&s_vbt_resync, 0)) next = q.QuadPart;
        const long long left = next - q.QuadPart;
        if (left > 0) {
            if (tmr) {
                LARGE_INTEGER due;
                due.QuadPart = -(LONGLONG)((left * 10000000LL) / qpf.QuadPart);
                if (due.QuadPart > -1) due.QuadPart = -1;
                SetWaitableTimerEx(tmr, &due, 0, NULL, NULL, NULL, 0);
                WaitForSingleObject(tmr, 100);
            } else {
                Sleep(1);
            }
            continue;
        }
        cellGcmTickVBlank();
        cellGcmTickFlip();
        ppu_lwcond_wake_all();
        vbt_note_beat(q.QuadPart, qpf.QuadPart);
        const long long p = s_vbt_period;
        next += p > 0 ? p : qpf.QuadPart / 60;
        if (q.QuadPart - next > qpf.QuadPart / 4) next = q.QuadPart;   /* far behind: resync, no burst */
    }
    return 0;
}

/* Inspired by Project Tourline 5 (mathewdouglas/Project-Tourline-5, MIT License)
 * [GT6 0280 / 0281 / 0282 / Patch 0176] Host adapter wiring EMAIN.ELF SHDS catalog warmup,
 * F2 live shadow scale hook, and optional external DLSS/DLAA/FG ABI v1 plugin on the renderer owner thread. */
template<int (*get)(uint32_t, gt6_shds_program_view*)>
static int gt6_shds_catalog76(uint32_t i, uint64_t* hash, const uint32_t** words,
                              uint32_t* n, uint32_t* attr, uint32_t* out)
{
    gt6_shds_program_view v{};
    if (!get(i, &v)) return 0;
    *hash = v.hash64;
    *words = v.words;
    *n = v.word_count;
    *attr = v.attr_mask;
    *out = v.out_mask;
    return 1;
}

static uint32_t gt6_shds_done76(void)
{
    gt6_shds_stats stats{};
    gt6_shds_get_stats(&stats);
    return stats.scan_done;
}

static void gt6_bind_video76(int* shds_bound, int* up_bound)
{
    const int want_shds = gt6_shds_get_enabled() ? 1 : 0;
    if (want_shds) {
        rsx_live_draw_register_shds_provider(gt6_shds_catalog76<gt6_shds_get_vp>,
                                             gt6_shds_catalog76<gt6_shds_get_fp>,
                                             gt6_shds_done76);
    }
    rsx_live_draw_shadow_scale_hook = gt6_detail_get_shadow_scale;
    rsx_live_draw_fps_mode_hook = gt6_fps_mode_get;
    const int want_up = (gt6_upscale_host_effective_mode() != 0 &&
                         gt6_upscale_host_plugin() != nullptr) ? 1 : 0;
    rsx_live_draw_set_upscale_host(
        want_up ? gt6_upscale_host_plugin() : nullptr,
        gt6_upscale_host_effective_mode,
        gt6_upscale_host_effective_fg,
        gt6_upscale_host_halton_jitter);
    if (shds_bound) *shds_bound = want_shds;
    if (up_bound) *up_bound = want_up;
}

static void gt6_unbind_video76(int* shds_bound, int* up_bound)
{
    rsx_live_draw_register_shds_provider(nullptr, nullptr, nullptr);
    rsx_live_draw_set_upscale_host(nullptr, nullptr, nullptr, nullptr);
    rsx_live_draw_shadow_scale_hook = nullptr;
    rsx_live_draw_fps_mode_hook = nullptr;
    gt6_upscale_host_unload();
    if (shds_bound) *shds_bound = 0;
    if (up_bound) *up_bound = 0;
}

static char s_game_dir_for_shds[1024];

static DWORD WINAPI frame_clock(LPVOID)
{
    const char* title = getenv("PS3_TITLE");
    if (!title || !*title) title = "Gran Turismo 6";

    int rsx_ok;
    int s_shds_bound = 0;
    int s_up_bound = 0;
    int s_shds_saw_active = 0;
    int s_shds_logged_done = 0;
    const int win_w = g_gt6_res_1080 ? 1920 : WINDOW_WIDTH, win_h = g_gt6_res_1080 ? 1080 : WINDOW_HEIGHT;   /* GT6_RES */
    if (rsx_live_draw_enabled()) {
        gt6_bind_video76(&s_shds_bound, &s_up_bound);
        rsx_ok = (rsx_null_backend_init(win_w, win_h, title) == 0);
        if (rsx_ok && rsx_live_draw_init(rsx_null_backend_get_hwnd(), win_w, win_h,
                                         rsx_live_guest_ptr, nullptr) == 0) {
            s_rsx_live = 1;
            rsx_null_backend_suppress_present(1);
            fprintf(stderr, "[rsx] live-draw engine up (D3D12)\n");
        } else {
            gt6_unbind_video76(&s_shds_bound, &s_up_bound);
            fprintf(stderr, "[rsx] live-draw init FAILED -- falling back to the legacy D3D12 backend\n");
            rsx_ok = (rsx_d3d12_backend_init(win_w, win_h, title) == 0);
        }
    } else {
        rsx_ok = (rsx_d3d12_backend_init(win_w, win_h, title) == 0);
    }
    fprintf(stderr, "[rsx] %s backend init %s\n", s_rsx_live ? "live-draw" : "D3D12 (legacy)",
            rsx_ok ? "OK -- window open" : "FAILED");

    unsigned  last_flip = 0;
    LARGE_INTEGER qpf, qnow;
    QueryPerformanceFrequency(&qpf);
    double vblank_hz = 60.0;   /* PAL disc, but the game runs its 60 Hz video mode */
    { const char* e = getenv("GT6_VBLANK_HZ"); if (e && atof(e) > 0.0) vblank_hz = atof(e); }
    const long long tick_period = (long long)((double)qpf.QuadPart / vblank_hz + 0.5);
    QueryPerformanceCounter(&qnow);
    long long next_tick = qnow.QuadPart;
    const long long clock_started = qnow.QuadPart;
    const char* block_text = getenv("GT6_SPU_CH_BLOCK_AT");
    const int spu_block_after = block_text ? atoi(block_text) : 20;
    int spu_block_enabled = 0;
    { const char* e = getenv("GT6_VBLANK_THREAD");
      if (rsx_ok && !(e && *e == '0')) {
          s_vbt_period = tick_period;
          HANDLE h = CreateThread(NULL, 256u * 1024, vblank_thread, NULL, 0, NULL);
          if (h) { s_vbt_on = 1; CloseHandle(h); }
      }
      fprintf(stderr, "[gt6] vblank %.1f Hz, beat: %s\n", vblank_hz, s_vbt_on ? "own timer thread" : "drain loop"); }

    /* A name for this thread - the one that walks the RSX FIFO and draws - so tools\threadcpu.ps1 lists it and
     * PS3_SAMPLE_NAME=gt6-draw can sample it with the stacks of its waits. */
    SetThreadDescription(GetCurrentThread(), L"gt6-draw");
    int video_active = -1;
    unsigned s_ctrl_flip = ~0u;
    long long s_ctrl_next = 0;
    const long long ctrl_fallback_ticks = qpf.QuadPart / 10; /* 100 ms fallback */
    long long s_last_flip_qpc = clock_started;
    for (;;) {
        cellGcm_fifo_kick_wait(1);
        QueryPerformanceCounter(&qnow);
        const long long now = qnow.QuadPart;
        const unsigned cur_flip = cellGcm_flip_request_count();
        const int flip_advanced = (cur_flip != s_ctrl_flip);
        if (flip_advanced) s_last_flip_qpc = now;
        if (flip_advanced || now >= s_ctrl_next) {
            s_ctrl_flip = cur_flip;
            s_ctrl_next = now + ctrl_fallback_ticks;
            if (s_rsx_live) {
                const int movie_open = ps3_vdec_has_open_decoder();
                if (movie_open != video_active) {
                    rsx_live_draw_set_video_active(movie_open);
                    video_active = movie_open;
                }
                /* [GT6 0281 / 0282 / Patch 0176] Renderer-owner between-frame dynamic re-binding:
                 * OFF keeps zero upscale engine callbacks; active->active mode switches do not re-register. */
                const int want_shds = gt6_shds_get_enabled() ? 1 : 0;
                if (want_shds != s_shds_bound) {
                    if (want_shds) {
                        gt6_shds_start_async_scan(s_game_dir_for_shds[0] ? s_game_dir_for_shds : nullptr);
                        rsx_live_draw_register_shds_provider(gt6_shds_catalog76<gt6_shds_get_vp>,
                                                             gt6_shds_catalog76<gt6_shds_get_fp>,
                                                             gt6_shds_done76);
                    } else {
                        rsx_live_draw_register_shds_provider(nullptr, nullptr, nullptr);
                    }
                    s_shds_bound = want_shds;
                }
                const int want_up = (gt6_upscale_host_effective_mode() != 0 &&
                                     gt6_upscale_host_plugin() != nullptr) ? 1 : 0;
                if (want_up != s_up_bound) {
                    rsx_live_draw_set_upscale_host(
                        want_up ? gt6_upscale_host_plugin() : nullptr,
                        gt6_upscale_host_effective_mode,
                        gt6_upscale_host_effective_fg,
                        gt6_upscale_host_halton_jitter);
                    s_up_bound = want_up;
                }
                if (s_shds_bound && !s_shds_logged_done) {
                    uint32_t wvp = 0, wfp = 0, wskip = 0, wact = 0;
                    rsx_live_draw_shds_warmup_stats(&wvp, &wfp, &wskip, &wact);
                    if (wact) {
                        s_shds_saw_active = 1;
                    } else if (s_shds_saw_active) {
                        s_shds_logged_done = 1;
                        fprintf(stderr, "[gt6-shds] warmup done: vp_compiled=%u fp_compiled=%u skipped_cached=%u\n",
                                wvp, wfp, wskip);
                    }
                }
            }
            const long long stall_ms = ((now - s_last_flip_qpc) * 1000LL) / qpf.QuadPart;
            gt6_spurs_bg_race_tick(gt6_scene_interval_game() == 1 ? 1 : 0,
                                   last_draws(),
                                   flip_advanced,
                                   stall_ms >= 250 ? 1 : 0);
        }
        /* Idle SPU channel waits must not depend on whether performance logs
         * are enabled or on how many slow shader-loading reports occurred. */
        if (!spu_block_enabled && spu_block_after > 0 &&
            (now - clock_started) / qpf.QuadPart >= spu_block_after) {
            g_spu_force_ch_block = 1;
            spu_block_enabled = 1;
            fprintf(stderr, "[gt6] SPU channel blocking enabled after %d wall-clock seconds\n", spu_block_after);
        }

        /* Game speed (overlay keys, later): vblank that much faster, Present without vsync. */
        const int user_speed = g_gt6_user_speed > 1 ? (g_gt6_user_speed > 16 ? 16 : g_gt6_user_speed) : 1;
        { static int user_prev = 1;
          if (user_speed != user_prev) {
              user_prev = user_speed;
              if (s_rsx_live) rsx_live_draw_set_present_nowait(user_speed > 1);
              else rsx_d3d12_set_present_nowait(user_speed > 1);
              next_tick = now; InterlockedExchange(&s_vbt_resync, 1);
              fprintf(stderr, "[gt6] game speed x%d\n", user_speed);
          } }
        const long long period = tick_period / user_speed;
        s_vbt_period = period;

        InterlockedIncrement(&g_frame_clock_beats);
        g_step_census_frame = cellGcm_flip_request_count();

        /* F12 under the live engine: open GT6_CAPTURE_GATE (a file) for 0.6 s; the engine's
         * LD_SURF_DUMP_GATE / RSX_DRAW_CSV_GATE watch that file. */
        if (s_rsx_live) {
            static const char* gate = (const char*)-1;
            static ULONGLONG gate_until = 0;
            if (gate == (const char*)-1) gate = getenv("GT6_CAPTURE_GATE");
            if (gate && *gate) {
                const ULONGLONG ms = GetTickCount64();
                HWND fg = GetForegroundWindow(); DWORD fpid = 0;
                if (fg) GetWindowThreadProcessId(fg, &fpid);
                if (!gate_until && fpid == GetCurrentProcessId() && (GetAsyncKeyState(VK_F12) & 0x8000)) {
                    FILE* gf = fopen(gate, "w");
                    if (gf) { fputs("1\n", gf); fclose(gf); }
                    gate_until = ms + 600;
                } else if (gate_until && ms >= gate_until) {
                    DeleteFileA(gate);
                    gate_until = 0;
                }
            }
        }

        /* [perf] once a second. GT6_PERF_LOG=0 turns it off. */
        { static long long perf_next = 0, perf_last = 0; static unsigned perf_f0 = 0;
          static int perf_on = -1;
          if (perf_on < 0) { const char* e = getenv("GT6_PERF_LOG"); perf_on = !(e && *e == '0'); }
          if (perf_on) {
              if (!perf_next) {
                  cellGcm_kick_stats_t k0; cellGcm_kick_stats_take(&k0);
                  perf_next = now + qpf.QuadPart; perf_last = now; perf_f0 = cellGcm_flip_request_count();
              }
              else if (now >= perf_next) {
                  const unsigned f = cellGcm_flip_request_count();
                  const unsigned window_flips = f - perf_f0;
                  static unsigned long long fw0 = 0; static unsigned fn0 = 0;
                  unsigned fn = 0; const unsigned long long fw = s_rsx_live ? rsx_live_draw_fence_wait_us(&fn) : 0;
                  static LONG vbt_t0 = 0;
                  const LONG vbt_n = s_vbt_ticks, vbt_gap = InterlockedExchange(&s_vbt_maxgap_us, 0);
                  cellGcm_kick_stats_t ks{};
                  cellGcm_kick_stats_take(&ks);
                  const double perf_t = ps3_qpc_us() / 1e6;
                  const double perf_fps = (double)window_flips * qpf.QuadPart / (now - perf_last);
                  const unsigned perf_draws = last_draws();
                  const double perf_gpu_ms = (fw - fw0) / 1000.0;
                  const double perf_idle_ms = ks.idle_us / 1000.0;
                  const double perf_halt_ms = ks.halt_us / 1000.0;
                  const double perf_other_ms = ks.other_us / 1000.0;
                  const double perf_kick_ms = (ks.idle_us + ks.halt_us + ks.other_us) / 1000.0;
                  const double perf_sema_ms = ks.sema_us / 1000.0;
                  const double perf_busy_ms = g_fifo_busy_us / 1000.0;
                  fprintf(stderr, "[perf] t=%.1f fps=%.2f draws=%u present=%.1f/%.1fms wait: gpu=%.0fms/%u kick=%.0fms(i=%.0f,h=%.0f/%llu:%llu,o=%.0f) vbl=%ld/%.1fms sema=%.0fms busy=%.0fms\n",
                          perf_t, perf_fps, perf_draws,
                          g_present_n ? g_present_sum_us / 1000.0 / g_present_n : 0.0, g_present_max_us / 1000.0,
                          perf_gpu_ms, fn - fn0, perf_kick_ms,
                          perf_idle_ms, perf_halt_ms,
                          (unsigned long long)ks.halt_spin_hits, (unsigned long long)ks.halt_timeouts,
                          perf_other_ms,
                          (long)(vbt_n - vbt_t0), vbt_gap / 1000.0,
                          perf_sema_ms, perf_busy_ms);
                  gt6_perf_ctx_on_perf_ex(perf_t, perf_fps, perf_draws, window_flips,
                                          perf_busy_ms, perf_kick_ms, perf_idle_ms, perf_halt_ms, perf_other_ms,
                                          perf_gpu_ms, perf_sema_ms,
                                          (unsigned long long)ks.halt_spin_hits,
                                          (unsigned long long)ks.halt_timeouts);
                  gt6_wave2_report(window_flips, g_fifo_busy_us, ks.halt_us);
                  g_fifo_busy_us = 0;
                  /* Diagnostic A/B scheduling retains report-count semantics.
                   * Production channel blocking uses elapsed time above. */
                  { static int secs = 0;
                    ++secs;
                    gt6_ab_tick(secs);
                    { static unsigned long long n0 = 0;          /* every 5th report: how often the nudge was given */
                      if (secs % 5 == 0) { fprintf(stderr, "[gt6] gcm nudges in the last 5 s: %llu\n", g_gcm_nudges - n0); n0 = g_gcm_nudges; } }
                    /* [GT6 0175] SPU_FIX_COUNT=1: the SPU float lanes the exact per-lane forms redid (spu_helpers.h) */
                    { static int fc = -1;
                      if (fc < 0) { const char* e = getenv("SPU_FIX_COUNT"); fc = e ? (atoi(e) >= 2 ? 2 : 1) : 0; g_spu_fix_count = fc; }
                      if (fc && secs % 5 == 0) {
                          long long v[9];
                          for (int i = 0; i < 9; i++) { v[i] = g_spu_fix_lanes[i]; g_spu_fix_lanes[i] = 0; }
                          fprintf(stderr, "[fix] lanes redone in 5 s (exponent 255 / exponent 0 + fraction / other): "
                                  "fa %lld %lld %lld  fm %lld %lld %lld  fma %lld %lld %lld\n",
                                  v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]);
                          /* [GT6 0180] SPU_FIX_COUNT=2: the busiest call sites among the last 4096 fix-up calls, as exe offsets */
                          if (fc >= 2) {
                              static uintptr_t snap[4096];
                              for (int i = 0; i < 4096; i++) snap[i] = g_spu_fix_ring[i];
                              std::sort(snap, snap + 4096);
                              uintptr_t top_a[12] = {0}; int top_n[12] = {0};
                              for (int i = 0; i < 4096;) {
                                  int j = i; while (j < 4096 && snap[j] == snap[i]) ++j;
                                  const int n = j - i;
                                  if (snap[i]) {
                                      int k = 11; if (n > top_n[11]) { while (k > 0 && n > top_n[k - 1]) { top_n[k] = top_n[k - 1]; top_a[k] = top_a[k - 1]; --k; }
                                                                       top_n[k] = n; top_a[k] = snap[i]; }
                                  }
                                  i = j;
                              }
                              const uintptr_t base = (uintptr_t)GetModuleHandleW(NULL);
                              fprintf(stderr, "[fixsite]");
                              for (int k = 0; k < 12 && top_n[k]; ++k) fprintf(stderr, " %llx:%d", (unsigned long long)(top_a[k] - base), top_n[k]);
                              fprintf(stderr, "\n");
                          }
                      } }
                    /* [GT6 0186] SPU_IB_COUNT=1: the indirect branches of the SPU code - about how many in 5 s, and among
                     * the last 4096 the functions they land in ("to") and where they are made ("from"), as exe offsets;
                     * "s<image>:<pc>" = one that did not go through the fast path */
                    { static int ic = -1;
                      if (ic < 0) { const char* e = getenv("SPU_IB_COUNT"); ic = (e && *e && strcmp(e, "0") != 0) ? 1 : 0; g_spu_ib_count = ic; }
                      if (ic && secs % 5 == 0) {
                          static unsigned n0 = 0; const unsigned n1 = g_spu_ib_ring_n;
                          static uintptr_t ib_v[2][4096];
                          for (int i = 0; i < 4096; i++) { ib_v[0][i] = g_spu_ib_ring[2 * i]; ib_v[1][i] = g_spu_ib_ring[2 * i + 1]; }
                          fprintf(stderr, "[ib] indirect branches in the last 5 s: about %u\n", n1 - n0); n0 = n1;
                          const uintptr_t base = (uintptr_t)GetModuleHandleW(NULL);
                          for (int w = 0; w < 2; w++) {
                              uintptr_t* v = ib_v[w];
                              std::sort(v, v + 4096);
                              uintptr_t top_a[16] = {0}; int top_n[16] = {0};
                              for (int i = 0; i < 4096;) {
                                  int j = i; while (j < 4096 && v[j] == v[i]) ++j;
                                  const int n = j - i;
                                  if (v[i] && n > top_n[15]) {
                                      int k = 15; while (k > 0 && n > top_n[k - 1]) { top_n[k] = top_n[k - 1]; top_a[k] = top_a[k - 1]; --k; }
                                      top_n[k] = n; top_a[k] = v[i];
                                  }
                                  i = j;
                              }
                              fprintf(stderr, w ? "[ibsite] from" : "[ibsite] to");
                              for (int k = 0; k < 16 && top_n[k]; ++k) {
                                  const unsigned long long a = (unsigned long long)top_a[k];
                                  if (a >> 62) fprintf(stderr, " s%u:%05llx:%d", (unsigned)((a >> 32) & 0xFFFFu), a & 0xFFFFFFFFull, top_n[k]);
                                  else fprintf(stderr, " %llx:%d", (unsigned long long)(top_a[k] - base), top_n[k]);
                              }
                              fprintf(stderr, "\n");
                          }
                      } } }
                  vbt_t0 = vbt_n;
                  g_present_n = 0; g_present_sum_us = 0; g_present_max_us = 0;
                  fw0 = fw; fn0 = fn;
                  perf_f0 = f; perf_last = now; perf_next += qpf.QuadPart;
                  if (now >= perf_next) perf_next = now + qpf.QuadPart;
              }
          } }

        int fired = 0;
        while (!s_vbt_on && (long long)(now - next_tick) >= 0 && fired < 240) {
            cellGcmTickVBlank();
            cellGcmTickFlip();
            vbt_note_beat(now, qpf.QuadPart);
            if (rsx_ok && cellGcm_take_flip_pending()) {
                s_last_pending_present = now;
                present_guest_frame();
                last_flip = cellGcm_flip_request_count();
            }
            if (rsx_ok) cellGcm_rsx_process_fifo();
            next_tick += period;
            fired++;
        }
        if (fired >= 240) next_tick = now;

        if (rsx_ok) {
            if (cellGcm_take_flip_pending()) {
                s_last_pending_present = now;
                present_guest_frame();
                last_flip = cellGcm_flip_request_count();
            }
            { const unsigned long long pf0 = ps3_qpc_us();
              cellGcm_rsx_process_fifo();
              if (s_rsx_live) rsx_live_draw_reports_tick();   /* ZPASS counts the title may be waiting for [0056] */
              const unsigned long long pf1 = ps3_qpc_us();
              g_fifo_busy_us += pf1 - pf0;
              /* a handler this pass (or an earlier one) left pending: see g_gt6_gcm_nudge */
              if (g_gt6_gcm_nudge < 0) { const char* e = getenv("GT6_GCM_NUDGE"); InterlockedExchange(&g_gt6_gcm_nudge, (e && *e == '0') ? 0 : 1); }
              static unsigned long long nudge_last = 0;
              if (g_gt6_gcm_nudge > 0 && cellGcm_handlers_pending() && pf1 - nudge_last >= 100) {
                  nudge_last = pf1;
                  g_gcm_nudges++;
                  ppu_lwcond_wake_all();
              } }

            /* Pump at most once per 12 ms (~83 Hz) by default. Keyboard and HID/XInput
             * polling are independent. GT6_PUMP_US wins, GT6_PUMP_EVERY_PASS bypasses
             * the interval, and GT6_PUMP_FAST_0185=0 restores the 4 ms default. */
            int pump_rc = 0;
            { static unsigned long long pump_next = 0; static int every = -1; static unsigned long long pump_us = 0;
              if (every < 0) {
                  const char* e = getenv("GT6_PUMP_EVERY_PASS");
                  every = (e && *e == '1') ? 1 : 0;
                  const char* p = getenv("GT6_PUMP_US");
                  const char* fast = getenv("GT6_PUMP_FAST_0185");
                  long v = p ? strtol(p, nullptr, 10) : (fast && *fast == '0' ? 4000 : 12000);
                  pump_us = (unsigned long long)(v < 250 ? 250 : v > 16000 ? 16000 : v);
              }
              const unsigned long long t_us = ps3_qpc_us();
              if (every || t_us >= pump_next) {
                  pump_next = t_us + pump_us;
                  pump_rc = s_rsx_live ? rsx_null_backend_pump_messages() : rsx_d3d12_backend_pump_messages();
              } }
            if (pump_rc != 0) {
                rsx_ok = 0;
                if (s_rsx_live) {
                    uint32_t wvp = 0, wfp = 0, wskip = 0, wact = 0;
                    rsx_live_draw_shds_warmup_stats(&wvp, &wfp, &wskip, &wact);
                    fprintf(stderr, "[gt6-shds] warmup summary: vp_compiled=%u fp_compiled=%u skipped_cached=%u active=%u\n",
                            wvp, wfp, wskip, wact);
                    gt6_unbind_video76(&s_shds_bound, &s_up_bound);
                }
                gt6_perf_ctx_dump_summary();
                gt6_wave2_stop();
                gt6_owner190_shutdown();
                gt6_perf190_shutdown();
                ps3_host_quit("window closed");
                continue;
            }
            /* [GT6 0211] The first seconds are black while the game boots and builds its first pipelines, and a user took
             * that for a crash and closed the window (issue #36). Until the first real frame is presented the caption says
             * so (the engine's own once-a-second "FPS: 0.00" caption is overwritten again within 50 ms); at the first
             * frame the normal caption comes back and the log says how long it took. */
            { static int boot_done = 0; static unsigned long long boot_set = 0;
              if (!boot_done && rsx_ok) {
                  const int shown = s_rsx_live ? (rsx_live_draw_get_frames() > 0 || rsx_live_draw_get_present_fps() > 0.0)
                                               : (cellGcm_flip_request_count() > 0);
                  HWND hw = s_rsx_live ? (HWND)rsx_null_backend_get_hwnd() : nullptr;
                  if (shown) {
                      boot_done = 1;
                      FILETIME ct, et, kt, ut, nt; GetSystemTimeAsFileTime(&nt);
                      double secs = -1.0;
                      if (GetProcessTimes(GetCurrentProcess(), &ct, &et, &kt, &ut)) {
                          const unsigned long long a = ((unsigned long long)ct.dwHighDateTime << 32) | ct.dwLowDateTime;
                          const unsigned long long b = ((unsigned long long)nt.dwHighDateTime << 32) | nt.dwLowDateTime;
                          secs = (double)(b - a) / 1e7;
                      }
                      printf("[boot] first frame after %.1f s\n", secs);
                      fflush(stdout);
                      if (hw) SetWindowTextA(hw, title);
                  } else if (hw) {
                      const unsigned long long t_us = ps3_qpc_us();
                      if (t_us >= boot_set) {
                          boot_set = t_us + 50000;
                          SetWindowTextA(hw, "Gran Turismo 6 - starting... (the first start can take a minute, the screen stays black for the first seconds)");
                      }
                  }
              } }
            /* Fallback present on a flip REQUEST: only when flips do not arrive through the FIFO
             * (boot, or a flip that never reaches it). See the Sakatsuku port's notes. */
            unsigned fc = cellGcm_flip_request_count();
            const int fifo_flips_live = s_last_pending_present &&
                                        (now - s_last_pending_present) < qpf.QuadPart / 10;
            if (fc != last_flip && !fifo_flips_live) {
                present_guest_frame();
                last_flip = fc;
            } else if (fc == 0) {
                if (!s_rsx_live) rsx_d3d12_backend_present();
            }
        }
    }
    return 0;
}

/* ---------------------------------------------------------------------------
 * VFS root
 * -----------------------------------------------------------------------*/
static char s_vfs_root[1024];

static void derive_vfs_root(const char* elf)
{
    const char* env = getenv("PS3_VFS_ROOT");
    if (env && *env) { ppu_vfs_root = env; return; }
    /* <root>/EMAIN.ELF -> <root>/dev_bdvd */
    strncpy(s_vfs_root, elf, sizeof s_vfs_root - 16);
    for (char* p = s_vfs_root; *p; p++) if (*p == '\\') *p = '/';
    char* s = strrchr(s_vfs_root, '/');
    if (s) *s = 0; else strcpy(s_vfs_root, ".");
    strcat(s_vfs_root, "/dev_bdvd");
    ppu_vfs_root = s_vfs_root;
}

/* ---------------------------------------------------------------------------
 * Guest VM
 * -----------------------------------------------------------------------*/
/* gt6_host.cpp: a fault inside a region the game pages itself (sys_mmapper page
 * fault notification). Returns 1 when it handled the fault. */
extern "C" int gt6_page_fault(EXCEPTION_POINTERS* ep, uint32_t guest_addr);
extern "C" int gt6_watch_trap(EXCEPTION_POINTERS* ep, uint32_t guest_addr);   /* GT6_WATCH_COMMIT (diagnostic) */

/* Demand-paging for the flat VM: reserve the whole 4 GB guest space and commit
 * each 64 KB page on first access. */
static LONG WINAPI vm_commit_veh(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        ULONG_PTR fault = ep->ExceptionRecord->ExceptionInformation[1];
        uintptr_t base  = (uintptr_t)vm_base;
        if (vm_base && fault >= base && fault < base + VM_SIZE) {
            if (gt6_watch_trap(ep, (uint32_t)(fault - base))) return EXCEPTION_CONTINUE_EXECUTION;
            if (gt6_page_fault(ep, (uint32_t)(fault - base))) return EXCEPTION_CONTINUE_EXECUTION;
            void* page = (void*)(fault & ~(uintptr_t)0xFFFF);
            if (VirtualAlloc(page, 0x10000, MEM_COMMIT, PAGE_READWRITE))
                return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/* A stack that ran out (0xC00000FD, a crash of 2026-11-20 20:01 on the game's main thread): a guest loop made of
 * tail calls that the lift turned into host calls, or a wait that never ends - on the console it would stand still,
 * here every turn of it costs host stack. The functions that call each other are named by the stack itself: the
 * return addresses nearest its top are printed as offsets in the executable (tools\stack_cycle.py names them from
 * the .map and shows what repeats). This runs on the thread that overflowed; the runtime gives every guest thread a
 * 256 KB guarantee for exactly this (sys_ppu_thread.c). */
static void crash_report_stack(const EXCEPTION_POINTERS* ep, uintptr_t mod)
{
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)(mod + ((const IMAGE_DOS_HEADER*)mod)->e_lfanew);
    const uintptr_t end = mod + nt->OptionalHeader.SizeOfImage;
    const NT_TIB* tib = (const NT_TIB*)NtCurrentTeb();
    const uintptr_t sp = (uintptr_t)ep->ContextRecord->Rsp & ~(uintptr_t)7, base = (uintptr_t)tib->StackBase;
    fprintf(stderr, "[crash] stack overflow: %.1f MB of stack in use (base %p, sp %p); return addresses from the top, exe+:\n",
            sp < base ? (double)(base - sp) / 1048576.0 : 0.0, (void*)base, (void*)sp);
    if (sp >= base || base - sp > ((uintptr_t)1 << 32))
        return;   /* not this thread's own stack (a fiber's): nothing to walk by these bounds */
    int n = 0;
    uintptr_t page = 0;
    for (const uintptr_t* p = (const uintptr_t*)sp; (uintptr_t)p < base && n < 384; p++) {
        if (((uintptr_t)p & ~(uintptr_t)0xFFF) != page) {   /* each page once: committed and no guard page */
            MEMORY_BASIC_INFORMATION mbi;
            page = (uintptr_t)p & ~(uintptr_t)0xFFF;
            if (!VirtualQuery((void*)page, &mbi, sizeof mbi) || mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
                p = (const uintptr_t*)(page + 0x1000) - 1;
                continue;
            }
        }
        const uintptr_t v = *p;
        if (v > mod + 0x1000 && v < end) {
            fprintf(stderr, "%s%llX", n % 16 ? " " : (n ? "\n[crash]  " : "[crash]  "), (unsigned long long)(v - mod));
            n++;
        }
    }
    fprintf(stderr, "\n");
}

/* An exception nobody handled: say where, so that a silent exit code 0xC0000005 can be found in the .map file. */
static LONG WINAPI crash_report(EXCEPTION_POINTERS* ep)
{
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    const uintptr_t mod = (uintptr_t)GetModuleHandleA(NULL), ip = (uintptr_t)er->ExceptionAddress;
    fprintf(stderr, "[crash] code=0x%08lX at %p (exe+0x%llX) access=%llu addr=0x%llX guest=0x%llX tid=%lu\n",
            er->ExceptionCode, er->ExceptionAddress, (unsigned long long)(ip - mod),
            er->NumberParameters >= 2 ? (unsigned long long)er->ExceptionInformation[0] : 0ull,
            er->NumberParameters >= 2 ? (unsigned long long)er->ExceptionInformation[1] : 0ull,
            er->NumberParameters >= 2 ? (unsigned long long)(er->ExceptionInformation[1] - (uintptr_t)vm_base) : 0ull,
            GetCurrentThreadId());
    if (er->ExceptionCode == EXCEPTION_STACK_OVERFLOW)
        crash_report_stack(ep, mod);
    fflush(stderr); fflush(stdout);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* Log host stack RVAs and flush stderr before fatal CRT/C++ termination so
 * UCRT fast-fail paths (0xC0000409) never exit silently with an empty log. */
static void gt6_log_fatal_rvas(void)
{
    void* frames[20];
    const USHORT n = CaptureStackBackTrace(1, 20, frames, NULL);
    const uintptr_t mod = (uintptr_t)GetModuleHandleA(NULL);
    fprintf(stderr, " rvas:");
    for (USHORT i = 0; i < n && i < 16; i++)
        fprintf(stderr, " %llX", (unsigned long long)((uintptr_t)frames[i] - mod));
    fprintf(stderr, "\n");
    fflush(stderr);
    fflush(stdout);
}

#ifdef _MSC_VER
static void __cdecl gt6_invalid_parameter_handler(const wchar_t* expr, const wchar_t* func,
                                                  const wchar_t* file, unsigned int line,
                                                  uintptr_t reserved)
{
    (void)reserved;
    fprintf(stderr, "[gt6-fatal] invalid CRT parameter (tid=%lu line=%u expr=%ls func=%ls file=%ls)",
            GetCurrentThreadId(), line,
            expr ? expr : L"<none>", func ? func : L"<none>", file ? file : L"<none>");
    gt6_log_fatal_rvas();
    TerminateProcess(GetCurrentProcess(), 0xC0000409u);
}

static void __cdecl gt6_purecall_handler(void)
{
    fprintf(stderr, "[gt6-fatal] pure virtual call (tid=%lu)", GetCurrentThreadId());
    gt6_log_fatal_rvas();
    TerminateProcess(GetCurrentProcess(), 0xC0000409u);
}
#endif

static void gt6_terminate_handler(void)
{
    const char* what = "unknown";
    if (std::exception_ptr ep = std::current_exception()) {
        try {
            std::rethrow_exception(ep);
        } catch (const std::exception& ex) {
            what = ex.what() ? ex.what() : "std::exception";
        } catch (...) {
            what = "non-std exception";
        }
    }
    fprintf(stderr, "[gt6-fatal] std::terminate (tid=%lu): %s", GetCurrentThreadId(), what);
    gt6_log_fatal_rvas();
    TerminateProcess(GetCurrentProcess(), 0xC0000409u);
}

static void gt6_install_fatal_handlers(void)
{
#ifdef _MSC_VER
    _set_invalid_parameter_handler(gt6_invalid_parameter_handler);
    _set_purecall_handler(gt6_purecall_handler);
#endif
    std::set_terminate(gt6_terminate_handler);
}

static bool alloc_guest_vm(void)
{
    AddVectoredExceptionHandler(1, vm_commit_veh);
    /* MEM_WRITE_WATCH: the live renderer re-hashes a cached texture / vertex range only when its
     * pages were written. PS3_VM_WRITE_WATCH=0 reserves without it. */
    { const char* e = getenv("PS3_VM_WRITE_WATCH");
      if (!(e && *e == '0'))
          vm_base = (uint8_t*)VirtualAlloc(NULL, VM_SIZE, MEM_RESERVE | MEM_WRITE_WATCH, PAGE_READWRITE); }
    if (!vm_base)
        vm_base = (uint8_t*)VirtualAlloc(NULL, VM_SIZE, MEM_RESERVE, PAGE_READWRITE);
    ppu_vm_size = 0;              /* the whole space is backed; no OOB guard needed */
    return vm_base != nullptr;
}

static void harness_guest_caller(uint32_t opd, uint64_t a0, uint64_t a1,
                                 uint64_t a2, uint64_t a3, uint64_t a4,
                                 uint64_t a5, uint64_t a6, uint64_t a7)
{
    ppu_guest_call(opd, a0, a1, a2, a3, a4, a5, a6, a7);
}

/* ---------------------------------------------------------------------------
 * The port's own folders
 * -----------------------------------------------------------------------*/
/* The port is one self-contained folder; nothing outside it is read or written:
 *     <root>\build-release\GT6Recomp.exe      (or <root>\GT6Recomp.exe in a release package)
 *     <root>\game\EMAIN.ELF                   the game's main executable
 *     <root>\game\dev_bdvd  dev_hdd0  dev_hdd1  dev_flash      the console's mount points
 * Started with no argument the exe finds <root> from its own place, so a double click runs the game from any
 * working directory and with no environment. An ELF given as argument makes that file's folder the game folder
 * (the working directory is then left alone), and each PS3_* variable still overrides its own folder. */
static char s_game_elf[1024];
static char s_game_dir[1024];

/* The checkout uses game.path; the standalone package keeps its own game/. */
static bool locate_routed_game(const char* root)
{
    char route_file[1100], relative[1024];
    snprintf(route_file, sizeof route_file, "%s\\game.path", root);
    FILE* f = fopen(route_file, "rb");
    if (!f) return false;
    const bool read = fgets(relative, sizeof relative, f) != NULL;
    fclose(f);
    if (!read) return false;
    relative[strcspn(relative, "\r\n")] = 0;
    if (!*relative || relative[0] == '/' || relative[0] == '\\' || strchr(relative, ':')) return false;
    const int n = snprintf(s_game_elf, sizeof s_game_elf, "%s\\%s\\EMAIN.ELF", root, relative);
    return n > 0 && n < (int)sizeof s_game_elf && GetFileAttributesA(s_game_elf) != INVALID_FILE_ATTRIBUTES;
}

static void default_dir(const char* var, const char* sub)
{
    const char* e = getenv(var);
    if (e && *e) return;
    char p[1100];
    snprintf(p, sizeof p, "%s\\%s", s_game_dir, sub);
    _putenv_s(var, p);
}

static const char* locate_game(const char* elf_arg)
{
    if (elf_arg && *elf_arg) {
        if (!GetFullPathNameA(elf_arg, (DWORD)sizeof s_game_elf, s_game_elf, NULL))
            snprintf(s_game_elf, sizeof s_game_elf, "%s", elf_arg);
    } else {
        char root[1024];
        DWORD n = GetModuleFileNameA(NULL, root, (DWORD)sizeof root);
        if (!n || n >= sizeof root) strcpy(root, ".\\GT6Recomp.exe");
        char* s = strrchr(root, '\\');
        if (s) *s = 0;
        if (!locate_routed_game(root))
            snprintf(s_game_elf, sizeof s_game_elf, "%s\\game\\EMAIN.ELF", root);
        if (GetFileAttributesA(s_game_elf) == INVALID_FILE_ATTRIBUTES && (s = strrchr(root, '\\')) != NULL) {
            *s = 0;                                    /* the exe sits in <root>\build-release */
            if (!locate_routed_game(root))
                snprintf(s_game_elf, sizeof s_game_elf, "%s\\game\\EMAIN.ELF", root);
        }
        SetCurrentDirectoryA(root);    /* files with a relative name stay inside the port's folder */
    }
    snprintf(s_game_dir, sizeof s_game_dir, "%s", s_game_elf);
    for (char* p = s_game_dir; *p; p++) if (*p == '/') *p = '\\';
    char* s = strrchr(s_game_dir, '\\');
    if (s) *s = 0; else strcpy(s_game_dir, ".");
    default_dir("PS3_VFS_ROOT", "dev_bdvd");
    default_dir("PS3_HDD0_ROOT", "dev_hdd0");
    default_dir("PS3_HDD1_ROOT", "dev_hdd1");
    default_dir("PS3_DEV_FLASH", "dev_flash");
    default_dir("GT6_PRX_DIR", "firmware");
    return s_game_elf;
}

int main(int argc, char** argv)
{
    /* Install crash + CRT/C++ fatal handlers and initialize stdio buffering
     * BEFORE any worker thread starts writing to stdout/stderr (preventing
     * UCRT setvbuf races and ensuring 0xC0000409 paths leave a [gt6-fatal]
     * line in stderr). crash_report is installed before ps3_stdio_init() so
     * ps3_stdio_on_crash chains into it and flushes before/after. */
    SetUnhandledExceptionFilter(crash_report);
    gt6_install_fatal_handlers();
    ps3_stdio_init();

    const char* elf = locate_game(argc > 1 ? argv[1] : NULL);

#pragma comment(lib, "winmm.lib")
    timeBeginPeriod(1);
    /* Opt out of Windows 11 power throttling (EcoQoS ignores the 1 ms timer resolution for a
     * hidden or occluded window). GT6_POWER_THROTTLING=1 keeps Windows' default. */
    {
        const char* pt = getenv("GT6_POWER_THROTTLING");
        if (!(pt && *pt == '1')) {
            typedef struct { ULONG Version, ControlMask, StateMask; } power_state;
            typedef BOOL (WINAPI *spi_fn)(HANDLE, int, LPVOID, DWORD);
            spi_fn spi = (spi_fn)(void (*)(void))GetProcAddress(
                GetModuleHandleA("kernel32.dll"), "SetProcessInformation");
            power_state s = { 1, 0x1 | 0x4, 0 };
            if (spi) spi(GetCurrentProcess(), 4, &s, (DWORD)sizeof s);
        }
    }

    /* Defaults a plain start needs (the environment still overrides each):
     * argv[0] as the loader EBOOT hands it to EMAIN, and the live renderer. */
    if (!getenv("PS3_BOOT_PATH")) _putenv_s("PS3_BOOT_PATH", "/dev_hdd0/game/BCES01893/USRDIR/EMAIN.SELF");
    /* [GT6 0141] THE GAME'S LANGUAGE (public issue #15): the runtime tells the game Windows' display language; the
     * launcher's Settings -> Language can name another ("GameLang" of the menu's settings file). PS3_LANG in the
     * environment goes first, as before. */
    { const char* e = getenv("PS3_LANG");
      char code[8];
      if (!(e && *e) && gt6_menu_setting_game_language(code, (int)sizeof code)) {
          _putenv_s("PS3_LANG", code);
          fprintf(stderr, "[gt6] game language: %s (the settings file's GameLang)\n", code);
      } }
    /* [GT6 0114] LAN MODE (Settings -> Network; public issue #6, and Mabec's GT6 PC build for RPCS3 brought GT6's own LAN
     * play back: the game's hidden boot argument "lanmode" - RPCS3's "Process ARGV" - with the network up and no PSN).
     * Each PC also needs a name of its own: the game tells the consoles apart by their Open PSID, which the runtime
     * derives from the player's name (lv2_register.c open_psid) - here the computer's name unless PS3_NP_ONLINE_ID says
     * otherwise. The room's own fixes are the bridge's (gt6_trainer.cpp lan_*). GT6_LAN=0/1 overrides the switch. */
    { const char* e = getenv("GT6_LAN");
      const int lan = e && *e ? atoi(e) != 0 : gt6_menu_setting_lan_mode() != 0;
      if (lan) {
          g_gt6_lan = 1;
          if (!getenv("PS3_ARGV")) _putenv_s("PS3_ARGV", "lanmode");
          if (!getenv("PS3_NET_ONLINE")) _putenv_s("PS3_NET_ONLINE", "1");
          if (!getenv("PS3_NP_ONLINE_ID")) {
              char name[17] = {0}; int n = 0;
              const char* pc = getenv("COMPUTERNAME");
              for (; pc && *pc && n < 16; pc++)
                  if (isalnum((unsigned char)*pc) || *pc == '-' || *pc == '_') name[n++] = *pc;
              if (n < 3 || !isalpha((unsigned char)name[0])) { memmove(name + 3, name, 13); memcpy(name, "GT6", 3); name[16] = 0; }
              _putenv_s("PS3_NP_ONLINE_ID", name);
          }
          fprintf(stderr, "[gt6] LAN mode: boot argument \"%s\", network on, player \"%s\"\n", getenv("PS3_ARGV"), getenv("PS3_NP_ONLINE_ID"));
      } }
    /* Match the packaged SGX scheduling on a direct EXE launch as well.
     * A full FIFO without backpressure discards the oldest PCM block. */
    if (!getenv("GT6_AUDIO_FIFO_WAIT")) _putenv_s("GT6_AUDIO_FIFO_WAIT", "1");
    if (!getenv("GT6_AUDIO_FIFO_CAP")) _putenv_s("GT6_AUDIO_FIFO_CAP", "8");
    if (!getenv("GT6_AUDIO_PERSISTENT_WORKER")) _putenv_s("GT6_AUDIO_PERSISTENT_WORKER", "1");
    if (!getenv("RSX_LIVE_DRAW")) _putenv_s("RSX_LIVE_DRAW", "1");
    /* Retain unchanged vertex arrays on the GPU. LD_VTX_SLAB=0 keeps the
     * ordinary upload path available for diagnosis and comparison. */
    if (!getenv("LD_VTX_SLAB")) _putenv_s("LD_VTX_SLAB", "1");
    /* Pipelines for depth-tested geometry are built off the drawing thread and the draw waits the few frames that
     * takes (rsx_live_draw.c, "Asynchronous pipelines"): a first visit to a track used to build over a hundred of
     * them inside single frames - a minute at 7-30 frames a second with stops of several seconds (b9_as_off);
     * with this it is about ten seconds at 25 and no stop (b10_on1), the scene filling in during the first of them.
     * LD_ASYNC_PSO=0 = the synchronous path. Six pipeline workers (and six compile workers) at lower priority. */
    if (!getenv("LD_ASYNC_PSO")) _putenv_s("LD_ASYNC_PSO", "1");
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    if (!getenv("LD_PSO_PREWARM_THREADS")) {
        /* Scale background compile workers to half the logical processors,
         * clamped to [2, 6], so 4-8 thread laptops do not saturate all cores
         * while 12+ thread desktops stay at 6 workers. */
        DWORD workers = si.dwNumberOfProcessors / 2u;
        if (workers < 2u) workers = 2u;
        if (workers > 6u) workers = 6u;
        char wbuf[16];
        snprintf(wbuf, sizeof(wbuf), "%lu", (unsigned long)workers);
        _putenv_s("LD_PSO_PREWARM_THREADS", wbuf);
    }
    if (!getenv("GT6_LOWCORE_PRIO") && si.dwNumberOfProcessors <= 8u)
        _putenv_s("GT6_LOWCORE_PRIO", "1");
    /* PC default: edge-directed AA on the completed
     * GPU display image. The old SPU path remains GT6_AA=spu. A legacy
     * GT6_NO_MLAA override keeps its old meaning unless GT6_AA is explicit. */
    {
        const char* aa = getenv("GT6_AA");
        const char* legacy = getenv("GT6_NO_MLAA");
        const int explicit_aa = (aa && *aa) || (legacy && *legacy);
        if ((!aa || !*aa) && legacy && *legacy) aa = *legacy == '1' ? "off" : "spu";
        const int spu = aa && !_stricmp(aa, "spu");
        const int off = aa && !_stricmp(aa, "off");
        _putenv_s("GT6_NO_MLAA", spu ? "0" : "1");
        if (explicit_aa || !getenv("LD_GPU_AA"))
            _putenv_s("LD_GPU_AA", (!spu && !off) ? "1" : "0");
        fprintf(stderr, "[gt6] anti-aliasing: %s (GT6_AA=gpu|spu|off, LD_GPU_AA=%s)\n",
                spu ? "original SPU MLAA" : off ? "off" : "GPU display filter",
                getenv("LD_GPU_AA") ? getenv("LD_GPU_AA") : "0");
    }
    /* The game reserves 512 MB of address space for its heap (sys_mmapper_allocate_address, alignment 256 MB) and
     * its page map names a page by (address >> 13) & 0xFFFF, kept sorted: right only when that window starts on a
     * 512 MB boundary, as it does on the console (0x40000000). The runtime's mapper steps over its
     * own windows and returned 0x70000000: blocks in the lower half were not found any more, realloc() returned
     * NULL, and libc's atexit (which leaves its lock held on that path) blocked the next thread that used it. */
    if (!getenv("PS3_MAPPER_SELF_ALIGN")) _putenv_s("PS3_MAPPER_SELF_ALIGN", "1");
    /* [GT6 0144] (public issue #12.) A racing wheel is no game controller to SDL and did nothing in the game; the
     * pad library now plays one as controller 1 by a table (ps3recomp libs\input\cellPad.c, "racing wheels"). The
     * table's file is GT6Wheel.txt beside the exe: read at start, written with the table in use the first time a
     * wheel is found. */
    if (!getenv("PAD_WHEEL_MAP")) {
        char path[1024];
        const DWORD n = GetModuleFileNameA(nullptr, path, (DWORD)sizeof path);
        char* slash = (n && n < sizeof path - 16) ? strrchr(path, '\\') : nullptr;
        if (slash) { strcpy(slash + 1, "GT6Wheel.txt"); _putenv_s("PAD_WHEEL_MAP", path); }
    }
    /* Paths outside every mount point fail as on the console. The game probes "/specdb" and "/database" for
     * development copies of its databases and, unless told they are not mounted, creates and uses them. */
    if (!getenv("PS3_FS_STRICT_MOUNTS")) _putenv_s("PS3_FS_STRICT_MOUNTS", "1");
    /* The render job queue. Each frame's RSX list begins with a jump to itself that the serial SPU job (SPURS
     * workload 6, SPU 0 only) opens when the frame's five parallel jobs have produced the list: the walker stands
     * there for most of a frame, which is not a lost FIFO, so the 50 ms jump-park resync must not skip the list
     * (it would skip the label release at its end too). And the release of label 0x53 at the end of a list, which
     * the last parallel job of the next frame waits for, must not be lost when the walker gets there before the
     * previous one was taken (GCM_LABEL_BANK in cellGcmSys.c): otherwise the first frame whose last job runs on
     * SPU 0 waits for a list that only SPU 0 can open. */
    /* Every MFC channel access of an SPU looks up its MFC engine (mfc_for, spu_channels.c): a shared lock and a
     * walk of the list of engines, unless the runtime's per-thread memo of the last answer is on. GT6's five
     * SPURS threads make millions of such accesses a second (each idle-loop pass alone is a GETLLAR = seven), and a
     * sample of one of them (run235) had 15-21% of its time in that lock. The memo checks a generation that every
     * removal of an engine moves on, so a stale answer is never used. */
    if (!getenv("SPU_MFC_LOOKUP_CACHE")) _putenv_s("SPU_MFC_LOOKUP_CACHE", "1");
    if (!getenv("GCM_PARK_GRACE_MS")) _putenv_s("GCM_PARK_GRACE_MS", "600000");
    if (!getenv("GCM_LABEL_BANK"))    _putenv_s("GCM_LABEL_BANK", "530");
    /* GT6 copies its finished 3D scene into main memory with a 1:1 blit; SPU jobs post-process that copy and
     * write the picture into the display buffer. The pixels have to exist in guest memory for them. */
    if (!getenv("LD_BLIT_DOWNLOAD"))  _putenv_s("LD_BLIT_DOWNLOAD", "1");
    /* With GT6_NO_MLAA the scene goes to the display buffer by the game's own GPU copy (two NV3089 tiles) and
     * nobody reads either buffer's guest memory: the renderer does that copy on the GPU and the 3.7 MB copy of
     * stale guest bytes after it is left out (NV3089_GPU_ONLY, cellGcmSys.c). GT6_AA=spu instead keeps the
     * original post-process, which writes the display buffer in guest memory. */
    { const char* nm = getenv("GT6_NO_MLAA");
      if (nm && *nm == '1' && !getenv("NV3089_GPU_ONLY")) _putenv_s("NV3089_GPU_ONLY", "1"); }
    /* The RSX stream waits for label 0x53 == 0 (the SPUs have written the picture) before it draws the menu over
     * the display buffer, and releases it (:= 1) right after the scene copy. The wait has to be a real wait: without
     * it the menu was drawn first and the stream released the label twice for one take (the old menu freeze). */
    if (!getenv("GCM_SEMA_ACQUIRE"))    _putenv_s("GCM_SEMA_ACQUIRE", "1");
    if (!getenv("GCM_SEMA_ACQUIRE_MS")) _putenv_s("GCM_SEMA_ACQUIRE_MS", "1000");
    /* The game's five-second end-of-frame wait must not expire because the host renderer stalled (see above). */
    { const char* fw = getenv("GT6_FRAME_WAIT");
      if (!(fw && *fw == '0')) g_sys_cond_timeout_hook = gt6_frame_wait_timeout; }
    /* [GT6 0051] The cheaper forms of what the drawing thread does for every draw: on unless LD_FAST=0. The
     * once-a-frame look at guest memory that has long been clean: off unless LD_WW_STATIC=1 (no gain measured).
     * GT6_AB "fast" / "wws" switch them inside a run. */
    { const char* lf = getenv("LD_FAST");
      if (lf && *lf == '0') { g_ld_fast_ab = 0; g_gcm_fast_blit = 0; }
      const char* ws = getenv("LD_WW_STATIC");
      if (ws && *ws == '1') g_ld_wws_ab = 1; }
    /* The car's reflection cube map is rendered face by face into small targets and then sampled as a cube
     * texture with border texels: LD_SURFACE_MIRROR keeps those targets current in guest memory, where the cube
     * decoder reads them (rsx_live_draw.c). Without it the car body is black. It costs several GPU round trips
     * a frame. */
    if (!getenv("LD_SURFACE_MIRROR"))   _putenv_s("LD_SURFACE_MIRROR", "850000");
    /* GT6 uploads data inside RSX memory with the memory-to-memory engine on FIFO subchannel 1 (NV0039,
     * cellGcmSetTransferData) -- among it the instruction words of fragment programs whose constants it then patches
     * every frame. The walker gives subchannel 1 to the 3D engine unless told otherwise, and the copies never
     * happened: those programs read as "empty, constant, ..." and a new nonsense pixel shader was compiled for
     * their draws nearly every frame (cellGcmSys.c, gcm_2d_method). GCM_SUBCH1_2D=0 = as before. */
    if (!getenv("GCM_SUBCH1_2D"))       _putenv_s("GCM_SUBCH1_2D", "1");
    /* cellSaveData keeps saves under <PS3_GAMEDATA_ROOT>/dev_hdd0/home/00000001/savedata and falls back to
     * ./gamedata. Left unset it never found the saves that sit beside the installed game: the game was told there
     * was no save (BCJS37016-GAME6) and went down the first-start path instead of loading it. So follow dev_hdd0. */
    if (!getenv("PS3_GAMEDATA_ROOT")) {
        if (const char* h = getenv("PS3_HDD0_ROOT")) {
            char root[1024];
            snprintf(root, sizeof root, "%s", h);
            size_t n = strlen(root);
            while (n && (root[n - 1] == '\\' || root[n - 1] == '/')) root[--n] = 0;
            if (n > 8 && !_stricmp(root + n - 8, "dev_hdd0") && (root[n - 9] == '\\' || root[n - 9] == '/')) {
                root[n - 9] = 0;
                _putenv_s("PS3_GAMEDATA_ROOT", root);
            }
        }
    }

    /* cellFs's own entry points that take a path (Rename, Unlink ...) translate with a table of their own, whose
     * defaults are ./gamedata/<device> under the working directory - not the roots the sys_fs syscalls use
     * (PS3_HDD0_ROOT ...). Gran Turismo 6 opens and writes through the syscalls and renames through cellFs: what it
     * reads from the disc it copies to <file>.fdupi on the hard disk and then renames to <file>. Every such rename
     * failed ("No such file or directory" - a play log of 2026-11-20: 717 orphaned .fdupi files, 1.9 GB, the
     * same files written again at every race load), and an empty gamedata folder appeared beside the package. The
     * same roots for both now. GT6_CELLFS_ROOTS=0 = as before. */
    { const char* e = getenv("GT6_CELLFS_ROOTS");
      if (!(e && *e == '0')) {
          static const char* const dev[][2] = { {"PS3_HDD0_ROOT", "/dev_hdd0/"}, {"PS3_HDD1_ROOT", "/dev_hdd1/"} };
          for (const auto& d : dev)
              if (const char* h = getenv(d[0]))
                  if (*h) cellfs_add_path_mapping(d[1], h);
      } }

    { const char* e = getenv("GT6_RES");
      const int by_env = e && *e;
      if (by_env ? atoi(e) == 1080 : gt6_menu_setting_full_hd() != 0) {
          g_gt6_res_1080 = 1;
          rsx_live_draw_present_stretch = 1;  /* its 1080p buffer is 1440x1080 for a 16:9 picture */
          cellVideoOut_set_resolution(1);     /* CELL_VIDEO_OUT_RESOLUTION_1080 */
          fprintf(stderr, "[gt6] video output reported as 1080p (%s)\n", by_env ? "GT6_RES=1080" : "the F2 menu's switch");
          /* [GT6 0102] GT6_UPSCALE=1 (= 1920x1080) or <W>x<H>: a real resolution, not a stretch - the game's
           * 1440x1080 scene and display buffers are made W x H on the host and drawn at that size (rsx_live_draw.c,
           * rsx_live_draw_upscale). Everything else (shadow maps, reflection faces, the brightness samples) keeps its
           * size. Not with GT6_AA=spu: the SPU anti-aliasing reads the guest-size picture from guest memory.
           * Without GT6_UPSCALE the F2 menu's switch decides (Settings -> Screen -> Real resolution). A picture larger
           * than the 1920x1080 window is drawn down into it (the present's stretch, linear). */
          { const char* up = getenv("GT6_UPSCALE");
            unsigned uw = 0, uh = 0;
            if (up && *up) {
                if (*up != '0' && sscanf(up, "%ux%u", &uw, &uh) != 2) { uw = 1920; uh = 1080; }
            } else {
                static const unsigned sizes[4][2] = { {0, 0}, {1920, 1080}, {2560, 1440}, {3840, 2160} };
                const int r = gt6_menu_setting_real_res();
                if (r > 0 && r < 4) { uw = sizes[r][0]; uh = sizes[r][1]; }
            }
            const char* nm = getenv("GT6_NO_MLAA");
            if (uw && nm && *nm == '0') {
                fprintf(stderr, "[gt6] GT6_UPSCALE left off: GT6_AA=spu reads the guest-size picture\n");
                uw = uh = 0;
            }
            if (uw >= 1440 && uh >= 1080 && uw <= 7680 && uh <= 4320) {
                rsx_live_draw_upscale_size(1440, 1080);
                rsx_live_draw_upscale_size(1536, 1408);
                rsx_live_draw_upscale((float)uw / 1440.0f, (float)uh / 1080.0f);
                g_gt6_real_res = uw >= 3840 ? 3 : uw >= 2560 ? 2 : 1;
                fprintf(stderr, "[gt6] real resolution %ux%u (%s): the game's 1440x1080 buffers are that large on the host\n", uw, uh,
                        up && *up ? "GT6_UPSCALE" : "the F2 menu's switch");
            } }
      } }

    /* [GT6 0265] The rear-view mirror every other frame (the renderer reads GT6_MIRROR_HALF / LD_MIRROR_HALF): the F2 menu's
     * switch (Settings -> Screen -> Rear-view mirror) sets GT6_MIRROR_HALF=1 when neither variable is in the environment. */
    { const char* g = getenv("GT6_MIRROR_HALF");
      const char* l = getenv("LD_MIRROR_HALF");
      const int by_l = l && *l;                 /* the renderer takes LD_MIRROR_HALF first, as here */
      if (by_l || (g && *g))
          fprintf(stderr, "[gt6] rear-view mirror %s (%s=%s)\n", (by_l ? l : g)[0] == '1' ? "every other frame" : "every frame",
                  by_l ? "LD_MIRROR_HALF" : "GT6_MIRROR_HALF", by_l ? l : g);
      else if (gt6_menu_setting_mirror_half()) {
          _putenv_s("GT6_MIRROR_HALF", "1");
          fprintf(stderr, "[gt6] rear-view mirror every other frame (the F2 menu's switch)\n");
      } }
    /* [GT6 0277] Apply saved SmoothMesh LOD mode at boot (before bridgeReady / when GT6_TRAINER_MENU=0).
     * Explicit GT6_SMOOTH_LOD env still takes precedence inside gt6_frame_timing.h. */
    { const int slod = gt6_menu_setting_smooth_lod();
      gt6_smooth_lod_set_mode(slod);
      if (!getenv("GT6_SMOOTH_LOD")) {
          static const char* const names[4] = { "auto", "showroom", "full", "coarse" };
          fprintf(stderr, "[gt6] SmoothMesh LOD mode: %d (%s, from settings file)\n", slod, names[slod & 3]);
      } }

    printf("=== GT6 native port (ps3recomp) ===\n");

    if (!alloc_guest_vm()) {
        fprintf(stderr, "ERROR: could not allocate the guest address space\n");
        return 1;
    }

    uint32_t entry = ppu_load_elf(elf);
    if (!entry) {
        fprintf(stderr, "ERROR: could not load %s\n"
                        "       (expected beside the exe: game\\EMAIN.ELF with game\\dev_bdvd and game\\dev_hdd0;\n"
                        "        or give the ELF as first argument)\n", elf);
        return 1;
    }

    derive_vfs_root(elf);
    printf("[boot] game folder: %s\n", s_game_dir);
    printf("[boot] VFS root: %s\n", ppu_vfs_root);
    snprintf(s_game_dir_for_shds, sizeof s_game_dir_for_shds, "%s", s_game_dir);
    gt6_menu_apply_boot_video_settings();
    gt6_upscale_host_probe();
    gt6_autodetail_init_0242();
    if (gt6_shds_get_enabled())
        gt6_shds_start_async_scan(s_game_dir_for_shds[0] ? s_game_dir_for_shds : nullptr);

    ppu_recomp_register();   /* lifted function table -> address map */
    ps3_load_prx_modules();  /* lifted system PRX (libsre) + cellGame patch boot */
    ppu_hle_init();          /* firmware import NID -> HLE handlers */
    ppu_sysprx_register();   /* boot-critical CRT */
    ppu_fs_register();       /* cellFs over the game directory */
    if (!g_ppu_fs_open_hook) g_ppu_fs_open_hook = gt6_fs_open_combined_hook;
    lv2_init_syscalls();     /* the lv2 syscall table */
    gt6_install();           /* GT6: syscalls and hooks on top of the tables above */
    gt6_trainer_init();      /* Optional trainer bridge; incompatible images fail closed. */
    /* Suppress overlay menu hook during headless first-start data install. */
    { const char* di = getenv("GT6_DATA_INSTALL");
      if (!(di && *di && *di != '0'))
          gt6_menu_install(); }
    g_ps3_samp_frame_fn = cellGcm_flip_request_count;        /* each sample names the frame the game is building */
    /* SPU code under MXCSR round toward zero + flush-to-zero + denormals-are-zero [0036, 2026-11-16]: the lifted
     * job code then does fa/fs/fm/fma with one native op a vector instead of a widening to double (a third of the
     * SPU threads' busy time in the heavy part of a lap, run239). Same bits either way - the kit's
     * tests/test_spu_float_exact.c (447 M lanes in each mode) and test_spu_float_rz_x86.c. SPU_FLOAT_RZ=0 = off. */
#if defined(GT6_SPU_ASSUME_RZ) && GT6_SPU_ASSUME_RZ
    /* [GT6 0272, Phase 6B-1] the lifted SPU code of this build assumes the mode (cmake GT6_SPU_ASSUME_RZ): always on. */
    { const char* e = getenv("SPU_FLOAT_RZ");
      if (e && *e == '0') fprintf(stderr, "[gt6] SPU_FLOAT_RZ=0 is ignored: this build's SPU code assumes the SPU float mode (round toward zero). Rebuild with -DGT6_SPU_ASSUME_RZ=OFF to turn it off.\n");
      g_spu_float_rz = 1; }
#else
    { const char* e = getenv("SPU_FLOAT_RZ"); g_spu_float_rz = (e && *e == '0') ? 0 : 1; }
#endif
    gt6_perf190_init();
    gt6_owner190_init();
    gt6_owner190_set_job_put_sink(gt6_perf190_note_spu_job_put);
    gcm_wave2_halt_phase_register(gt6_perf190_note_halt_phase);
    gt6_wave2_register_0190_window(
        [](uint64_t qpc_start, uint64_t qpc_end, uint64_t qpc_hz,
           uint32_t flips, uint64_t busy_us, uint64_t halt_us,
           uint64_t k1_n, uint64_t k1_us, uint64_t k2_n, uint64_t k2_us,
           uint64_t k2_to, uint64_t k2_ovl) {
            gt6_perf190_window(qpc_start, qpc_end, qpc_hz, flips, busy_us, halt_us,
                               k1_n, k1_us, k2_n, k2_us, k2_to, k2_ovl);
            gt6_owner190_window(qpc_end, rsx_live_draw_get_frames(), cellGcm_flip_request_count());
        });
    gt6_job189_set_enter_obs_hook(
        [](uint32_t spu_id, uint32_t image_id, uint32_t overlay_id, uint32_t pc, uint32_t packet_ea) {
            if (gt6_owner190_is_active()) {
                gt6_owner190_note_spu_job_begin(spu_id, image_id, overlay_id, pc, packet_ea, 0ull,
                                                cellGcm_flip_request_count(), rsx_live_draw_get_frames(),
                                                gt6_owner190_qpc_now_host());
            }
        });
    gt6_wave2_start();
    ps3_sampler_start();     /* no-op unless PS3_SAMPLE=<ms> or PS3_SAMPLE_MULTI=<names> */

    g_ps3_guest_caller = harness_guest_caller;
    HANDLE fc = CreateThread(NULL, 4u * 1024 * 1024, frame_clock, NULL, 0, NULL);
    if (fc) CloseHandle(fc);
    CreateThread(NULL, 0, freeze_watchdog, NULL, 0, NULL);
    if (getenv("GT6_SPURS_DUMP")) CreateThread(NULL, 0, spurs_dump_thread, NULL, 0, NULL);
    if (const char* bw = getenv("GT6_BOOT_WATCH"))
        if (atoi(bw) > 0) CreateThread(NULL, 0, boot_watch, (LPVOID)(uintptr_t)atoi(bw), 0, NULL);
    if (const char* ta = getenv("GT6_THREADS_AT"))
        if (atof(ta) > 0.0) CreateThread(NULL, 0, threads_at, (LPVOID)ta, 0, NULL);
    ab_start();   /* [GT6 0164] GT6_AB: the in-run A/B */

    printf("\n[boot] dispatching entry OPD 0x%08X (stack top 0x%08X)\n\n", entry, STACK_TOP);

    g_ppu_main_stack_addr = STACK_TOP - STACK_SIZE;
    g_ppu_main_stack_size = STACK_SIZE;

    int rc = ppu_run(entry, STACK_TOP);
    gt6_wave2_stop();
    gt6_owner190_shutdown();
    gt6_perf190_shutdown();
    gt6_perf_ctx_dump_summary();
    printf("\n[boot] ppu_run returned %d (entry function unwound)\n", rc);
    return g_sys_process_exit_called ? (int)g_sys_process_exit_code : 0;
}
