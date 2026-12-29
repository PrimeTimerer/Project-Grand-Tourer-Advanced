/* The game bridge of the in-game menu: native C++ at byte-checked sites of GT6 1.22 EU (tools/trainer_post_lift.py
 * binds them) - the PP lock, the SQL rules of the career and licence unlock, the car names, and two crash guards.
 * Guest PPC instructions are never patched or interpreted by this bridge. */
#include "recompiled/ppu_recomp.h"
#include "gt6_trainer.h"
#include "gt6_headlight_ctrl.h"
#include "gt6_mouse.h"
#include "gt6_perf_ctx.h"
#include "gt6_owner_trace_0190.h"
extern "C" int gt6_scene_interval_game(void);
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "gt6_upscale_cam_0220.h"
extern "C" void rsx_live_draw_upscale_note_race_cam_0231(uint32_t kind);
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <string>
#include <vector>

extern "C" __declspec(dllexport) gt6_trainer_bridge_data gt6_trainer_bridge = {
    {'G','T','6','N','T','R','0','1'}, 1, 64, 0,
    GT6_TRAINER_PAGE, GT6_TRAINER_PAGE2, 0x7F /* bit 6: the race gate */, 0,
    0x4754363132324555ull, 0, 0
};
static_assert(sizeof(gt6_trainer_bridge_data) == 64, "trainer ABI size");
static_assert(offsetof(gt6_trainer_bridge_data, ready) == 36, "trainer ABI layout");

namespace {
constexpr uint32_t P = GT6_TRAINER_PAGE, P2 = GT6_TRAINER_PAGE2;
constexpr uint32_t SQL_BASE = P + 0x20000, SQL_CAP = 0x4000, SQL_SLOTS = 128;
std::atomic<unsigned> next_sql_slot{0};
thread_local int sql_slot = -1;
thread_local uint32_t name_code = 0;
SRWLOCK name_lock = SRWLOCK_INIT, sql_log_lock = SRWLOCK_INIT;

/* Reject memory that is not there before touching game pointers, without setting off the port's lazy commit or the
 * title's own pager: the kernel's copy routine (ReadProcessMemory on this process) fails for such memory instead of
 * faulting. Committed guest memory is always read-write, so one answer serves reads and writes.
 * [2026-11-18] This asked VirtualQuery before, which walks the whole run of pages that share a state - about a
 * millisecond a call inside the 4 GB write-watch reservation (measured on the renderer's side, run251) - and the
 * hook sites ask at every physics step of a car, the SQL site at every statement. */
bool probe(uint64_t address) {
    uint8_t b; SIZE_T n = 0;
    return ReadProcessMemory(GetCurrentProcess(), vm_base + address, &b, 1, &n) && n == 1;
}
bool range(uint64_t address, size_t size, bool writing = false) {
    (void)writing;
    if (!vm_base || address < 0x10000 || address + size > 0x100000000ull || !size) return false;
    const uint64_t last = address + size - 1;
    if (!probe(address)) return false;
    for (uint64_t a = (address | 0xFFFull) + 1; a <= last; a += 0x1000) if (!probe(a)) return false;
    return true;
}
uint32_t r32(uint32_t a) {
    uint32_t raw;
    if ((a & 3) == 0) raw = __atomic_load_n((const uint32_t*)(vm_base + a), __ATOMIC_ACQUIRE);
    else memcpy(&raw, vm_base + a, 4);
    return _byteswap_ulong(raw);
}
void w32(uint32_t a, uint32_t value) {
    const uint32_t raw = _byteswap_ulong(value);
    if ((a & 3) == 0) __atomic_store_n((uint32_t*)(vm_base + a), raw, __ATOMIC_RELEASE);
    else memcpy(vm_base + a, &raw, 4);
}
float rf32(uint32_t a) { uint32_t u = r32(a); float f; memcpy(&f, &u, 4); return f; }
void wf32(uint32_t a, float f) { uint32_t u; memcpy(&u, &f, 4); w32(a, u); }
bool ready() { return __atomic_load_n(&gt6_trainer_bridge.ready, __ATOMIC_ACQUIRE) != 0; }
bool active() {
    if (!ready()) return false;
    const uint32_t tick = r32(P + 0x44);
    return tick != 0 && (uint32_t)((uint32_t)GetTickCount64() - tick) <= 30000u;
}
bool read_cstr(uint32_t addr, size_t cap, std::string& out) {
    out.clear();
    uint64_t cur = addr;
    char page[0x1000];
    while (out.size() < cap && cur >= 0x10000 && cur < 0x100000000ull) {
        /* a page at a time through the kernel's copy (see range): no fault, no region walk */
        const size_t n = (size_t)std::min<uint64_t>(
            std::min<uint64_t>(0x1000 - (cur & 0xFFF), cap - out.size()), 0x100000000ull - cur);
        SIZE_T got = 0;
        if (!n || !ReadProcessMemory(GetCurrentProcess(), vm_base + cur, page, n, &got) || got != n) return false;
        const char* nul = (const char*)memchr(page, 0, n);
        if (nul) { out.append(page, nul - page); return true; }
        out.append(page, n); cur += n;
    }
    return false;
}
bool bounded_field(const uint8_t* p, size_t n, std::string& out) {
    const auto* end = (const uint8_t*)memchr(p, 0, n);
    if (!end) return false;
    out.assign((const char*)p, end - p); return true;
}
bool sub_replace(std::string& sql, const std::string& pat, const std::string& repl) {
    if (pat.empty()) return false;
    const auto pos = sql.find(pat);
    if (pos == std::string::npos || sql.size() - pat.size() + repl.size() >= SQL_CAP) return false;
    sql.replace(pos, pat.size(), repl); return true;
}
void sql_prepare(ppu_context* c) {
    if (!active()) return;
    const uint32_t count = r32(P2);
    const bool log = r32(P2 + 4) != 0;
    const bool lng = false;
    if ((!count && !log && !lng) || count > 15) return;
    std::string sql;
    const uint32_t input = (uint32_t)c->gpr[4];
    const int32_t input_len = (int32_t)c->gpr[5];
    if (input_len >= 0) {
        if ((uint32_t)input_len >= SQL_CAP || !input_len || !range(input, (uint32_t)input_len)) return;
        const char* p = (const char*)vm_base + input;
        const char* nul = (const char*)memchr(p, 0, (uint32_t)input_len);
        sql.assign(p, nul ? (size_t)(nul - p) : (size_t)input_len);
    } else if (!read_cstr(input, SQL_CAP, sql)) return;
    if (log) {
        AcquireSRWLockExclusive(&sql_log_lock);
        const uint32_t n = r32(P2 + 8), a = P2 + 0x2000 + ((n & 63) << 8);
        const size_t len = std::min<size_t>(255, sql.size());
        memcpy(vm_base + a, sql.data(), len); vm_base[a + len] = 0;
        w32(P2 + 8, n + 1);
        ReleaseSRWLockExclusive(&sql_log_lock);
    }
    if (!count && !lng) return;
    /* Rules are published by count-last. A second stable snapshot rejects
     * concurrent UI updates instead of observing half-written strings. */
    std::array<uint8_t, 15 * 0x200> data{}, check{};
    if (count) {
        memcpy(data.data(), vm_base + P2 + 0x10, count * 0x200);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (r32(P2) != count) return;
        memcpy(check.data(), vm_base + P2 + 0x10, count * 0x200);
        if (memcmp(data.data(), check.data(), count * 0x200) || r32(P2) != count) return;
    }
    bool changed = false;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* p = data.data() + i * 0x200;
        uint32_t mode; memcpy(&mode, p, 4); mode = _byteswap_ulong(mode);
        if (mode == 5 || mode > 3) continue;
        std::string pat, repl;
        if (!bounded_field(p + 4, 0xFC, pat) || !bounded_field(p + 0x100, 0x100, repl)) continue;
        if (mode == 0 || mode == 1) {
            if (mode == 0 ? sql == pat : sql.compare(0, pat.size(), pat) == 0) {
                sql = repl; changed = true; break;
            }
        } else if (sub_replace(sql, pat, repl)) {
            changed = true;
            if (mode == 3 && i + 1 < count) {
                const uint8_t* q = p + 0x200;
                if (bounded_field(q + 4, 0xFC, pat) && bounded_field(q + 0x100, 0x100, repl))
                    sub_replace(sql, pat, repl);
            }
            break;
        }
    }
    if (!changed || sql.size() >= SQL_CAP || !active()) return;
    if (sql_slot == -1) {
        const unsigned slot = next_sql_slot.fetch_add(1, std::memory_order_relaxed);
        sql_slot = slot < SQL_SLOTS ? (int)slot : -2;
    }
    if (sql_slot < 0) return; // Exhaustion leaves the original statement intact.
    const uint32_t out = SQL_BASE + (uint32_t)sql_slot * SQL_CAP;
    memcpy(vm_base + out, sql.c_str(), sql.size() + 1);
    c->gpr[4] = out; c->gpr[5] = UINT64_MAX;
}
}

extern "C" int gt6_trainer_init(void) {
    if (ready()) return gt6_trainer_bridge.guest_base == (uint64_t)(uintptr_t)vm_base;
    if (!vm_base) return 0;
    constexpr uint32_t signatures[][2] = {
        {0x003D31D4u,0xC02B1D1Cu},{0x003D3224u,0xC02B1D20u},
        {0x00C063D4u,0x7CC83378u},{0x000EDDF0u,0x38A00100u},
        {0x000EDDFCu,0x7FA4EB78u},
        {0x002F6B84u,0xD1890004u},{0x002F71BCu,0xD00B0020u},
        {0x00A0BDACu,0x7C63F038u},{0x00A0BF50u,0x7C63F038u},{0x0081715Cu,0x4807972Du},{0x00B69768u,0x807F0024u},
        {0x009E66B0u,0x5463063Eu},{0x003C25CCu,0x7D800026u},{0x0068A334u,0x7D800026u},{0x00AFA9F0u,0x2F830000u},
        {0x005CB2ECu,0x7FA407B4u},{0x005CB420u,0x7FE3FB78u},{0x005B7E44u,0x7D800026u},
    };
    for (const auto& s : signatures) if (!range(s[0], 4) || r32(s[0]) != s[1]) {
        fprintf(stderr, "[trainer] disabled: unsupported EMAIN instruction at %08X\n", s[0]); return 0;
    }
    uintptr_t cur = (uintptr_t)vm_base + P;
    const uintptr_t end = cur + GT6_TRAINER_WINDOW_SIZE;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION m{};
        if (!VirtualQuery((void*)cur, &m, sizeof m) || m.State != MEM_RESERVE || m.AllocationBase != vm_base) {
            fprintf(stderr, "[trainer] disabled: dedicated guest window is already in use\n"); return 0;
        }
        const uintptr_t next = (uintptr_t)m.BaseAddress + m.RegionSize;
        if (next <= cur) return 0;
        cur = next;
    }
    if (!VirtualAlloc(vm_base + P, GT6_TRAINER_WINDOW_SIZE, MEM_COMMIT, PAGE_READWRITE)) return 0;
    memset(vm_base + P, 0, GT6_TRAINER_WINDOW_SIZE);
    gt6_trainer_bridge.guest_base = (uint64_t)(uintptr_t)vm_base;
    gt6_trainer_bridge.boot_tick = GetTickCount64();
    __atomic_store_n(&gt6_trainer_bridge.ready, 1u, __ATOMIC_RELEASE);
    fprintf(stderr, "[bridge] ready, pages %08X/%08X; inactive until the menu's heartbeat\n", P, P2);
    return 1;
}


/* ---- the course graph search that does not end [2026-11-20, a crash at 20:01; run250 of 11-16 was the same] ----
 * func_003A3D58(node, wanted, from) looks for a node of a graph of the course by walking the nodes' links, depth first
 * and by calling itself; the only node it does not go back to is the one it came from. So on a graph with a ring in it
 * the search ends only when the wanted node is found. At the start of a race - here a race started again from the menu
 * behind the finish, three seconds in - the game sometimes asks while the graph's tables are not there yet ([null-read]
 * by 0x003A3B98 / 0x003A5C3C in the same seconds: the table of nodes is still 0); the node asked for is then none of
 * the graph's, and the search goes round and round. On the console that thread's stack (64 KB, 0xA0 bytes a call)
 * would be gone after 409 calls - there the tables are simply ready in time. Here the calls went on, their frames
 * written far below the guest stack, until the HOST stack (256 MB) ran out: exception 0xC00000FD on the game's main
 * thread, about a million and a half calls deep.
 * The search is ended where the console's stack would end: from the 384th call on, the entry answers "not found" at
 * once (what the function itself answers for a node that is not in the graph), and at every level after that, until
 * the outermost call has returned. Sites: 0x003A3D58 the entry, 0x003A3E0C the one way out. Independent of the
 * trainer's switches. */
static thread_local int g_graph_depth = 0;
static thread_local bool g_graph_stop = false;
static int graph_search_enter(ppu_context* c) {
    if (g_graph_stop || g_graph_depth >= 384) {
        if (!g_graph_stop) {
            g_graph_stop = true;
            static std::atomic<int> told{0};
            if (told.fetch_add(1) < 8)
                fprintf(stderr, "[gt6] the course graph search was ended %d calls deep (node %08X, wanted %08X, from %08X): the node asked for is not "
                                "in the graph - on the console the thread's stack would end here\n",
                        g_graph_depth, (uint32_t)c->gpr[3], (uint32_t)c->gpr[4], (uint32_t)c->gpr[5]);
        }
        c->gpr[3] = 0;
        return 1;
    }
    ++g_graph_depth;
    return 0;
}
static void graph_search_leave() {
    if (g_graph_depth > 0 && --g_graph_depth == 0) g_graph_stop = false;
}
/* GT6_TEST_GRAPH=1 (test): what the game did in that crash, made on purpose - a ring of three nodes, built below the
 * stack of the first guest thread that passes one of the trainer's sites, searched for a node that is not on it. */
static void graph_search_selftest(ppu_context* c) {
    static const bool on = getenv("GT6_TEST_GRAPH") != nullptr;
    static std::atomic<int> done{0};
    if (!on || done.exchange(1)) return;
    const ppu_context saved = *c;
    const uint32_t base = ((uint32_t)c->gpr[1] - 0x400) & ~0xFu;   /* nodes at base, + 0x20, + 0x40; their links from + 0x80 */
    if (!range((uint64_t)base, 0x200, true)) { fprintf(stderr, "[gt6-test] graph: no room below the stack\n"); return; }
    const uint32_t node[3] = {base, base + 0x20, base + 0x40};
    for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t links = base + 0x80 + i * 0x20;
        for (uint32_t k = 0; k < 0x20; k += 4) { w32(node[i] + k, 0); w32(links + k, 0); }
        w32(node[i] + 0xC, links);
        w32(links + 0, node[(i + 1) % 3]);
        w32(links + 8, node[(i + 2) % 3]);
    }
    c->gpr[1] = (uint64_t)(base - 0x100);
    c->gpr[3] = node[0]; c->gpr[4] = 0x7FFFFFF0u; c->gpr[5] = 0;
    func_003A3D58(c);
    const uint32_t answer = (uint32_t)c->gpr[3];
    *c = saved;
    fprintf(stderr, "[gt6-test] graph: the search for a node that is not on a ring of three answered %08X (0 = not found); depth %d and stop %d afterwards\n",
            answer, g_graph_depth, (int)g_graph_stop);
}

/* ... and the walk along that graph that does not end [GT6 0062; 2026-11-21, test drive sp2: the same crash, 0xC00000FD two
 * seconds after the AI took the car at the start of a race, the search above never 384 deep].
 * func_003A3F20(distance, graph, position, .., wanted) moves a position - two nodes and the share between them - along
 * the graph towards a node: one link a call, by calling itself with what is left of the distance, the next node asked
 * of func_003A3D58 each time. With the table of nodes not there yet ([null-read] by 0x003A5C3C in the same seconds)
 * the position never comes to rest and the calls went on, 0x100 bytes of guest stack each, until the host's 256 MB
 * were gone. Ended like the search: the entry answers 1 (what the function says where the graph has no table: "the
 * position stands") once a walk is more than 384 calls and 32 KB of guest stack deep. A walk = entries that follow each
 * other with the stack pointer going down; an entry at or above the one before starts a new count - the game's own
 * walks are a few links long. One site, the entry (0x003A3F20); independent of the trainer's switches. */
static int graph_walk_enter(ppu_context* c) {
    static thread_local struct { uint32_t top, prev, calls; } w;
    const uint32_t sp = (uint32_t)c->gpr[1];
    if (!w.prev || sp >= w.prev) { w.top = sp; w.calls = 0; }
    else ++w.calls;
    w.prev = sp;
    if (w.calls > 384 && w.top - sp > 0x8000u) {
        static std::atomic<int> told{0};
        if (told.fetch_add(1) < 8)
            fprintf(stderr, "[gt6] the walk along the course graph was ended %u calls and %u bytes of stack deep (graph %08X, position %08X, "
                            "wanted %08X): the position never came to rest - on the console the thread's stack would end here\n",
                    w.calls, w.top - sp, (uint32_t)c->gpr[3], (uint32_t)c->gpr[4], (uint32_t)c->gpr[6]);
        w.prev = 0;                                         /* (the calls above this one return now: the next entry is a new walk) */
        c->gpr[3] = 1;
        return 1;
    }
    return 0;
}
extern "C" int gt6_trainer_bypass(ppu_context* c, uint32_t site) {
    if (c && site == 0x003A3D58) return graph_search_enter(c);
    if (c && site == 0x003A3F20) return graph_walk_enter(c);
    return 0;
}
/* ---- Looser Chase Camera [GT6 0113, 2026-11-24] (public issue #7: the RPCS3 GT6 PC build has a looser chase camera) --------
 * The RPCS3 patch "Looser Chase Camera" for 1.22 (author Edo, in RPCS3's patch.yml; facts used, no code copied): the chase
 * camera's spring damper and its largest angle are two floats of the table at 0x016DDFF0 (+ 4 and + 0x14; the game's 300 and
 * 30). func_002F7170 (also inside func_002F6DBC) fills the table's 32 bytes from 0x01130160 / 0x01130170, and
 * func_002F6B30 writes + 4 and + 0x14 again from the camera parameters at 0x016E632C + 0x58 / + 0x60 each time; the patch
 * takes those stores out (nop at 0x2F71B0 / 0x2F71B8 and 0x2F6B80 / 0x2F6B84) and puts its own numbers into the table.
 * Here, with P + 0x300 bit 0 (the menu's switch, P + 0x304 / + 0x308 the two values), the table is given the patch's
 * numbers right after the game's own stores (sites 0x002F71BC, the init's last store, and 0x002F6B84). */
static void chase_cam(uint32_t site) {
    if (!(r32(P + 0x300) & 1u)) return;
    constexpr uint32_t T = 0x016DDFF0u;
    if (!range(T, 0x20)) return;
    const float spring = rf32(P + 0x304), angle = rf32(P + 0x308);
    if (!(spring >= 0.0f && spring <= 300.0f) || !(angle >= 0.0f && angle <= 100.0f)) return;
    static int said;
    if (said < 4) { ++said; fprintf(stderr, "[camera] looser chase camera: the game wrote the table (site %08X: spring %.0f, angle %.0f) - now %.0f / %.0f\n",
                                    site, rf32(T + 4), rf32(T + 20), spring, angle); }
    if (site == 0x002F71BCu) { wf32(T, 30.0f); wf32(T + 8, 200.0f); w32(T + 12, 0); wf32(T + 16, 10.0f); wf32(T + 24, 20.0f); w32(T + 28, 0); }
    wf32(T + 4, spring); wf32(T + 20, angle);
}

/* ---- LAN mode [GT6 0114, 2026-11-24] (Mabec's GT6 PC build for RPCS3 - credits in the README - and the patches it uses,
 * "LAN Room Sync Without PSN" and RPCS3's "Develop Settings"; facts used, no code copied) -------------------------------------
 * With the hidden boot argument "lanmode" (main.cpp, the menu's LAN switch) GT6 plays over the home network - but it keeps its
 * "online" flag (r31 + 0x684F) at "network up AND signed in to PSN", so a host never shares its room and the others wait at
 * "Creating room... Please wait": at 0x00A0BDAC and 0x00A0BF50 the flag is made "network up" alone (and r3,r3,r30 ->
 * mr r3,r30). The game's developer settings (R1 + SELECT at My Home) are opened too - completing the tutorials there is
 * what unlocks Open Lobby: the answer of func_00890888 at 0x0081715C is 1 (the patch's li r3,1). Only in LAN mode. */
static bool lan_on() {
    static const int on = [] { const char* a = getenv("PS3_ARGV"); return a && strstr(a, "lanmode") ? 1 : 0; }();
    return on != 0;
}
/* [GT6 0114] "LAN Host Member Info" (abowen; cosmetic): the room's host showed the members who joined as blank, nameless
 * entries. Where func_00B69488 has filled a member's node record (r29: its id at + 0, its name / address / MAC at + 0x70,
 * 0x30 bytes), the entry of the host's member table ([r31 + 0x18] + 0xBC, 64 entries of 0x70; + 0x69 in use, + 0x40 the
 * node id) gets those 0x30 bytes - what the patch's code cave at 0x00B69768 does, here after the instruction it kept
 * (lwz r3,0x24(r31)). Only in LAN mode. */
static void lan_member_info(ppu_context* c) {
    if (!lan_on()) return;
    const uint32_t r31 = (uint32_t)c->gpr[31], r29 = (uint32_t)c->gpr[29];
    if (!range((uint64_t)r31 + 0x18, 4) || !range((uint64_t)r29, 0xA0)) return;
    const uint32_t owner = r32(r31 + 0x18);
    if (!range((uint64_t)owner + 0xBC, 4)) return;
    uint32_t t = r32(owner + 0xBC);
    if (!range((uint64_t)t, 64u * 0x70u)) return;
    const uint32_t node = (uint32_t)vm_base[r29] << 8 | vm_base[r29 + 1];
    for (int i = 0; i < 64; ++i, t += 0x70) {
        if (!vm_base[t + 0x69] || r32(t + 0x40) != node) continue;
        memcpy(vm_base + t, vm_base + r29 + 0x70, 0x30);
        static int said;
        if (said < 4) { ++said; fprintf(stderr, "[lan] member %u: name and address filled in the host's list\n", node); }
        break;
    }
}
static void lan_site(ppu_context* c, uint32_t site) {
    if (!lan_on()) return;
    if (site == 0x00B69768u) { lan_member_info(c); return; }
    static int said;
    if (said < 3) { ++said; fprintf(stderr, "[lan] site %08X: %s\n", site, site == 0x0081715Cu ? "developer settings on" : "the room follows 'network up'"); }
    if (site == 0x0081715Cu) { c->gpr[3] = 1; return; }
    c->gpr[3] = c->gpr[30];
}

/* ---- [GT6 0285] suspension and tyre feel (menu Physics page; PR #91 by not-brz) ---------------------------------------
 * Adjusts suspension stiffness + static sag compensation, damper oscillation, anti-roll bars, and tire grip/sidewall flex
 * on active car_phys structs (plus MEASURED_TIRE_PARAMETER @ 0x0166C9A8) from P + 0x340..0x35C with clean stock snapshots.
 * Zero overhead when never enabled (gen == 0 && flags == 0 && !g_tire_snap); off in LAN mode. */
namespace {
constexpr uint32_t PHYS_BASE = P + 0x340;
constexpr uint32_t TIRE_TABLE_BASE = 0x0166C9A8u;
constexpr uint32_t TIRE_TABLE_STRIDE = 0xA0u;
constexpr int TIRE_TABLE_COUNT = 6;
constexpr int TIRE_SLOPE_COUNT = 6;
constexpr uint32_t TIRE_SLOPE_OFF[TIRE_SLOPE_COUNT] = { 0x28, 0x3C, 0x50, 0x54, 0x64, 0x68 };

struct PhysCfg {
    uint32_t flags, gen;
    float spring, arb, damper, grip, sidewall;
};
PhysCfg read_phys_cfg() {
    PhysCfg o{};
    o.flags    = r32(PHYS_BASE + 0x00);
    o.gen      = r32(PHYS_BASE + 0x04);
    o.spring   = std::clamp(rf32(PHYS_BASE + 0x08), 0.35f, 1.50f);
    o.arb      = std::clamp(rf32(PHYS_BASE + 0x0C), 0.20f, 1.50f);
    o.damper   = std::clamp(rf32(PHYS_BASE + 0x10), 0.30f, 1.50f);
    o.grip     = std::clamp(rf32(PHYS_BASE + 0x14), 0.60f, 1.25f);
    o.sidewall = std::clamp(rf32(PHYS_BASE + 0x18), 0.45f, 1.35f);
    if (!std::isfinite(o.spring))   o.spring = 1.0f;
    if (!std::isfinite(o.arb))      o.arb = 1.0f;
    if (!std::isfinite(o.damper))   o.damper = 1.0f;
    if (!std::isfinite(o.grip))     o.grip = 1.0f;
    if (!std::isfinite(o.sidewall)) o.sidewall = 1.0f;
    return o;
}

struct AxleStock {
    float f14, f18, f1C, f24, f28, f2C, f38, f3C, f40, f68;
};
struct LutStock {
    uint16_t cnt_damp, cnt_spr;
    float damp_a[6], damp_b[6];
    float spr_a[8], spr_b[8];
    float f0C;
};
struct CarPhysStock {
    bool used = false;
    uint32_t car_obj = 0;
    uint32_t car_phys = 0;
    uint32_t applied_gen = 0;
    uint32_t applied_flags = 0;
    uint32_t marker = 0;   /* front spring rate's bits as last left by us: anything else means the game reloaded the car */
    AxleStock ax[2]{};
    float f126C, f1270, f127C;
    float f12A8, f12AC, f12B0, f12B4;
    float f132C, f1330, f1334, f1338, f133C;
    float f148C, f1490;
    LutStock lut[6]{};
};

SRWLOCK g_phys_lock = SRWLOCK_INIT;
CarPhysStock g_phys_cars[32]{};
bool g_tire_snap = false;
float g_tire_stock[TIRE_TABLE_COUNT][TIRE_SLOPE_COUNT]{};
uint32_t g_tire_gen = 0, g_tire_flags = 0;

void sync_tire_table(const PhysCfg& cfg) {
    if (!g_tire_snap && !(cfg.flags & 1u)) return;
    if (!range(TIRE_TABLE_BASE, TIRE_TABLE_STRIDE * TIRE_TABLE_COUNT, true)) return;
    if (!g_tire_snap) {
        for (int i = 0; i < TIRE_TABLE_COUNT; ++i) {
            const uint32_t e = TIRE_TABLE_BASE + (uint32_t)i * TIRE_TABLE_STRIDE;
            for (int j = 0; j < TIRE_SLOPE_COUNT; ++j)
                g_tire_stock[i][j] = rf32(e + TIRE_SLOPE_OFF[j]);
        }
        g_tire_snap = true;
    }
    if (g_tire_gen == cfg.gen && g_tire_flags == cfg.flags) return;
    const float mult = (cfg.flags & 1u) ? cfg.sidewall : 1.0f;
    for (int i = 0; i < TIRE_TABLE_COUNT; ++i) {
        const uint32_t e = TIRE_TABLE_BASE + (uint32_t)i * TIRE_TABLE_STRIDE;
        for (int j = 0; j < TIRE_SLOPE_COUNT; ++j)
            wf32(e + TIRE_SLOPE_OFF[j], g_tire_stock[i][j] * mult);
    }
    g_tire_gen = cfg.gen;
    g_tire_flags = cfg.flags;
}

void snapshot_car_phys(CarPhysStock& st, uint32_t car_phys, uint32_t car_obj) {
    st = {};
    st.used = true;
    st.car_obj = car_obj;
    st.car_phys = car_phys;
    for (int a = 0; a < 2; ++a) {
        const uint32_t b = car_phys + (a == 0 ? 0x3DCu : 0x474u);
        st.ax[a] = { rf32(b+0x14), rf32(b+0x18), rf32(b+0x1C), rf32(b+0x24), rf32(b+0x28),
                     rf32(b+0x2C), rf32(b+0x38), rf32(b+0x3C), rf32(b+0x40), rf32(b+0x68) };
    }
    st.f126C = rf32(car_phys + 0x126C); st.f1270 = rf32(car_phys + 0x1270); st.f127C = rf32(car_phys + 0x127C);
    st.f12A8 = rf32(car_phys + 0x12A8); st.f12AC = rf32(car_phys + 0x12AC);
    st.f12B0 = rf32(car_phys + 0x12B0); st.f12B4 = rf32(car_phys + 0x12B4);
    st.f132C = rf32(car_phys + 0x132C); st.f1330 = rf32(car_phys + 0x1330);
    st.f1334 = rf32(car_phys + 0x1334); st.f1338 = rf32(car_phys + 0x1338); st.f133C = rf32(car_phys + 0x133C);
    st.f148C = rf32(car_phys + 0x148C); st.f1490 = rf32(car_phys + 0x1490);
    for (int s = 0; s < 6; ++s) {
        const uint32_t lp = car_phys + 0x5ACu + (uint32_t)s * 0x204u;
        st.lut[s].f0C = rf32(lp + 0x0C);
        const uint16_t cd = (uint16_t)(r32(lp + 0xC4) >> 16);
        const uint16_t cs = (uint16_t)(r32(lp + 0x178) >> 16);
        st.lut[s].cnt_damp = (cd <= 6) ? cd : 0;
        st.lut[s].cnt_spr  = (cs <= 8) ? cs : 0;
        for (uint16_t i = 0; i < st.lut[s].cnt_damp; ++i) {
            st.lut[s].damp_a[i] = rf32(lp + 0xD0u + i * 4u);
            st.lut[s].damp_b[i] = rf32(lp + 0xE8u + i * 4u);
        }
        for (uint16_t i = 0; i < st.lut[s].cnt_spr; ++i) {
            st.lut[s].spr_a[i] = rf32(lp + 0x184u + i * 4u);
            st.lut[s].spr_b[i] = rf32(lp + 0x1A4u + i * 4u);
        }
    }
    st.marker = r32(car_phys + 0x3DCu + 0x2C);
}

void apply_car_phys(CarPhysStock& st, const PhysCfg& cfg) {
    const uint32_t cp = st.car_phys;
    const bool on = (cfg.flags & 1u) != 0;
    const float kS = on ? cfg.spring : 1.0f;
    const float kA = on ? cfg.arb    : 1.0f;
    const float kD = on ? cfg.damper : 1.0f;
    const float kG = on ? cfg.grip   : 1.0f;
    for (int a = 0; a < 2; ++a) {
        const uint32_t b = cp + (a == 0 ? 0x3DCu : 0x474u);
        const AxleStock& ax = st.ax[a];
        const float ds = (kS > 0.1f) ? ax.f28 * (1.0f / kS - 1.0f) : 0.0f;
        wf32(b + 0x14, ax.f14 + ds);
        wf32(b + 0x18, ax.f18 + ds);
        wf32(b + 0x1C, ax.f1C + ds);
        wf32(b + 0x24, ax.f24 + ds);
        wf32(b + 0x28, ax.f28 + ds);
        wf32(b + 0x2C, ax.f2C * kS);
        wf32(b + 0x38, ax.f38 * kS);
        wf32(b + 0x3C, ax.f3C * kD);
        wf32(b + 0x40, ax.f40 * kD);
        wf32(b + 0x68, ax.f68 * kS);
    }
    wf32(cp + 0x126C, st.f126C * kA); wf32(cp + 0x1270, st.f1270 * kA); wf32(cp + 0x127C, st.f127C * kA);
    wf32(cp + 0x12A8, st.f12A8 * kS); wf32(cp + 0x12AC, st.f12AC * kS);
    wf32(cp + 0x12B0, st.f12B0 * kS); wf32(cp + 0x12B4, st.f12B4 * kS);
    wf32(cp + 0x132C, st.f132C * kA); wf32(cp + 0x1330, st.f1330 * kA);
    wf32(cp + 0x1334, st.f1334 * kD); wf32(cp + 0x1338, st.f1338 * kD); wf32(cp + 0x133C, st.f133C * kD);
    wf32(cp + 0x148C, st.f148C * kG); wf32(cp + 0x1490, st.f1490 * kG);
    for (int s = 0; s < 6; ++s) {
        const uint32_t lp = cp + 0x5ACu + (uint32_t)s * 0x204u;
        wf32(lp + 0x0C, st.lut[s].f0C * kS);
        for (uint16_t i = 0; i < st.lut[s].cnt_damp; ++i) {
            wf32(lp + 0xD0u + i * 4u, st.lut[s].damp_a[i] * kD);
            wf32(lp + 0xE8u + i * 4u, st.lut[s].damp_b[i] * kD);
        }
        for (uint16_t i = 0; i < st.lut[s].cnt_spr; ++i) {
            wf32(lp + 0x184u + i * 4u, st.lut[s].spr_a[i] * kS);
            wf32(lp + 0x1A4u + i * 4u, st.lut[s].spr_b[i] * kS);
        }
    }
    st.applied_gen = cfg.gen;
    st.applied_flags = cfg.flags;
    st.marker = r32(cp + 0x3DCu + 0x2C);
}

void phys_on_car_init(uint32_t car_phys, uint32_t site) {
    if (!active()) return;
    const PhysCfg cfg = read_phys_cfg();
    if (!cfg.gen && !(cfg.flags & 1u) && !g_tire_snap) return;
    if (!range((uint64_t)car_phys, 0x1500, true)) return;
    AcquireSRWLockExclusive(&g_phys_lock);
    sync_tire_table(cfg);
    int slot = -1;
    for (int i = 0; i < 32; ++i) {
        if (g_phys_cars[i].used && g_phys_cars[i].car_phys == car_phys) { slot = i; break; }
        if (slot < 0 && !g_phys_cars[i].used) slot = i;
    }
    if (slot < 0) slot = 0;
    snapshot_car_phys(g_phys_cars[slot], car_phys, 0);
    if (cfg.flags & 1u) apply_car_phys(g_phys_cars[slot], cfg);
    else { g_phys_cars[slot].applied_gen = cfg.gen; g_phys_cars[slot].applied_flags = cfg.flags; }
    static int said;
    if (said < 4) {
        ++said;
        const auto& s = g_phys_cars[slot];
        fprintf(stderr, "[physics] init site=%08X phys=%08X on=%u | spr=%.0f/%.0f dmp=%.0f/%.0f arb=%.1f/%.1f grip=%.3f/%.3f\n",
                site, car_phys, (cfg.flags & 1u), s.ax[0].f2C, s.ax[1].f2C, s.ax[0].f3C, s.ax[1].f3C, s.f126C, s.f1270, s.f148C, s.f1490);
    }
    ReleaseSRWLockExclusive(&g_phys_lock);
}

void phys_on_step(uint32_t car_obj) {
    if (!active()) return;
    const PhysCfg cfg = read_phys_cfg();
    if (!cfg.gen && !(cfg.flags & 1u) && !g_tire_snap) return;
    uint32_t car_phys = 0;
    AcquireSRWLockExclusive(&g_phys_lock);
    sync_tire_table(cfg);
    int idx = -1;
    for (int i = 0; i < 32; ++i) {
        if (g_phys_cars[i].used && g_phys_cars[i].car_obj == car_obj) { idx = i; break; }
    }
    if (idx >= 0 && r32(car_obj + 0x10) != g_phys_cars[idx].car_phys) { g_phys_cars[idx].car_obj = 0; idx = -1; }
    /* The car pool is reused from race to race at the same addresses: when the game has loaded another car there, the
     * snapshot is of the previous car and must be retaken before anything is applied. */
    if (idx >= 0 && r32(g_phys_cars[idx].car_phys + 0x3DCu + 0x2C) != g_phys_cars[idx].marker) {
        snapshot_car_phys(g_phys_cars[idx], g_phys_cars[idx].car_phys, car_obj);
        g_phys_cars[idx].applied_gen = ~cfg.gen;
        static long resnaps;
        if (++resnaps <= 64 || !(resnaps & 1023))
            fprintf(stderr, "[physics] resnap #%ld obj=%08X phys=%08X\n", resnaps, car_obj, g_phys_cars[idx].car_phys);
    }
    if (idx >= 0) {
        if (g_phys_cars[idx].applied_gen == cfg.gen && g_phys_cars[idx].applied_flags == cfg.flags) {
            ReleaseSRWLockExclusive(&g_phys_lock);
            return;
        }
        if (!(cfg.flags & 1u) && !(g_phys_cars[idx].applied_flags & 1u)) {
            g_phys_cars[idx].applied_gen = cfg.gen;
            ReleaseSRWLockExclusive(&g_phys_lock);
            return;
        }
        car_phys = g_phys_cars[idx].car_phys;
    } else {
        if (!(cfg.flags & 1u)) { ReleaseSRWLockExclusive(&g_phys_lock); return; }
        if (!range((uint64_t)car_obj + 0x10, 4)) { ReleaseSRWLockExclusive(&g_phys_lock); return; }
        car_phys = r32(car_obj + 0x10);
        if (!range((uint64_t)car_phys, 0x1500, true)) { ReleaseSRWLockExclusive(&g_phys_lock); return; }
        int free_i = -1;
        for (int i = 0; i < 32; ++i) {
            if (g_phys_cars[i].used && g_phys_cars[i].car_phys == car_phys) { idx = i; g_phys_cars[i].car_obj = car_obj; break; }
            if (free_i < 0 && !g_phys_cars[i].used) free_i = i;
        }
        if (idx < 0) {
            idx = (free_i >= 0) ? free_i : 0;
            snapshot_car_phys(g_phys_cars[idx], car_phys, car_obj);
            static int said2;
            if (said2 < 4) {
                ++said2;
                const auto& s = g_phys_cars[idx];
                fprintf(stderr, "[physics] snap step obj=%08X phys=%08X | spr=%.0f/%.0f dmp=%.0f/%.0f arb=%.1f/%.1f grip=%.3f/%.3f\n",
                        car_obj, car_phys, s.ax[0].f2C, s.ax[1].f2C, s.ax[0].f3C, s.ax[1].f3C, s.f126C, s.f1270, s.f148C, s.f1490);
            }
        }
    }
    if (g_phys_cars[idx].applied_gen != cfg.gen || g_phys_cars[idx].applied_flags != cfg.flags)
        apply_car_phys(g_phys_cars[idx], cfg);
    ReleaseSRWLockExclusive(&g_phys_lock);
}
} // namespace

/* ---- the game's bank book [GT6 0120, 2026-11-25, public issue #8] -------------------------------------------------------------
 * Next to the credits Gran Turismo 6 keeps a "bank book" of every amount it paid out or took itself, sealed with its own cipher
 * (the script class pdistd::MCipher). Before it takes a payment it opens the book, and when the credits are more than the book
 * says it sets them back to the book's amount: credits set in the menu showed on screen, and the shop answered "Insufficient
 * credits" for anything dearer than the old balance (the lock could not help - the game looks at the moment it pays).
 * func_009E6210 is that class's "decrypt"; at 0x009E66B0 its worker (func_00AE625C) has just returned: r3 = it opened the
 * block, r28 = the plain bytes, r29 = their size. The menu's engine looks at them there (gt6_menu_bank_book): a bank book
 * whose amount is below the credits gets the credits as its amount, so the game's own check passes, and the game then writes
 * the payment into the book and seals it as it always does. */
extern "C" void gt6_menu_bank_book(uint32_t plain, uint32_t size);   /* gt6_menu_engine.cpp */
/* [GT6 0195] (public issue #42: no thumbnails in the garage / favourites) the site 0x00F79CA4 = the entry of the game's own image
 * save routine (after its `stdu`; r3 = the image object, vtable 0x015C3490: +0x08 the pixel buffer in main memory, +0x14 the row
 * stride in pixels, +0x1C bytes per pixel, +0x20 width, +0x24 height). It writes the garage photos (USRDIR/car/<id>/garage/S|L/
 * <n>.png) from that buffer with the PPU; the picture had been drawn by the GPU and never reached guest memory, so every photo was
 * an empty 317 / 901-byte PNG. The renderer is asked to copy what it drew over the buffer first (rsx_live_draw_sync_host_range). */
extern "C" int rsx_live_draw_sync_host_range(const void* lo, const void* hi);   /* ps3recomp\libs\video\rsx_live_draw.c */
static void thumb_save_site(ppu_context* c) {
    const uint32_t img = (uint32_t)c->gpr[3];
    if (!range((uint64_t)img + 8, 0x20)) return;
    const uint32_t buf = r32(img + 8), stride = r32(img + 0x14), bpp = r32(img + 0x1C), w = r32(img + 0x20), h = r32(img + 0x24);
    if (!buf || !stride || !h || bpp < 1 || bpp > 4 || w > 8192 || h > 8192 || (uint64_t)stride * bpp * h > (64u << 20)) return;
    const uint32_t bytes = stride * bpp * h;
    if (!range((uint64_t)buf, bytes)) return;
    uint32_t nz0 = 0;
    for (uint32_t i = 0; i < bytes && i < 65536; ++i) nz0 += vm_base[buf + i] != 0;       /* non-zero bytes of the first 64 KB before */
    const int n = rsx_live_draw_sync_host_range(vm_base + buf, vm_base + buf + bytes);
    uint32_t nz1 = 0;
    for (uint32_t i = 0; i < bytes && i < 65536; ++i) nz1 += vm_base[buf + i] != 0;
    static uint32_t said;
    if (said++ < 40) fprintf(stderr, "[thumb] save %ux%u (stride %u, %u B/px) buffer %08X: %d surface(s) copied in, non-zero bytes of the first 64 KB %u -> %u\n",
                             w, h, stride, bpp, buf, n, nz0, nz1);
}
extern "C" void gt6_ai_lights_site(uint32_t site, uint64_t* gpr, const uint8_t* vm, uint64_t lr);   /* gt6_ai_lights.cpp ([GT6 0193] / [GT6 0208] the AI cars' night lights) */

/* ---- [GT6 0230] Looking back, the cars behind light the road (issue #24) ---------------------------------------------------
 * The game lights the road with four additional-light cubes. PDIScene::PassAddLight::render (func_008D11A4, the pass of
 * bit 0x100000) rebuilds its light list every frame from every car's CallLightMaskRender (vtable 0x01594378): slot 3
 * (func_003E3D38) adds the car with priority = the distance from the list's reference point (the camera target car's
 * place) to its lamp; the list is sorted (func_008BA344) and the first four get the cubes. The camera's direction is not
 * used: looking back, my own beam and the nearest cars - often ahead of me - keep the cubes, and a car behind me lights the
 * road only when it is one of the three nearest. Here, while the first camera's input holds a look-back bit, every OTHER
 * car not at least 2 m behind mine (along my way of travel) gets 1000 more before the sort: my car stays first as the game
 * has it (a chase view looking back sees my own lamps) and the cars behind me follow, nearest first. Looking ahead nothing
 * changes. GT6_LOOKBACK_LIGHTS=0: the game's choice always. */
static uint32_t g_cam0_data;                       /* the first camera's data (camera + 0x10) */
/* Site 0x002D0630: the camera manager's update (func_002D04C4) right after the first camera's update (r25 = the manager,
 * r31 = camera x 8). The camera's input object is at data + 0x73A0: + 0x38 the action bits held (func_002FD9DC; 2 and 4 =
 * look back, 8 / 0x10 = look left / right, 1 = change view). */
static void cam0_capture(ppu_context* c) {
    if ((uint32_t)c->gpr[31] != 0) return;
    const uint32_t mgr = (uint32_t)c->gpr[25];
    if (!range((uint64_t)mgr + 0x18, 4)) return;
    const uint32_t cam = r32(mgr + 0x18);
    if (!range((uint64_t)cam + 0x10, 4)) return;
    const uint32_t d = r32(cam + 0x10);
    if (range((uint64_t)d + 0x7380, 0x20) && range((uint64_t)d + 0x73A0, 0x48)) {
        g_cam0_data = d;
        int cidx = -1, ccnt = 0;
        if (range((uint64_t)cam + 0x20, 0x14)) {
            const int i = (int)r32(cam + 0x20 + 0xC), n = (int)r32(cam + 0x20 + 4);
            if (n >= 1 && n <= 32 && i >= 0 && i <= 64) { cidx = i; ccnt = n; }
        }
        gt6_perf_ctx_note_camera(r32(d + 0x738C), cidx, ccnt, r32(d + 0x73A0 + 0x38));
        rsx_live_draw_upscale_note_race_cam_0231(r32(d + 0x738C));
        if (gt6_owner190_is_active()) {
            static uint32_t s_o190_kind = 0xFFFFFFFFu;
            static int s_o190_cidx = -2;
            const uint32_t kind = r32(d + 0x738C);
            const uint32_t act = r32(d + 0x73A0 + 0x38);
            const uint32_t is_rep = (gt6_scene_interval_game() == 2) ? 1u : 0u;
            const uint32_t zoom_trans = (act & 0x1Fu) ? 1u : 0u;
            uint32_t vg = gt6_owner190_current_view_gen();
            if (kind != s_o190_kind || cidx != s_o190_cidx) {
                s_o190_kind = kind;
                s_o190_cidx = cidx;
                vg = gt6_owner190_bump_view_gen();
            }
            gt6_owner190_set_view_state(gt6_owner190_current_race_gen(), vg, 0u, is_rep, 0u, zoom_trans);
        }
    }
}
/* Site 0x008D1278 (PassAddLight::render, the list just rebuilt, before its sort): r3 = the list, + 4 / + 8 = the begin / end
 * of {light, float priority} pairs. */
static void addlight_pick(ppu_context* c) {
    static const int mode = [] { const char* e = getenv("GT6_LOOKBACK_LIGHTS"); return e && *e ? atoi(e) : 1; }();
    static const uint32_t lookBits = [] { const char* e = getenv("GT6_LOOKBACK_BITS"); return e && *e ? (uint32_t)strtoul(e, nullptr, 0) : 6u; }();
    const uint32_t list = (uint32_t)c->gpr[3];
    if (!range((uint64_t)list + 4, 8)) return;
    const uint32_t b = r32(list + 4), e = r32(list + 8);
    if (!b || e < b || e - b > 8u * 64u || !range((uint64_t)b, e - b + 4, true)) return;
    const int n = (int)((e - b) / 8);
    {
        gt6_perf_ctx_car_t pcars[32];
        int pcnt = 0;
        for (int j = 0; j < n && pcnt < 32; ++j) {
            const uint32_t L = r32(b + 8 * j);
            if (!range((uint64_t)L, 8) || r32(L) != 0x01594378u) continue;
            const uint32_t im = r32(L + 4);
            if (!range((uint64_t)im + 0xCD0, 0x10) || !range((uint64_t)im + 0x1900, 4)) continue;
            pcars[pcnt].x = rf32(im + 0xCD0);
            pcars[pcnt].y = -rf32(im + 0xCD8);
            pcars[pcnt].vx = 0.0f;
            pcars[pcnt].vy = 0.0f;
            pcars[pcnt].is_player = (r32(im + 0x1900) >> 24) != 0 ? 1 : 0;
            ++pcnt;
        }
        if (pcnt > 0) gt6_perf_ctx_note_render_cars(pcars, pcnt);
    }
    if (mode == 0 || !g_cam0_data) return;
    /* my car: the entry whose Impl + 0x1900 is set (the camera target); its way of travel from its place over ~0.2 s */
    float px = 0, pz = 0; bool have = false;
    for (int j = 0; j < n; ++j) {
        const uint32_t L = r32(b + 8 * j);
        if (!range((uint64_t)L, 8) || r32(L) != 0x01594378u) continue;
        const uint32_t im = r32(L + 4);
        if (!range((uint64_t)im + 0xCD0, 0x10) || !range((uint64_t)im + 0x1900, 4) || !(r32(im + 0x1900) >> 24)) continue;
        px = rf32(im + 0xCD0); pz = rf32(im + 0xCD8); have = true; break;
    }
    if (!have) return;
    static float hx[16], hz[16]; static ULONGLONG ht[16]; static int hn = 0;
    static float fx = 0, fz = 0;
    const ULONGLONG now = GetTickCount64();
    hx[hn & 15] = px; hz[hn & 15] = pz; ht[hn & 15] = now; ++hn;
    for (int k = 1; k < 16 && k < hn; ++k) {
        const int i = (hn - 1 - k) & 15;
        if (now - ht[i] >= 150) {
            const float dx = px - hx[i], dz = pz - hz[i], len = std::sqrt(dx * dx + dz * dz);
            if (len > 0.5f) { fx = dx / len; fz = dz / len; }
            break;
        }
    }
    const uint32_t held = range((uint64_t)g_cam0_data + 0x73A0, 0x48) ? r32(g_cam0_data + 0x73A0 + 0x38) : 0;
    static bool wasBack = false;
    static uint32_t switches = 0;
    const bool back = (held & lookBits) != 0 && (fx != 0 || fz != 0);
    if (back != wasBack) {
        if (++switches <= 10 || switches % 100 == 0)
            fprintf(stderr, "[gt6] look-back lights %s (camera input %X, switch %u)\n", back ? "on: the cars behind me first" : "off: the game's choice", held, switches);
        wasBack = back;
    }
    if (!back) return;
    for (int j = 0; j < n; ++j) {
        const uint32_t L = r32(b + 8 * j);
        if (!range((uint64_t)L, 8) || r32(L) != 0x01594378u) continue;
        const uint32_t im = r32(L + 4);
        if (!range((uint64_t)im + 0xCD0, 0x10) || !range((uint64_t)im + 0x1900, 4) || (r32(im + 0x1900) >> 24)) continue;   /* (my car keeps its place) */
        const float along = (rf32(im + 0xCD0) - px) * fx + (rf32(im + 0xCD8) - pz) * fz;
        if (along > -2.0f) wf32(b + 8 * j + 4, rf32(b + 8 * j + 4) + 1000.0f);
    }
}

/* ---- [GT6 0273] L3 headlight beam cycle, ~17:00 dusk CPU auto-headlights, and unlit tunnel beam promotion (#34) ----
 * Site 0x0039AD90 (end of func_0039A810): CarDriverHuman (vtable 0x01591DD8) rising-edge L3 (ButtonCode 0x16/0x18,
 * pad_ctrl + 0x20 bit 6 = 0x40) cycles CarObject + 0x720 (s+0): Auto -> Low (3) -> High (4) -> Off (1) -> Low (3),
 * keeping native passing flash (0x10 -> Impl + 0x190C) intact. GT6_HEADLIGHT_L3=0 disables.
 * Site 0x003EF304 (after S->vtbl[0x20] brightness probe in func_003EE938): captures per-Impl brightness v = fpr[1] on
 * the current thread so 0x003EF738 reads the genuine probe value rather than a stale/azimuth FPR.
 * Site 0x003EF738 (after tunnel dark-zone timer, before func_003EFAD8): turns auto-mode headlights ON (Low Beam 3,
 * Impl + 0x448 = 1) with deterministic 16:55..17:00 per-car dusk stagger (Impl + 0x18F8 clock ms), twilight brightness
 * probe (v <= ~0.05 or vanilla level >= 1), or tunnel dark-zone promotion, while honoring L3 manual overrides.
 * GT6_AUTO_DUSK_LIGHTS=0 disables automatic dusk/tunnel promotion. */
struct HeadlightProbeTls { uint32_t im; float v; bool valid; };
static thread_local HeadlightProbeTls g_hl_probe_tls = {};
static gt6_hl::L3StateTable g_hl_l3_table;
static std::atomic<bool>    g_hl_player_auto_on{false};

static void headlight_probe_capture(ppu_context* c) {
    g_hl_probe_tls = { (uint32_t)c->gpr[31], (float)c->fpr[1], true };
}

static void headlight_l3_site(ppu_context* c) {
    static const bool enabled = [] {
        const char* e = getenv("GT6_HEADLIGHT_L3");
        return !(e && *e == '0');
    }();
    if (!enabled) return;

    const uint32_t drv = (uint32_t)c->gpr[31];
    const uint32_t s   = (uint32_t)c->gpr[29];
    if (!drv || !s || !range((uint64_t)drv, 4) || !range((uint64_t)s, 8, true)) return;
    if (r32(drv) != 0x01591DD8u) return; /* CarDriverHuman only */
    if (!range((uint64_t)drv + 0x3128u, 4) || !range((uint64_t)drv + 0x31F1u, 1, true)) return;

    const uint32_t pad_obj = r32(drv + 0x3128u);
    if (!pad_obj || !range((uint64_t)pad_obj + 0x284u, 4)) return;
    const uint32_t pad_base = r32(pad_obj + 0x284u);
    if (!pad_base || !range((uint64_t)pad_base + 0x24u, 1)) return;

    const uint8_t pad_flags = vm_base[pad_base + 0x24u]; /* func_0058BBDC(pad_obj) + 0x20 */
    const auto out = gt6_hl::headlight_l3_step(
        g_hl_l3_table,
        gt6_hl::L3StepInput{
            s,
            pad_flags,
            vm_base[s],
            r32(s + 4),
            vm_base[drv + 0x31F1u],
            g_hl_player_auto_on.load(std::memory_order_relaxed),
            (uint64_t)GetTickCount64(),
            40u
        });

    vm_base[s] = out.out_s0;
    w32(s + 4, out.out_s4);
    vm_base[drv + 0x31F1u] = out.out_drv_31f1;
}

static void headlight_dusk_tunnel_site(ppu_context* c) {
    const uint32_t im = (uint32_t)c->gpr[31];
    const bool has_probe = g_hl_probe_tls.valid && g_hl_probe_tls.im == im;
    const float probe_v = has_probe ? g_hl_probe_tls.v : 1.0f;
    g_hl_probe_tls.valid = false;

    static const bool dusk_enabled = [] {
        const char* e = getenv("GT6_AUTO_DUSK_LIGHTS");
        return !(e && *e == '0');
    }();
    static const bool l3_enabled = [] {
        const char* e = getenv("GT6_HEADLIGHT_L3");
        return !(e && *e == '0');
    }();
    if (!dusk_enabled && !l3_enabled) return;

    const uint32_t status = (uint32_t)c->gpr[23];
    const uint32_t vt = (status && range((uint64_t)status, 4)) ? r32(status) : 0u;
    if (!im || !range((uint64_t)im + 0x448u, 4, true) || !range((uint64_t)im + 0x18F8u, 0x30, true)) return;

    uint8_t manual_mode = 0;
    uint8_t high_beam   = 0;
    if (status && vt == 0x015934E0u && range((uint64_t)status + 0x14u, 4)) {
        const uint32_t cs = r32(status + 0x14u);
        if (cs && range((uint64_t)cs + 0xEF8u, 8)) {
            const uint64_t f = ((uint64_t)r32(cs + 0xEF8u) << 32) | (uint64_t)r32(cs + 0xEFCu);
            manual_mode = (uint8_t)((f >> 23) & 7u);
            high_beam   = (uint8_t)((f >> 13) & 1u);
        }
    } else if (status && vt == 0x015953C8u && range((uint64_t)status + 0x10u, 4)) {
        const uint32_t car = r32(status + 0x10u);
        if (car && range((uint64_t)car + 0x720u, 8)) {
            manual_mode = (uint8_t)(vm_base[car + 0x720u] & 7u);
            high_beam   = (uint8_t)((r32(car + 0x724u) >> 19) & 1u);
        }
    }

    const auto dec = gt6_hl::headlight_auto_decide(
        gt6_hl::AutoDuskInput{
            im,
            (int32_t)r32(im + 0x18F8u),
            has_probe,
            probe_v,
            rf32(im + 0x1920u),
            vm_base[im + 0x190Du],
            vm_base[im + 0x1911u],
            (int32_t)r32(im + 0x1904u),
            (int32_t)r32(im + 0x1908u),
            vm_base[im + 0x190Cu],
            static_cast<uint8_t>(l3_enabled ? manual_mode : 0u),
            high_beam,
            dusk_enabled
        });

    w32(im + 0x1904u, (uint32_t)dec.out_mode);
    w32(im + 0x448u,  dec.out_beam_enable);
    if ((r32(im + 0x1900u) >> 24) != 0) {
        g_hl_player_auto_on.store(dec.auto_wants_on, std::memory_order_relaxed);
    }
}


/* ---- [GT6 0278] my-car visual no-dent / no body deformation (shared Private & Public) ---------------------------
 * Site 0x003C25CC: GTVehicle::CarPartsPhysicsManager::update(r3=mgr, r4=ICarStatus*, r5=isLiveRace,
 * r6=enableVisualDamage, r7=courseCol, r8=world, r10=replayRestore, f1=dt).
 * Flag 0x40 at P. Bridge slots: P+0x74 ownPartsMgr (slot+0x4D0), P+0x78 ownDcs (slot+0x20), P+0x7C ownEng,
 * P+0x80 blocked frame counter, P+0x84 live repair counter, P+0x88 live-race scan hint for PublicOwnCar.
 * Only my car is matched: AI cars still dent, scratch, or detach bumpers normally, and collision physics is untouched. */
static void body_deform_site(ppu_context* c) {
    if (!active() || !(r32(P) & 0x40u)) return;
    const uint32_t mgr = (uint32_t)c->gpr[3];
    const uint32_t dcs = (uint32_t)c->gpr[4];
    const uint32_t live = (uint32_t)c->gpr[5];
    if (mgr < 0x10000u || (mgr & 3u) != 0u) return;

    const uint32_t ownMgr = r32(P + 0x74u);
    const uint32_t ownDcs = r32(P + 0x78u);
    uint32_t ownEng = r32(P + 0x7Cu);
    if (live != 0u && !ownMgr && !ownDcs && !ownEng) {
        if (r32(P + 0x88u) == 0u) w32(P + 0x88u, 1u);
        return;
    }

    bool mine = (ownMgr != 0u && mgr == ownMgr) || (ownDcs != 0u && dcs == ownDcs);
    if (!mine && ownEng != 0u && dcs >= 0x10000u && (dcs & 3u) == 0u &&
        range((uint64_t)dcs, 0x18u) && r32(dcs) == 0x015953C8u) {
        const uint32_t sim = r32(dcs + 0x14u);
        if (sim >= 0x10000u && (sim & 3u) == 0u && range((uint64_t)sim + 0x0Cu, 4u) && r32(sim + 0x0Cu) == ownEng)
            mine = true;
    }
    if (!mine && ownEng != 0u && mgr >= 0x104B0u &&
        range((uint64_t)(mgr - 0x4B0u), 0x18u) && r32(mgr - 0x4B0u) == 0x015953C8u) {
        const uint32_t sim = r32(mgr - 0x4B0u + 0x14u);
        if (sim >= 0x10000u && (sim & 3u) == 0u && range((uint64_t)sim + 0x0Cu, 4u) && r32(sim + 0x0Cu) == ownEng)
            mine = true;
    }
    if (!mine) return;

    if (c->gpr[6] != 0u) {
        c->gpr[6] = 0u;
        w32(P + 0x80u, r32(P + 0x80u) + 1u);
    }
    if (c->gpr[10] != 0u) c->gpr[10] = 0u;

    /* Live mid-race repair (matches game reset loops at 0x003BFBC0 / 0x003BFC14 and 0x003BFC54):
     * zeroes 3D body dent displacement (zone +0x20..+0x2F), paint scratch (+0x30..+0x33), and 4 bumper warps (mgr+0xB0..+0x12F). */
    bool repaired = false;
    if (range((uint64_t)mgr + 0x9Cu, 8u)) {
        const uint32_t zBeg = r32(mgr + 0x9Cu);
        const uint32_t zEnd = r32(mgr + 0xA0u);
        if (zBeg >= 0x10000u && zEnd > zBeg && ((zEnd - zBeg) & 0x3Fu) == 0u) {
            const uint32_t span = zEnd - zBeg;
            if (span <= 64u * 0x40u && range((uint64_t)zBeg, span, true)) {
                for (uint32_t z = zBeg; z < zEnd; z += 0x40u) {
                    uint8_t* const p = vm_base + z + 0x20u;
                    bool nz = false;
                    for (int k = 0; k < 20; ++k) if (p[k]) { nz = true; break; }
                    if (nz) { memset(p, 0, 20); repaired = true; }
                }
            }
        }
    }
    if (range((uint64_t)mgr + 0xB0u, 0x80u, true)) {
        uint8_t* const b = vm_base + mgr + 0xB0u;
        bool nz = false;
        for (int k = 0; k < 0x80; ++k) if (b[k]) { nz = true; break; }
        if (nz) { memset(b, 0, 0x80); repaired = true; }
    }
    if (repaired) w32(P + 0x84u, r32(P + 0x84u) + 1u);
}

extern "C" int gt6_patch_caves_site(ppu_context* c, uint32_t site);   /* gt6_patch_caves.cpp ([GT6 0213] AlexHaust's patches with code caves) */

extern "C" void gt6_trainer_after(ppu_context* c, uint32_t site) {
    if (gt6_patch_caves_site(c, site)) return;   /* [GT6 0213] the glare / smoke scale fixes, the steering wheel, the aspect ratio */
    if (site == 0x003A3E0C) { graph_search_leave(); return; }
    if (c) graph_search_selftest(c);
    if (!c) return;
    if (site == 0x005AC80C) {
        /* [GT6 0274] Issue #89: Free Run sets MCarDriverParameter.competition_flags = 0x07
         * (bit 1 = 0x02 forces func_005D2E38 to pin drive+0x70A = 0, locking out both
         * H-shifter and clutch while paddles/pedals/steer/FFB keep working).
         * Clear only bit 1 unless GT6_KEEP_COMPETITION_CLUTCH_LOCK=1. Runs in Private
         * and Public even when all mods/trainer features are OFF. */
        static const bool keep_lock = [] {
            const char* e = getenv("GT6_KEEP_COMPETITION_CLUTCH_LOCK");
            return e && *e == '1';
        }();
        const uint32_t raw = (uint32_t)(c->gpr[0] & 0xFFu);
        if (!keep_lock && (raw & 0x02u) != 0u) {
            c->gpr[0] = (uint64_t)(raw & ~0x02u);
            static std::atomic<uint32_t> logged{0};
            if (logged.fetch_add(1u, std::memory_order_relaxed) < 8u)
                fprintf(stderr, "[gt6-wheel] competition_flags 0x%02X -> 0x%02X (unlocked H-shifter/clutch bit 1 for #89; GT6_KEEP_COMPETITION_CLUTCH_LOCK=1 restores)\n",
                        raw, raw & ~0x02u);
        }
        return;
    }
    if (!ready()) return;
    if (site == 0x005B7E44) { phys_on_step((uint32_t)c->gpr[3]); return; }               /* [GT6 0285] PR #91 live suspension/tyre feel */
    if (site == 0x005CB2EC) { phys_on_car_init((uint32_t)c->gpr[30], site); return; }    /* [GT6 0285] */
    if (site == 0x005CB420) { phys_on_car_init((uint32_t)c->gpr[27], site); return; }    /* [GT6 0285] */
    if (site == 0x002F6B84 || site == 0x002F71BC) { chase_cam(site); return; }   /* [GT6 0113] */
    if (site == 0x009E66B0) {                                                    /* [GT6 0120] */
        if ((c->gpr[3] & 0xFF) && range((uint64_t)(uint32_t)c->gpr[28], 0x30)) gt6_menu_bank_book((uint32_t)c->gpr[28], (uint32_t)c->gpr[29]);
        return;
    }
    if (site == 0x00A0BDAC || site == 0x00A0BF50 || site == 0x0081715C || site == 0x00B69768) { lan_site(c, site); return; }   /* [GT6 0114] */
    if (site == 0x00F79CA4) { thumb_save_site(c); return; }   /* [GT6 0195] the garage photos */
    if (site == 0x003CB6EC || site == 0x003CBCB8) { gt6_ai_lights_site(site, c->gpr, vm_base, c->lr); return; }   /* [GT6 0208] the AI cars' night lights (the pool is created with four; GT6_AI_LIGHTS=0 off) */
    if (site == 0x008D1278) {
        gt6_upscale_capture_camera_0220(vm_base, ppu_vm_size);
        rsx_live_draw_upscale_note_race_cam_0231(0xFFFFFFFFu);
        addlight_pick(c);
        return;
    }   /* [GT6 0230] looking back, the light cubes go to the cars behind me (issue #24); [GT6 0220] live camera snapshot (#102) */
    if (site == 0x002D0630) cam0_capture(c);                 /* [GT6 0230] the first camera's data (no return: later steps on this site follow) */
    if (site == 0x0039AD90) { headlight_l3_site(c); return; }          /* [GT6 0273] L3 beam cycle (Auto -> Low -> High -> Off) */
    if (site == 0x003EF738) { headlight_dusk_tunnel_site(c); return; } /* [GT6 0273] ~17:00 dusk CPU auto-headlights & unlit tunnels (#34) */
    if (site == 0x0068A334) { gt6_mouse_on_rc((uint32_t)c->gpr[3]); return; } /* [GT6 0279] PC mouse pointer in menus (Private & Public) */
    if (site == 0x00AFA9F0) { gt6_mouse_on_pad_get((uint32_t)c->gpr[29], (int32_t)c->gpr[3], (uint32_t)c->gpr[22]); return; } /* [GT6 0279] mouse menu pad injection */
    if (site == 0x003EF304) {
        headlight_probe_capture(c);                          /* [GT6 0273] capture S->vtbl[0x20] brightness probe v for 0x003EF738 */
        return;
    }
    if (site == 0x000EDDF0) { name_code = (uint32_t)c->gpr[3]; w32(P + 0x40, name_code); return; }
    if (site == 0x000EDDFC) {
        std::string name;
        try { if (!read_cstr((uint32_t)c->gpr[29], 0x100, name)) return; } catch (...) { return; }
        const uint32_t dst = P + 0x3000 + (name_code & 0x1FF) * 0x60;
        const size_t len = std::min<size_t>(91, name.size());
        AcquireSRWLockExclusive(&name_lock);
        w32(dst, 0); memcpy(vm_base + dst + 4, name.data(), len); vm_base[dst + 4 + len] = 0; w32(dst, name_code);
        ReleaseSRWLockExclusive(&name_lock);
        return;
    }
    if (site == 0x003D31D4 || site == 0x003D3224) {
        const uint32_t car = (uint32_t)c->gpr[9];
        if (!range((uint64_t)car + 0x80, 4)) return;
        const uint32_t gid = r32(car + 0x80), off = site == 0x003D31D4 ? 4 : 8;
        if (off == 4) { w32(P + 0x10, gid); wf32(P + 0x14, (float)c->fpr[1]); w32(P + 0x18, car); }
        else wf32(P + 0x1C, (float)c->fpr[1]);
        if (!active() || !gid) return;
        const uint32_t count = r32(P + 0x20);
        if (count > 512) return;
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t entry = P + 0x1000 + i * 16;
            if (r32(entry) == gid) {
                const float value = rf32(entry + off);
                if (std::isfinite(value) && value >= 0) c->fpr[1] = value;
                break;
            }
        }
        return;
    }
    if (site == 0x00C063D4) {
        const uint32_t input = (uint32_t)c->gpr[4];
        const int32_t input_len = (int32_t)c->gpr[5];
        char sq[256];
        size_t slen = 0;
        if (input_len > 0 && (uint32_t)input_len < SQL_CAP && range(input, (uint32_t)input_len)) {
            const char* p = (const char*)vm_base + input;
            const size_t cap = (uint32_t)input_len < sizeof(sq) - 1 ? (size_t)input_len : sizeof(sq) - 1;
            const char* nul = (const char*)memchr(p, 0, cap);
            slen = nul ? (size_t)(nul - p) : cap;
            memcpy(sq, p, slen); sq[slen] = '\0';
        } else if (input_len < 0) {
            std::string tmp;
            if (read_cstr(input, sizeof(sq) - 1, tmp)) {
                slen = tmp.size();
                memcpy(sq, tmp.data(), slen); sq[slen] = '\0';
            }
        }
        if (slen >= 10) gt6_perf_ctx_note_sql(sq);
    }
    if (!active()) return;
    switch (site) {
    case 0x00C063D4: try { sql_prepare(c); } catch (...) {} break;
    case 0x003C25CC: body_deform_site(c); break;   /* [GT6 0278] my-car visual no-dent / no body deformation (Private & Public) */
    default: break;
    }
}
