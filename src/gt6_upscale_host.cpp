/* gt6_upscale_host.cpp — [GT6 0280 / 0281] Host bridge for optional DLSS/FG plugin,
 * F2 live detail controls, and render-only race FPS mode state.
 *
 * Inspired by Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5, MIT License).
 * Zero proprietary NVIDIA/AMD/Intel SDK code is linked here; an optional external DLL
 * (gt6_upscale_dlss.dll) implementing include/rsx_upscale_plugin.h is discovered at runtime.
 */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "gt6_upscale_host.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

/* ---- Shared FG ABI v1 contract (matches rsx-60fps-0239 / ps3recomp rsx_upscale_abi.h) ---- */
#ifndef RSX_UPSCALE_FG_ABI_VERSION
#define RSX_UPSCALE_FG_ABI_VERSION 1u
#define RSX_UPSCALE_FG_QUERY_EXPORT "rsx_upscale_fg_query_v1"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rsx_upscale_fg_config_v1 {
    uint32_t struct_size;
    uint32_t enable;
    uint32_t display_w;
    uint32_t display_h;
    uint32_t output_dxgi_fmt;
    uint32_t display_hz;
    uint32_t flags;
    uint32_t reserved[2];
} rsx_upscale_fg_config_v1;

typedef struct rsx_upscale_fg_eval_v1 {
    uint32_t struct_size;
    uint32_t flags;
    void*    color_in;
    void*    hudless_in;
    void*    depth_in;
    void*    motion_in;
    void*    output_out;
    uint32_t render_w;
    uint32_t render_h;
    uint32_t display_w;
    uint32_t display_h;
    float    jitter_x;
    float    jitter_y;
    float    mv_scale_x;
    float    mv_scale_y;
    float    fov_y_rad;
    float    near_plane;
    float    far_plane;
    float    delta_ms;
    float    cam_pos[3];
    float    cam_up[3];
    float    cam_right[3];
    float    cam_fwd[3];
    uint64_t frame_index;
} rsx_upscale_fg_eval_v1;

typedef struct rsx_upscale_fg_plugin_v1 {
    uint32_t    abi_version;
    uint32_t    struct_size;
    const char* name;
    uint32_t    flags;
    int  (*fg_configure)(const rsx_upscale_fg_config_v1* cfg);
    int  (*fg_evaluate)(void* d3d12_cmd_list, const rsx_upscale_fg_eval_v1* ev);
    void (*fg_shutdown)(void);
} rsx_upscale_fg_plugin_v1;

typedef int (*rsx_upscale_fg_query_v1_fn)(rsx_upscale_fg_plugin_v1* out_fg);

#ifdef __cplusplus
}
#endif
#endif /* RSX_UPSCALE_FG_ABI_VERSION */

#ifndef RSX_UPSCALE_KEEP
#define RSX_UPSCALE_KEEP 1
#endif

extern "C" void gt6_upscale_set_fg_plugin_0239_stub(const rsx_upscale_fg_plugin_v1* /*fg*/) {}
extern "C" void rsx_upscale_set_fg_plugin_0239(const rsx_upscale_fg_plugin_v1* fg);
#if defined(_MSC_VER)
#pragma comment(linker, "/alternatename:rsx_upscale_set_fg_plugin_0239=gt6_upscale_set_fg_plugin_0239_stub")
#endif

namespace {

std::mutex g_upscale_mtx;
HMODULE g_dll = nullptr;
rsx_upscale_plugin_v1 g_plugin{};
rsx_upscale_fg_plugin_v1 g_fg_plugin{};
std::atomic<bool> g_probed{false};
std::atomic<bool> g_loaded{false};
std::atomic<bool> g_fg_loaded{false};
std::atomic<int>  g_reject_reason{0};
std::string g_plugin_name;

std::atomic<int> g_want_mode{0};
std::atomic<int> g_want_fg{0};
std::atomic<int> g_auto_scale_drop{0};
std::atomic<int> g_shadow_scale{0};
std::atomic<int> g_fps_mode{0};

bool env_disabled(const char* name) {
    const char* v = std::getenv(name);
    return v && v[0] == '0' && v[1] == '\0';
}

int parse_shadow_env() {
    const char* v = std::getenv("LD_SHADOW_SCALE");
    if (!v || !*v) return -1;
    if (_stricmp(v, "full") == 0 || _stricmp(v, "100") == 0 || (v[0] == '0' && !v[1])) return 0;
    if (_stricmp(v, "half") == 0 || _stricmp(v, "50") == 0 || (v[0] == '1' && !v[1])) return 1;
    if (_stricmp(v, "quarter") == 0 || _stricmp(v, "25") == 0 || (v[0] == '2' && !v[1])) return 2;
    if (_stricmp(v, "off") == 0 || (v[0] == '3' && !v[1])) return 3;
    return -1;
}

int parse_fps_env() {
    const char* v = std::getenv("GT6_FPS_MODE");
    if (!v || !*v) return -1;
    if (_stricmp(v, "60") == 0 || (v[0] == '0' && !v[1])) return 0;
    if (_stricmp(v, "30") == 0 || (v[0] == '1' && !v[1])) return 1;
    if (_stricmp(v, "90") == 0 || (v[0] == '2' && !v[1])) return 2;
    if (_stricmp(v, "120") == 0 || (v[0] == '3' && !v[1])) return 3;
    if (_stricmp(v, "144") == 0 || (v[0] == '4' && !v[1])) return 4;
    if (_stricmp(v, "uncapped") == 0 || _stricmp(v, "unlimited") == 0 || _stricmp(v, "max") == 0 ||
        (v[0] == '5' && !v[1])) return 5;
    return -1;
}

bool try_load_dll_path(const std::wstring& path) {
    HMODULE mod = LoadLibraryW(path.c_str());
    if (!mod) return false;
    void* rawSym = reinterpret_cast<void*>(GetProcAddress(mod, RSX_UPSCALE_QUERY_EXPORT));
    auto query = reinterpret_cast<rsx_upscale_plugin_query_v1_fn>(rawSym);
    if (!query) {
        g_reject_reason.store(1, std::memory_order_release);
        std::fprintf(stderr,
                     "[gt6-upscale] found DLL, but it does not export '%s' "
                     "(do not rename raw nvngx_dlss.dll directly; an ABI v1 bridge DLL is required — see include/rsx_upscale_plugin.h)\n",
                     RSX_UPSCALE_QUERY_EXPORT);
        FreeLibrary(mod);
        return false;
    }
    rsx_upscale_plugin_v1 tbl{};
    tbl.abi_version = RSX_UPSCALE_ABI_VERSION;
    tbl.struct_size = (uint32_t)sizeof(tbl);
    if (query(&tbl) != 0 ||
        tbl.abi_version != RSX_UPSCALE_ABI_VERSION ||
        tbl.struct_size < sizeof(rsx_upscale_plugin_v1) ||
        !tbl.init || !tbl.shutdown || !tbl.configure || !tbl.evaluate) {
        g_reject_reason.store(2, std::memory_order_release);
        std::fprintf(stderr, "[gt6-upscale] rejected incompatible plugin ABI from DLL\n");
        FreeLibrary(mod);
        return false;
    }
    g_reject_reason.store(0, std::memory_order_release);
    g_dll = mod;
    g_plugin = tbl;
    g_fg_plugin = {};
    g_fg_loaded.store(false, std::memory_order_release);
    void* rawFg = reinterpret_cast<void*>(GetProcAddress(mod, RSX_UPSCALE_FG_QUERY_EXPORT));
    if (rawFg) {
        auto fgQuery = reinterpret_cast<rsx_upscale_fg_query_v1_fn>(rawFg);
        rsx_upscale_fg_plugin_v1 fgt{};
        fgt.abi_version = RSX_UPSCALE_FG_ABI_VERSION;
        fgt.struct_size = static_cast<uint32_t>(sizeof(fgt));
        if (fgQuery(&fgt) == 0 &&
            fgt.abi_version == RSX_UPSCALE_FG_ABI_VERSION &&
            fgt.struct_size >= sizeof(rsx_upscale_fg_plugin_v1) &&
            fgt.fg_configure && fgt.fg_evaluate && fgt.fg_shutdown) {
            g_fg_plugin = fgt;
            g_fg_loaded.store(true, std::memory_order_release);
            rsx_upscale_set_fg_plugin_0239(&g_fg_plugin);
            std::fprintf(stderr, "[gt6-upscale] loaded FG plugin '%s'\n",
                         fgt.name ? fgt.name : "External FG Plugin");
        } else {
            rsx_upscale_set_fg_plugin_0239(nullptr);
        }
    } else {
        rsx_upscale_set_fg_plugin_0239(nullptr);
    }
    g_plugin_name = tbl.name ? tbl.name : "External Upscaler Plugin";
    g_loaded.store(true, std::memory_order_release);
    std::fprintf(stderr, "[gt6-upscale] loaded plugin '%s' (vendor=%s, caps=0x%X)\n",
                 g_plugin_name.c_str(), tbl.vendor ? tbl.vendor : "unknown", tbl.caps);
    return true;
}

std::wstring exe_directory() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring s(buf, n);
    size_t slash = s.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

float halton_rad_inv(uint32_t index, uint32_t base) {
    float f = 1.0f;
    float r = 0.0f;
    while (index > 0u) {
        f /= (float)base;
        r += f * (float)(index % base);
        index /= base;
    }
    return r;
}

} // namespace

extern "C" int gt6_upscale_host_probe(void) {
    std::lock_guard<std::mutex> lk(g_upscale_mtx);
    if (g_probed.load(std::memory_order_acquire)) return g_loaded.load(std::memory_order_acquire) ? 1 : 0;
    // The user can dedicate a session to native tiled photos. Avoid probing
    // a temporal bridge or negotiating a smaller input before RT allocation.
    const char* photo = std::getenv("LD_UPSCALE_PHOTO_0229");
    if (photo && !std::strcmp(photo, "1")) {
        g_probed.store(true, std::memory_order_release);
        std::fprintf(stderr, "[gt6-upscale] native photo session (0229)\n");
        return 0;
    }
    if (env_disabled("GT6_UPSCALE_PLUGIN")) {
        g_probed.store(true, std::memory_order_release);
        std::fprintf(stderr, "[gt6-upscale] disabled by GT6_UPSCALE_PLUGIN=0\n");
        return 0;
    }
    // 1. Explicit env path if set
    wchar_t envBuf[MAX_PATH] = {};
    DWORD envLen = GetEnvironmentVariableW(L"GT6_UPSCALE_DLL", envBuf, MAX_PATH);
    if (envLen > 0 && envLen < MAX_PATH) {
        if (try_load_dll_path(std::wstring(envBuf, envLen))) {
            g_probed.store(true, std::memory_order_release);
            return 1;
        }
    }
    // 2. Alongside executable, then plugins/ subfolder (respects GT6_UPSCALE_BACKEND=auto|fsr|dlss)
    const std::wstring dir = exe_directory();
    const char* backend = std::getenv("GT6_UPSCALE_BACKEND");
    const bool only_fsr = (backend && _stricmp(backend, "fsr") == 0);
    const bool only_dlss = (backend && _stricmp(backend, "dlss") == 0);
    std::vector<const wchar_t*> candidates;
    if (only_fsr) {
        candidates = {
            L"\\gt6_upscale_fsr.dll",
            L"\\plugins\\gt6_upscale_fsr.dll",
        };
    } else if (only_dlss) {
        candidates = {
            L"\\gt6_upscale_dlss.dll",
            L"\\plugins\\gt6_upscale_dlss.dll",
        };
    } else {
        candidates = {
            L"\\gt6_upscale_dlss.dll",
            L"\\plugins\\gt6_upscale_dlss.dll",
            L"\\gt6_upscale.dll",
            L"\\plugins\\gt6_upscale.dll",
        };
    }
    for (const wchar_t* rel : candidates) {
        if (try_load_dll_path(dir + rel)) {
            g_probed.store(true, std::memory_order_release);
            return 1;
        }
    }
    g_probed.store(true, std::memory_order_release);
    return 0;
}

extern "C" void gt6_upscale_host_unload(void) {
    std::lock_guard<std::mutex> lk(g_upscale_mtx);
    rsx_upscale_set_fg_plugin_0239(nullptr);
    g_fg_loaded.store(false, std::memory_order_release);
    g_fg_plugin = {};
    g_loaded.store(false, std::memory_order_release);
    g_probed.store(false, std::memory_order_release);
    g_reject_reason.store(0, std::memory_order_release);
    if (g_dll) {
        FreeLibrary(g_dll);
        g_dll = nullptr;
    }
    g_plugin = {};
    g_plugin_name.clear();
}

extern "C" const rsx_upscale_plugin_v1* gt6_upscale_host_plugin(void) {
    if (!g_probed.load(std::memory_order_acquire)) gt6_upscale_host_probe();
    return g_loaded.load(std::memory_order_acquire) ? &g_plugin : nullptr;
}

extern "C" uint32_t gt6_upscale_host_caps(void) {
    const rsx_upscale_plugin_v1* p = gt6_upscale_host_plugin();
    return p ? p->caps : 0u;
}

extern "C" const char* gt6_upscale_host_plugin_name(void) {
    if (!g_probed.load(std::memory_order_acquire)) gt6_upscale_host_probe();
    return g_loaded.load(std::memory_order_acquire) ? g_plugin_name.c_str() : "";
}

extern "C" int gt6_upscale_host_reject_reason(void) {
    if (!g_probed.load(std::memory_order_acquire)) gt6_upscale_host_probe();
    return g_loaded.load(std::memory_order_acquire) ? 0 : g_reject_reason.load(std::memory_order_acquire);
}

extern "C" void gt6_upscale_host_set_mode(int mode) {
    g_want_mode.store(std::clamp(mode, (int)RSX_UPSCALE_OFF, (int)RSX_UPSCALE_ULTRA_PERF),
                      std::memory_order_relaxed);
}

extern "C" int gt6_upscale_host_get_mode(void) {
    return g_want_mode.load(std::memory_order_relaxed);
}

extern "C" void gt6_upscale_host_set_fg(int enable) {
    g_want_fg.store(enable ? 1 : 0, std::memory_order_relaxed);
}

extern "C" int gt6_upscale_host_get_fg(void) {
    return g_want_fg.load(std::memory_order_relaxed);
}

extern "C" int gt6_upscale_host_effective_mode(void) {
    const uint32_t caps = gt6_upscale_host_caps();
    const int mode = g_want_mode.load(std::memory_order_relaxed);
    if (mode == RSX_UPSCALE_OFF || caps == 0u) return RSX_UPSCALE_OFF;
    int eff = mode;
    if (mode >= RSX_UPSCALE_DLAA && mode <= RSX_UPSCALE_PERF) {
        const int drop = g_auto_scale_drop.load(std::memory_order_relaxed);
        if (drop > 0) {
            eff = (std::min)((int)RSX_UPSCALE_PERF, mode + drop);
        }
    }
    if (eff == RSX_UPSCALE_DLAA) return (caps & RSX_UPSCALE_CAP_DLAA) ? eff : RSX_UPSCALE_OFF;
    return (caps & RSX_UPSCALE_CAP_SR) ? eff : RSX_UPSCALE_OFF;
}

extern "C" void gt6_upscale_host_set_auto_scale_drop_0242(int drop) {
    g_auto_scale_drop.store(std::clamp(drop, 0, 3), std::memory_order_relaxed);
}

extern "C" int gt6_upscale_host_get_auto_scale_drop_0242(void) {
    return g_auto_scale_drop.load(std::memory_order_relaxed);
}

extern "C" int gt6_upscale_host_max_scale_drops_0242(void) {
    const int mode = g_want_mode.load(std::memory_order_relaxed);
    if (mode >= RSX_UPSCALE_DLAA && mode <= RSX_UPSCALE_PERF) {
        return (int)RSX_UPSCALE_PERF - mode;
    }
    return 0;
}

extern "C" double gt6_upscale_host_scale_pixels_0242(int drop) {
    const int mode = g_want_mode.load(std::memory_order_relaxed);
    int eff = mode;
    if (mode >= RSX_UPSCALE_DLAA && mode <= RSX_UPSCALE_PERF && drop > 0) {
        eff = (std::min)((int)RSX_UPSCALE_PERF, mode + drop);
    }
    double div = 1.0;
    switch (eff) {
    case RSX_UPSCALE_QUALITY:    div = 1.5;   break;
    case RSX_UPSCALE_BALANCED:   div = 1.724; break;
    case RSX_UPSCALE_PERF:       div = 2.0;   break;
    case RSX_UPSCALE_ULTRA_PERF: div = 3.0;   break;
    default:                     div = 1.0;   break;
    }
    return 1.0 / (div * div);
}

extern "C" int gt6_upscale_host_effective_fg(void) {
    const uint32_t caps = gt6_upscale_host_caps();
    if (!(caps & RSX_UPSCALE_CAP_FG)) return 0;
    return g_want_fg.load(std::memory_order_relaxed) ? 1 : 0;
}

extern "C" void gt6_upscale_host_recommend_size(int mode, uint32_t display_w, uint32_t display_h,
                                                uint32_t* out_w, uint32_t* out_h) {
    if (!out_w || !out_h) return;
    const rsx_upscale_plugin_v1* p = gt6_upscale_host_plugin();
    if (p && p->recommend_render_size && mode != RSX_UPSCALE_OFF) {
        uint32_t rw = 0, rh = 0;
        if (p->recommend_render_size((uint32_t)mode, display_w, display_h, &rw, &rh) == 0 &&
            rw >= 64u && rh >= 64u) {
            *out_w = rw;
            *out_h = rh;
            return;
        }
    }
    // Standard DLSS scale ratios (NVIDIA spec): Quality 1.5x, Balanced 1.724x, Perf 2.0x, UltraPerf 3.0x
    double div = 1.0;
    switch (mode) {
    case RSX_UPSCALE_QUALITY:    div = 1.5;   break;
    case RSX_UPSCALE_BALANCED:   div = 1.724; break;
    case RSX_UPSCALE_PERF:       div = 2.0;   break;
    case RSX_UPSCALE_ULTRA_PERF: div = 3.0;   break;
    default:                     div = 1.0;   break;
    }
    uint32_t rw = (uint32_t)((double)display_w / div + 0.5);
    uint32_t rh = (uint32_t)((double)display_h / div + 0.5);
    rw = (rw + 1u) & ~1u;
    rh = (rh + 1u) & ~1u;
    if (rw < 64u) rw = 64u;
    if (rh < 64u) rh = 64u;
    if (rw > display_w) rw = display_w;
    if (rh > display_h) rh = display_h;
    *out_w = rw;
    *out_h = rh;
}

extern "C" uint32_t gt6_upscale_host_halton_phases_for_mode(int mode) {
    if (env_disabled("GT6_UPSCALE_HALTON_SCALE_0244")) {
        return 16u;
    }
    switch (mode) {
    case RSX_UPSCALE_DLAA:       return 8u;
    case RSX_UPSCALE_QUALITY:    return 16u;
    case RSX_UPSCALE_BALANCED:
    case RSX_UPSCALE_PERF:       return 32u;
    case RSX_UPSCALE_ULTRA_PERF: return 64u;
    default:                     return 16u;
    }
}

extern "C" uint32_t gt6_upscale_host_halton_phase_count(void) {
    const int mode = g_loaded.load(std::memory_order_acquire)
        ? gt6_upscale_host_effective_mode()
        : gt6_upscale_host_get_mode();
    return gt6_upscale_host_halton_phases_for_mode(mode);
}

extern "C" void gt6_upscale_host_halton_jitter(uint64_t frame_index, float* out_jx, float* out_jy) {
    const uint32_t phases = gt6_upscale_host_halton_phase_count();
    const uint32_t phase = (uint32_t)(frame_index % (uint64_t)phases) + 1u;
    if (out_jx) *out_jx = halton_rad_inv(phase, 2u) - 0.5f;
    if (out_jy) *out_jy = halton_rad_inv(phase, 3u) - 0.5f;
}

extern "C" void gt6_detail_set_shadow_scale(int mode) {
    // [GT6 0280] Guard 50%/25% (modes 1/2) in UI: GT6 shadow samplers read full-atlas UVs on
    // 0:0x48C0000/0:0x2560000 depth slots, creating black shadow bands when downscaled (verified
    // live on 0176). Expose only 0 (100% default) and 3 (Off) to UI; LD_SHADOW_SCALE still overrides.
    const int safe = (mode == 3) ? 3 : 0;
    g_shadow_scale.store(safe, std::memory_order_relaxed);
}

extern "C" int gt6_detail_get_shadow_scale(void) {
    static const int env = parse_shadow_env();
    return env >= 0 ? env : g_shadow_scale.load(std::memory_order_relaxed);
}

extern "C" void gt6_fps_mode_set(int mode) {
    g_fps_mode.store(std::clamp(mode, 0, 5), std::memory_order_relaxed);
}

extern "C" int gt6_fps_mode_get(void) {
    static const int env = parse_fps_env();
    return env >= 0 ? env : g_fps_mode.load(std::memory_order_relaxed);
}

extern "C" int gt6_fps_mode_target_hz(int mode) {
    switch (mode) {
    case 0: return 60;
    case 1: return 30;
    case 2: return 90;
    case 3: return 120;
    case 4: return 144;
    case 5: return 0; /* Uncapped */
    default: return 60;
    }
}
