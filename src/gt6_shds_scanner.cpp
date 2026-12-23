/* gt6_shds_scanner.cpp — [GT6 0282] Local EMAIN.ELF & runtime SHDS shader bundle scanner.
 *
 * Inspired by Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5, MIT License).
 *
 * GT6 1.22 'SHDS' container layout (big-endian, verified against EMAIN.ELF's 10 embedded bundles):
 *   +0x00: u32 magic      = 0x53484453 ('SHDS')
 *   +0x04: u32 total_size (bundle byte size)
 *   +0x14: u32 num_pairs
 *   +0x18: u16 num_vp (hi16), u16 num_fp (lo16)
 *   +0x1C: u32 off_pairs  (num_pairs * 0x0C)
 *   +0x20: u32 off_vps    (num_vp * 0x28)
 *   +0x28: u32 off_fp_base
 *   +0x64: FP table (num_fp entries * 0x20): [0]=meta_off, [1]=fp_ucode_off, [2]=fp_ucode_size
 *   +off_vps: VP table (num_vp entries * 0x28): [0]=vp_blob_off, [1]=vp_blob_size
 *     Inside each VP blob:
 *       +0x00: u16 num_insts (hi16)
 *       +0x04: u32 out_mask
 *       +0x08: u32 attr_mask
 *       +0x10: u32 ucode_off (lo16; followed by num_insts * 16 bytes of RSX NV4097 VP microcode)
 */
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "gt6_shds_scanner.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace {

struct StoredProgram {
    uint64_t hash64 = 0;
    std::vector<uint32_t> words;
    uint32_t attr_mask = 0;
    uint32_t out_mask = 0;
};

std::mutex g_mtx;
std::vector<StoredProgram> g_vps;
std::vector<StoredProgram> g_fps;
std::unordered_set<uint64_t> g_vp_hashes;
std::unordered_set<uint64_t> g_fp_hashes;
uint32_t g_bundles = 0;
uint32_t g_vp_total = 0;
uint32_t g_fp_total = 0;
uint32_t g_pairs_total = 0;
std::atomic<uint32_t> g_scan_done{0};
std::atomic<int> g_enabled{1};
std::atomic<bool> g_async_started{false};

bool env_disabled() {
    static const bool disabled = []() {
        const char* e = std::getenv("GT6_SHDS_PRECOMPILE");
        return e && e[0] == '0' && e[1] == '\0';
    }();
    return disabled;
}

inline uint32_t be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

inline uint64_t fnv1a64(const void* data, size_t n) {
    const uint8_t* p = (const uint8_t*)data;
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ull;
    }
    return h;
}

bool parse_one_shds_bundle(const uint8_t* base, size_t avail, uint32_t& out_size) {
    out_size = 0;
    if (avail < 0x64u) return false;
    if (be32(base) != 0x53484453u) return false; /* 'SHDS' */
    const uint32_t total_size = be32(base + 0x04u);
    if (total_size < 0x80u || (size_t)total_size > avail) return false;

    const uint32_t num_pairs = be32(base + 0x14u);
    const uint32_t counts    = be32(base + 0x18u);
    const uint32_t num_vp    = (counts >> 16) & 0xFFFFu;
    const uint32_t num_fp    = counts & 0xFFFFu;
    const uint32_t off_pairs = be32(base + 0x1Cu);
    const uint32_t off_vps   = be32(base + 0x20u);

    if (num_fp == 0u || num_fp > 4096u || num_vp > 4096u || num_pairs > 8192u) return false;
    const uint64_t fp_tbl_end = 0x64ull + (uint64_t)num_fp * 0x20ull;
    const uint64_t vp_tbl_end = (uint64_t)off_vps + (uint64_t)num_vp * 0x28ull;
    if (fp_tbl_end > total_size || vp_tbl_end > total_size || off_pairs > total_size) return false;

    std::vector<StoredProgram> local_vps;
    std::vector<StoredProgram> local_fps;
    local_vps.reserve(num_vp);
    local_fps.reserve(num_fp);

    // Extract RSX FP microcode entries
    for (uint32_t i = 0; i < num_fp; ++i) {
        const uint8_t* ent = base + 0x64u + i * 0x20u;
        const uint32_t fp_off = be32(ent + 0x04u);
        const uint32_t fp_sz  = be32(ent + 0x08u);
        if (fp_sz < 16u || (fp_sz & 15u) != 0u || (uint64_t)fp_off + fp_sz > total_size)
            continue;
        StoredProgram prog;
        prog.hash64 = fnv1a64(base + fp_off, fp_sz);
        prog.words.resize(fp_sz / 4u);
        for (uint32_t w = 0; w < prog.words.size(); ++w)
            prog.words[w] = be32(base + fp_off + w * 4u);
        local_fps.push_back(std::move(prog));
    }

    // Extract RSX VP microcode entries
    for (uint32_t i = 0; i < num_vp; ++i) {
        const uint8_t* ent = base + off_vps + i * 0x28u;
        const uint32_t vp_off = be32(ent + 0x00u);
        const uint32_t vp_sz  = be32(ent + 0x04u);
        if (vp_sz < 0x30u || (uint64_t)vp_off + vp_sz > total_size)
            continue;
        const uint8_t* vb = base + vp_off;
        const uint32_t w0 = be32(vb + 0x00u);
        const uint32_t num_insts = (w0 >> 16) & 0xFFFFu;
        const uint32_t out_mask  = be32(vb + 0x04u);
        const uint32_t attr_mask = be32(vb + 0x08u);
        const uint32_t ucode_off = be32(vb + 0x10u) & 0xFFFFu;
        const uint64_t ucode_sz  = (uint64_t)num_insts * 16ull;
        if (num_insts == 0u || num_insts > 512u || ucode_off < 0x18u || (uint64_t)ucode_off + ucode_sz > vp_sz)
            continue;
        StoredProgram prog;
        prog.attr_mask = attr_mask;
        prog.out_mask  = out_mask;
        prog.hash64    = fnv1a64(vb + ucode_off, (size_t)ucode_sz);
        prog.words.resize((size_t)(ucode_sz / 4ull));
        for (size_t w = 0; w < prog.words.size(); ++w)
            prog.words[w] = be32(vb + ucode_off + w * 4u);
        local_vps.push_back(std::move(prog));
    }

    if (local_fps.empty() && local_vps.empty()) return false;

    {
        std::lock_guard<std::mutex> lk(g_mtx);
        g_bundles++;
        g_pairs_total += num_pairs;
        g_vp_total += (uint32_t)local_vps.size();
        g_fp_total += (uint32_t)local_fps.size();
        for (auto& p : local_vps) {
            if (g_vp_hashes.insert(p.hash64).second)
                g_vps.push_back(std::move(p));
        }
        for (auto& p : local_fps) {
            if (g_fp_hashes.insert(p.hash64).second)
                g_fps.push_back(std::move(p));
        }
    }
    out_size = total_size;
    return true;
}

std::wstring utf8_to_wide(const char* s) {
    if (!s || !*s) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring w((size_t)(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, &w[0], n);
    return w;
}

std::wstring exe_dir_w() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring s(buf, n);
    size_t slash = s.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

bool file_exists_w(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

} // namespace

extern "C" uint32_t gt6_shds_scan_memory(const uint8_t* data, size_t size) {
    if (!data || size < 0x80u) return 0u;
    uint32_t count = 0u;
    size_t pos = 0u;
    while (pos + 0x80u <= size) {
        if (data[pos] == 'S' && data[pos + 1] == 'H' && data[pos + 2] == 'D' && data[pos + 3] == 'S') {
            uint32_t bundle_sz = 0u;
            if (parse_one_shds_bundle(data + pos, size - pos, bundle_sz)) {
                count++;
                pos += (bundle_sz + 3u) & ~3u;
                continue;
            }
        }
        pos += 4u;
    }
    return count;
}

extern "C" uint32_t gt6_shds_scan_file_w(const wchar_t* path) {
    if (!path || !*path) return 0u;
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0u;
    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(h, &fsz) || fsz.QuadPart < 0x80 || fsz.QuadPart > 512LL * 1024LL * 1024LL) {
        CloseHandle(h);
        return 0u;
    }
    HANDLE map = CreateFileMappingW(h, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!map) {
        CloseHandle(h);
        return 0u;
    }
    const uint8_t* view = (const uint8_t*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0);
    uint32_t found = 0u;
    if (view) {
        found = gt6_shds_scan_memory(view, (size_t)fsz.QuadPart);
        UnmapViewOfFile(view);
    }
    CloseHandle(map);
    CloseHandle(h);
    return found;
}

extern "C" uint32_t gt6_shds_scan_file_utf8(const char* path) {
    std::wstring w = utf8_to_wide(path);
    return w.empty() ? 0u : gt6_shds_scan_file_w(w.c_str());
}

extern "C" void gt6_shds_start_async_scan(const char* game_dir_utf8) {
    if (env_disabled() || !g_enabled.load(std::memory_order_relaxed)) {
        g_scan_done.store(1u, std::memory_order_release);
        return;
    }
    if (g_async_started.exchange(true)) return;
    g_scan_done.store(0u, std::memory_order_release);
    std::wstring gdir = utf8_to_wide(game_dir_utf8);
    std::thread([gdir]() {
        std::vector<std::wstring> cands;
        wchar_t envBuf[MAX_PATH] = {};
        DWORD envLen = GetEnvironmentVariableW(L"GT6_EMAIN_ELF", envBuf, MAX_PATH);
        if (envLen > 0 && envLen < MAX_PATH) cands.emplace_back(envBuf, envLen);
        if (!gdir.empty()) {
            cands.push_back(gdir + L"\\EMAIN.ELF");
            cands.push_back(gdir + L"\\dev_bdvd\\PS3_GAME\\USRDIR\\EMAIN.ELF");
        }
        const std::wstring ed = exe_dir_w();
        cands.push_back(ed + L"\\game\\EMAIN.ELF");
        cands.push_back(ed + L"\\EMAIN.ELF");
        for (const auto& p : cands) {
            if (file_exists_w(p)) {
                uint32_t n = gt6_shds_scan_file_w(p.c_str());
                if (n > 0u) {
                    gt6_shds_stats st{};
                    gt6_shds_get_stats(&st);
                    std::fprintf(stderr, "[gt6-shds] scanned local EMAIN.ELF: %u bundles, %u unique VP / %u unique FP ready for warmup\n",
                                 st.bundles_parsed, st.vp_unique, st.fp_unique);
                    break;
                }
            }
        }
        g_scan_done.store(1u, std::memory_order_release);
    }).detach();
}

extern "C" void gt6_shds_set_enabled(int enabled) {
    g_enabled.store(enabled ? 1 : 0, std::memory_order_relaxed);
}

extern "C" int gt6_shds_get_enabled(void) {
    if (env_disabled()) return 0;
    return g_enabled.load(std::memory_order_relaxed);
}

extern "C" void gt6_shds_get_stats(gt6_shds_stats* out_stats) {
    if (!out_stats) return;
    std::lock_guard<std::mutex> lk(g_mtx);
    out_stats->bundles_parsed = g_bundles;
    out_stats->vp_total       = g_vp_total;
    out_stats->fp_total       = g_fp_total;
    out_stats->vp_unique      = (uint32_t)g_vps.size();
    out_stats->fp_unique      = (uint32_t)g_fps.size();
    out_stats->pairs_total    = g_pairs_total;
    out_stats->scan_done      = g_scan_done.load(std::memory_order_acquire);
    out_stats->enabled        = gt6_shds_get_enabled() ? 1u : 0u;
}

extern "C" int gt6_shds_get_vp(uint32_t index, gt6_shds_program_view* out_view) {
    if (!out_view) return 0;
    std::lock_guard<std::mutex> lk(g_mtx);
    if (index >= g_vps.size()) return 0;
    const StoredProgram& p = g_vps[index];
    out_view->hash64     = p.hash64;
    out_view->words      = p.words.data();
    out_view->word_count = (uint32_t)p.words.size();
    out_view->attr_mask  = p.attr_mask;
    out_view->out_mask   = p.out_mask;
    return 1;
}

extern "C" int gt6_shds_get_fp(uint32_t index, gt6_shds_program_view* out_view) {
    if (!out_view) return 0;
    std::lock_guard<std::mutex> lk(g_mtx);
    if (index >= g_fps.size()) return 0;
    const StoredProgram& p = g_fps[index];
    out_view->hash64     = p.hash64;
    out_view->words      = p.words.data();
    out_view->word_count = (uint32_t)p.words.size();
    out_view->attr_mask  = 0u;
    out_view->out_mask   = 0u;
    return 1;
}

extern "C" void gt6_shds_reset(void) {
    std::lock_guard<std::mutex> lk(g_mtx);
    g_vps.clear();
    g_fps.clear();
    g_vp_hashes.clear();
    g_fp_hashes.clear();
    g_bundles = 0;
    g_vp_total = 0;
    g_fp_total = 0;
    g_pairs_total = 0;
    g_scan_done.store(0u, std::memory_order_release);
    g_async_started.store(false, std::memory_order_release);
}
