#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "gt6_owner_trace_0190.h"
#include "gt6_pass_0192.h"
#include "ps3recomp/include/gcm_producer_0192.h"
#include "gt6_lod_0190.h"
#include "ps3recomp/runtime/spu/spu_context.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include "gt6_request_0206.h"
#include "gt6_post_0208.h"
#include "gt6_input_plan_0206.h"
#include "gt6_vehicle_hub_0210.h"

extern "C" {
int gt6_eval_trace192 = 0;
int gt6_graph_active210 = 0;
#ifdef _MSC_VER
__declspec(thread) int gt6_eval_ready194 = 0;
#else
__thread int gt6_eval_ready194 = 0;
#endif
typedef void (*spu_dma_get_hook_fn)(uint32_t spu_id, uint32_t image_id,
                                    uint32_t overlay_id, uint32_t pc,
                                    uint32_t lsa, uint32_t ea, uint32_t size,
                                    const uint8_t* data);
#if defined(_MSC_VER)
__declspec(selectany) spu_dma_get_hook_fn g_spu_get_hook = nullptr;
__declspec(selectany) spu_dma_get_hook_fn g_spu_put_obs_hook = nullptr;
#else
__attribute__((weak)) spu_dma_get_hook_fn g_spu_get_hook = nullptr;
__attribute__((weak)) spu_dma_get_hook_fn g_spu_put_obs_hook = nullptr;
#endif
static inline void spu_dma_set_get_hook(spu_dma_get_hook_fn fn)
{
    __atomic_store_n(&g_spu_get_hook, fn, __ATOMIC_RELEASE);
}
static inline void spu_dma_set_put_obs_hook(spu_dma_get_hook_fn fn)
{
    __atomic_store_n(&g_spu_put_obs_hook, fn, __ATOMIC_RELEASE);
}
}

namespace {

constexpr uint32_t kMaxEntries = 256;
constexpr uint32_t kModelPacketSets = 1024;
constexpr uint32_t kModelPacketWays = 4;
constexpr uint32_t kJSets = 4096;
constexpr uint32_t kJWays = 4; // 16,384 total slots
constexpr uint32_t kAuxCacheCap = 2048;
constexpr uint32_t kMaxSpus = 64;
constexpr uint32_t kLsSlotsPerSpu = 1024;
constexpr uint32_t kLinkShards = 16;
constexpr uint32_t kLinkRingCap = 1024;
constexpr uint32_t kSampleRingCap = 64;
constexpr uint32_t kMaxSampleIndex = 512;
constexpr uint32_t kMaxTestProofs = 256;
constexpr uint32_t kMaxSampleReplays = 128;
constexpr uint32_t kMaxSeenModels = 256;

constexpr uint32_t kDefaultMaxLinks = 262144;
constexpr uint32_t kDefaultMaxSamples = 128;
constexpr uint32_t kDefaultSampleStride = 64;

inline uint32_t read_be32(const uint8_t* p)
{
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
           (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline uint16_t read_be16(const uint8_t* p)
{
    return static_cast<uint16_t>((uint16_t(p[0]) << 8) | uint16_t(p[1]));
}

inline float read_be_f32(const uint8_t* p)
{
    const uint32_t bits = read_be32(p);
    float val = 0.0f;
    std::memcpy(&val, &bits, sizeof(val));
    return val;
}

inline uint64_t host_qpc_now()
{
    LARGE_INTEGER li{};
    QueryPerformanceCounter(&li);
    return static_cast<uint64_t>(li.QuadPart);
}

inline uint64_t host_qpc_hz()
{
    LARGE_INTEGER li{};
    QueryPerformanceFrequency(&li);
    return li.QuadPart > 0 ? static_cast<uint64_t>(li.QuadPart) : 10000000ull;
}

inline uint32_t hash_ea(uint32_t ea)
{
    uint32_t x = ea >> 4;
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    return x;
}

inline void seqlock_acquire(std::atomic<uint32_t>& seq, uint32_t& acquired_val)
{
    uint32_t expected = seq.load(std::memory_order_relaxed);
    for (;;) {
        if (expected & 1u) {
            expected = seq.load(std::memory_order_relaxed);
            continue;
        }
        if (seq.compare_exchange_weak(expected, expected + 1u,
                                      std::memory_order_acquire,
                                      std::memory_order_relaxed)) {
            acquired_val = expected + 1u;
            return;
        }
    }
}

inline void seqlock_release(std::atomic<uint32_t>& seq, uint32_t acquired_val)
{
    seq.store(acquired_val + 1u, std::memory_order_release);
}

const char* producer_str(uint8_t producer)
{
    switch (producer) {
    case GT6_OWNER_PRODUCER_PPU_DIRECT: return "ppu_direct";
    case GT6_OWNER_PRODUCER_SPU_IMG236: return "spu_img236";
    default: return "unknown";
    }
}

const char* role_str(uint32_t role)
{
    switch (role) {
    case OWNER_ROLE_PLAYER_HUMAN: return "player_human";
    case OWNER_ROLE_BSPEC_PLAYER: return "bspec_player";
    case OWNER_ROLE_AI: return "ai";
    default: return "unknown";
    }
}

uint32_t normalize_pass_kind(uint32_t pass_kind)
{
    if (pass_kind == 0x1703u)
        return GT6_PASS_ALT_1703;
    return pass_kind;
}

const char* pass_str(uint32_t pass_kind)
{
    switch (normalize_pass_kind(pass_kind)) {
    case GT6_PASS_MAIN: return "main";
    case GT6_PASS_MIRROR: return "mirror";
    case GT6_PASS_SHADOW:
    case GT6_PASS_ALT_1703: return "shadow";
    case GT6_PASS_ENV: return "env";
    case GT6_PASS_REPLAY: return "replay";
    case GT6_PASS_OTHER:
    case GT6_PASS_UI: return "other";
    default: return "unknown";
    }
}

enum RejectCode : uint8_t {
    REJ_NONE = 0,
    REJ_UNMATCHED_MISSING_GET = 1,
    REJ_UNMATCHED_SHORT_GET = 2,
    REJ_UNMATCHED_MISSING_DMA_SEQ = 3,
    REJ_UNMATCHED_J_EA = 4,
    REJ_UNMATCHED_STALE_J_GEN = 5,
    REJ_AMBIGUOUS_DUP_PUT = 6,
    REJ_J_PAYLOAD_MISMATCH = 7,
    REJ_R16_MISMATCH = 8,
    REJ_PLAYER_PROTECTED = 9,
    REJ_BSPEC_PROTECTED = 10,
    REJ_UNKNOWN_OWNER = 11,
    REJ_STALE_OWNER_GEN = 12,
    REJ_STALE_RACE_GEN = 13,
    REJ_STALE_VIEW_GEN = 14,
    REJ_NON_MAIN_PASS = 15,
    REJ_CAMERA_FOCUSED = 16,
    REJ_REPLAY_MODE = 17,
    REJ_PIT_MODE = 18,
    REJ_CAMERA_ZOOM_TRANSITION = 19,
    REJ_MISSING_CAMERA_K = 20,
    REJ_UNVERIFIED_PERSPECTIVE = 21,
    REJ_MISSING_SPHERE = 22,
    REJ_DIST_LT_80M = 23,
    REJ_DIAM_GT_48PX = 24,
    REJ_UNVERIFIED_GEOM_ERROR_OR_EDGES = 25,
    REJ_ERROR_GT_0_25PX = 26,
    REJ_DROPPED = 27,
    REJ_OVERFLOW = 28,
    REJ_INVALID = 29
};

const char* reject_reason_str(uint8_t code)
{
    switch (code) {
    case REJ_NONE: return "none";
    case REJ_UNMATCHED_MISSING_GET:
    case REJ_UNMATCHED_SHORT_GET:
    case REJ_UNMATCHED_MISSING_DMA_SEQ:
    case REJ_UNMATCHED_J_EA:
    case REJ_UNMATCHED_STALE_J_GEN:
        return "unmatched";
    case REJ_AMBIGUOUS_DUP_PUT:
        return "ambiguous";
    case REJ_J_PAYLOAD_MISMATCH:
        return "j_payload_mismatch";
    case REJ_R16_MISMATCH:
        return "r16_mismatch";
    case REJ_PLAYER_PROTECTED:
        return "player_protected";
    case REJ_BSPEC_PROTECTED:
        return "bspec_protected";
    case REJ_UNKNOWN_OWNER:
        return "unverified";
    case REJ_STALE_OWNER_GEN:
        return "stale_owner_gen";
    case REJ_STALE_RACE_GEN:
        return "stale_race_gen";
    case REJ_STALE_VIEW_GEN:
        return "stale_view_gen";
    case REJ_NON_MAIN_PASS:
        return "non_main_pass";
    case REJ_CAMERA_FOCUSED:
        return "camera_focused";
    case REJ_REPLAY_MODE:
        return "replay_mode";
    case REJ_PIT_MODE:
        return "pit_mode";
    case REJ_CAMERA_ZOOM_TRANSITION:
        return "camera_zoom_transition";
    case REJ_MISSING_CAMERA_K:
        return "missing_camera_k";
    case REJ_UNVERIFIED_PERSPECTIVE:
        return "unverified_perspective";
    case REJ_MISSING_SPHERE:
        return "missing_sphere";
    case REJ_DIST_LT_80M:
        return "dist_lt_80m";
    case REJ_DIAM_GT_48PX:
        return "diam_gt_48px";
    case REJ_UNVERIFIED_GEOM_ERROR_OR_EDGES:
        return "unverified_geom_error_or_edges";
    case REJ_ERROR_GT_0_25PX:
        return "error_gt_0_25px";
    case REJ_DROPPED:
        return "dropped";
    case REJ_OVERFLOW:
        return "overflow";
    default:
        return "invalid";
    }
}

/* -------------------- Host-side fixed tables -------------------- */

struct EntryRecord {
    uint32_t owner_id;
    uint32_t owner_gen;
    uint32_t race_gen;
    uint32_t entry_ea;
    uint32_t car_slot_ea;
    uint32_t entry_index;
    uint32_t sim_obj_ea;
    uint32_t render_instance_id;
    uint32_t driver_ea;
    uint32_t driver_vt;
    uint32_t ctl_ea;
    uint32_t ctl_ai_flag;
    uint32_t bspec_active;
    uint32_t player_owned_hint;
    uint32_t role;
    uint8_t alive;
    uint8_t valid;
};

struct EntryTable {
    std::atomic<uint32_t> seq{0};
    EntryRecord slots[kMaxEntries]{};
    uint32_t next_owner_id = 1;
};

struct ViewState {
    std::atomic<uint32_t> seq{0};
    uint32_t race_gen = 0;
    uint32_t view_gen = 0;
    uint32_t focused_render_instance_id = 0;
    uint32_t is_replay = 0;
    uint32_t is_pit = 0;
    uint32_t zoom_or_transition = 0;
};

static Gt6InputPlan206 plan206;
struct SubmitSnapshot {
    uint64_t input_plan206 = 0;
    uint64_t model206 = 0, observed206 = 0;
    uint64_t serial208 = 0;
    uint64_t submit_seq = 0;
    uint64_t request_qpc199 = 0;
    uint64_t request_run199 = 0;
    uint32_t race_gen = 0;
    uint32_t view_gen = 0;
    uint32_t owner_id = 0;
    uint32_t owner_gen = 0;
    uint32_t role = OWNER_ROLE_UNKNOWN;
    uint32_t render_instance_id = 0;
    uint32_t modelset_id = 0;
    uint32_t part_id = 0;
    uint32_t patch_group_id = 0;
    uint32_t view_id = 0;
    uint32_t pass_kind = GT6_PASS_MAIN;
    uint32_t focus_flag = 0;
    uint32_t is_replay = 0;
    uint32_t is_pit = 0;
    uint32_t zoom_or_transition = 0;
    uint32_t ctx_pc = 0;
    uint32_t guest_frame = 0;
    uint32_t present = 0;
    uint64_t qpc = 0;
    float viewport_w = 0.0f;
    float viewport_h = 0.0f;
    float render_scale_x = 1.0f;
    float render_scale_y = 1.0f;
    int sphere_is_world_space = 0;
    float sphere_x = 0.0f;
    float sphere_y = 0.0f;
    float sphere_z = 0.0f;
    float sphere_radius_m = 0.0f;
    uint8_t k_bytes[80]{};
    uint8_t has_k_bytes = 0;
    uint8_t active = 0;
};

struct ModelPacketSlot {
    uint32_t packet_ea = 0;
    uint64_t submit_gen = 0;
    SubmitSnapshot snap{};
    uint8_t valid = 0;
};

struct ModelPacketSet {
    std::atomic<uint32_t> seq{0};
    ModelPacketSlot ways[kModelPacketWays]{};
};

struct SpuActiveJob {
    std::atomic<uint32_t> seq{0};
    uint32_t spu_id = 0;
    uint32_t image_id = 0;
    uint32_t overlay_id = 0;
    uint32_t pc = 0;
    uint32_t packet_ea = 0;
    uint64_t job_seq = 0;
    uint8_t matched_submit = 0;
    uint8_t valid = 0;
    SubmitSnapshot snap{};
};

struct JEntry {
    uint32_t j_ea = 0;
    uint32_t next_j_ea = 0;
    uint32_t header_ea = 0;
    uint32_t k_ea = 0;
    uint32_t m_ea = 0;
    uint32_t source_s_bits = 0;
    uint32_t race_gen = 0;
    uint32_t view_gen = 0;
    uint32_t owner_id = 0;
    uint32_t owner_gen = 0;
    uint32_t role = OWNER_ROLE_UNKNOWN;
    uint32_t render_instance_id = 0;
    uint32_t modelset_id = 0;
    uint32_t part_id = 0;
    uint32_t patch_group_id = 0;
    uint32_t view_id = 0;
    uint32_t pass_kind = GT6_PASS_MAIN;
    uint32_t focus_flag = 0;
    uint32_t is_replay = 0;
    uint32_t is_pit = 0;
    uint32_t zoom_or_transition = 0;
    uint32_t guest_frame = 0;
    uint32_t present = 0;
    uint32_t ctx_pc = 0;
    uint32_t put_spu_id = 0;
    uint32_t put_image_id = 0;
    uint32_t put_overlay_id = 0;
    uint64_t j_gen = 0;
    uint64_t submit_seq = 0;
    uint64_t job_seq = 0;
    uint64_t put_dma_seq = 0;
    uint64_t put_qpc = 0;
    uint64_t request_qpc199 = 0;
    uint64_t request_run199 = 0;
    uint64_t write_qpc199 = 0;
    uint64_t job_run200 = 0;
    uint64_t issue206 = 0, model206 = 0, observed206 = 0, input_plan206 = 0;
    uint32_t next206 = 0;
    uint64_t serial208 = 0;
    uint64_t write_seq = 0;
    float viewport_w = 0.0f;
    float viewport_h = 0.0f;
    float render_scale_x = 1.0f;
    float render_scale_y = 1.0f;
    float sphere_x = 0.0f;
    float sphere_y = 0.0f;
    float sphere_z = 0.0f;
    float sphere_radius_m = 0.0f;
    uint8_t sphere_is_world_space = 0;
    uint8_t producer = GT6_OWNER_PRODUCER_UNKNOWN;
    uint8_t duplicate_put = 0;
    uint8_t ambiguous = 0;
    uint8_t has_j_bytes = 0;
    uint8_t has_m_bytes = 0;
    uint8_t has_k_bytes = 0;
    uint8_t has_e_bytes = 0;
    uint8_t valid = 0;
    uint8_t j_bytes[96]{};
    uint8_t m_bytes[48]{};
    uint8_t k_bytes[80]{};
    uint8_t e_bytes[8]{};
};

// A subsequent 0xC2F848 allocation patches the preceding J+0. Record
// exactly this producer write. Do not relax the original 96-byte check
// for any other packet, infer an edge from an EA, or modify the guest.
struct PendingPacket206 {
    const void* ctx;
    uint64_t run;
    uint32_t list, header, expected, count;
    struct Node { uint32_t ea; uint64_t gen; } nodes[256];
};
static thread_local PendingPacket206 packet206;

static bool match_packet206(const JEntry& j,const uint8_t* p)
{
    if (!j.issue206) return !std::memcmp(j.j_bytes,p,96);
    return read_be32(p)==j.next206 && !std::memcmp(j.j_bytes+4,p+4,92);
}

struct JSet {
    std::atomic<uint32_t> seq{0};
    JEntry ways[kJWays]{};
};

template <size_t Bytes>
struct AuxCacheEntry {
    std::atomic<uint32_t> seq{0};
    uint32_t ea = 0;
    uint32_t spu_id = 0;
    uint64_t dma_seq = 0;
    uint8_t data[Bytes]{};
    uint8_t valid = 0;
};

struct LsGetSlot {
    uint32_t spu = 0;
    uint32_t lsa = 0;
    uint32_t ea = 0;
    uint32_t size = 0;
    uint32_t image_id = 0;
    uint32_t overlay_id = 0;
    uint32_t pc = 0;
    uint64_t dma_seq = 0;
    uint64_t get_gen = 0;
    uint64_t j_gen_at_get = 0;
    uint64_t qpc = 0;
    uint8_t full_j_match199 = 0;
    uint8_t valid = 0;
};

#include "gt6_owner_aux_0192.h"
static thread_local Aux192 pending192{};
static thread_local uint64_t last_origin_dma199, last_job_dma200;
static bool collect_job200()
{
    return __atomic_load_n(&gcm_stages200_enabled, __ATOMIC_ACQUIRE) != 0;
}
static bool collect_origin199()
{
    return __atomic_load_n(&gt6_graph_active210,__ATOMIC_ACQUIRE) ||
        (gcm_trace192 && __atomic_load_n(&gcm_chain199_enabled, __ATOMIC_ACQUIRE));
}
static bool aux192 = true, projection192 = true;
static std::atomic<uint64_t> scope192{1};
struct SpuLsState {
    std::atomic<uint32_t> seq{0};
    std::atomic<uint64_t> active_j_pages[4]{}; // 256 x 1KB pages
    LsGetSlot slots[kLsSlotsPerSpu]{};
};

struct TestGeomProofSlot {
    uint32_t j_ea = 0;
    int unchanged_edges = 0;
    float error_m = 0.0f;
    uint8_t valid = 0;
};

struct SampleReplaySlot {
    uint32_t j_ea = 0;
    uint32_t num_control_points = 0;
    float control_points_xyz[32 * 3]{};
    int original_bin = 0;
    uint32_t output_capacity = 0;
    char patch_type[32]{};
    int unchanged_edges = 0;
    int shared_subdiv_consistent = 0;
    int subdiv_full = 0;
    int subdiv_scaled = 0;
    uint8_t raw_patch_bytes[256]{};
    uint32_t raw_patch_size = 0;
    uint8_t valid = 0;
};

/* ctx_pc is the reader. Distinguish it from the PC which issued the GET
 * and from the writer of this particular J version. No new timer calls. */
struct OwnerRoute201 {
    uint64_t request, write, get, write_dma;
    uint32_t write_pc, get_pc, writer, image, overlay;
};
static bool route201_enabled;
struct OwnerLinkRecord {
    OwnerRoute201 route201;
    uint64_t run_id;
    uint64_t submit_seq;
    uint64_t j_gen;
    uint64_t dma_seq;
    uint64_t qpc;
    uint64_t job_seq;
    uint32_t race_gen;
    uint32_t view_gen;
    uint32_t owner_id;
    uint32_t owner_gen;
    uint32_t role;
    uint32_t render_instance_id;
    uint32_t modelset_id;
    uint32_t part_id;
    uint32_t patch_group_id;
    uint32_t view_id;
    uint32_t pass_kind;
    uint32_t j_ea;
    uint32_t ls_slot;
    uint32_t guest_frame;
    uint32_t present;
    uint32_t spu_id;
    uint32_t image_id;
    uint32_t overlay;
    uint32_t ctx_pc;
    uint32_t source_s_bits;
    float depth_m;
    float radius_m;
    float diam_px;
    float error_px;
    uint8_t producer;
    uint8_t matched;
    uint8_t owner_verified;
    uint8_t ai_owner_verified;
    uint8_t dist_size_pass;
    uint8_t quality_certified;
    uint8_t applied;
    uint8_t r16_match;
    uint8_t reject_code;
};

struct OwnerSampleRecord {
    OwnerLinkRecord link{};
    uint32_t k_ea = 0;
    uint32_t m_ea = 0;
    uint32_t e_ea = 0;
    float x_m = 0.0f;
    float y_m = 0.0f;
    float focal_x_px = 0.0f;
    float focal_y_px = 0.0f;
    float viewport_w = 0.0f;
    float viewport_h = 0.0f;
    float render_scale_x = 1.0f;
    float render_scale_y = 1.0f;
    float source_s = 0.0f;
    uint8_t perspective_verified = 0;
    uint8_t has_j = 0;
    uint8_t has_m = 0;
    uint8_t has_k = 0;
    uint8_t has_e = 0;
    uint8_t j_bytes[96]{};
    uint8_t m_bytes[48]{};
    uint8_t k_bytes[80]{};
    uint8_t e_bytes[8]{};
    char category[32]{};
    uint8_t has_replay = 0;
    SampleReplaySlot replay{};
};

template <typename T, uint32_t Cap>
struct BoundedRing {
    static_assert((Cap & (Cap - 1u)) == 0u, "Cap must be power of 2");
    struct Slot {
        std::atomic<uint64_t> seq{0};
        T data{};
    };
    alignas(64) std::atomic<uint64_t> head{0};
    alignas(64) std::atomic<uint64_t> tail{0};
    Slot slots[Cap]{};

    void reset()
    {
        head.store(0, std::memory_order_relaxed);
        tail.store(0, std::memory_order_relaxed);
        for (uint32_t i = 0; i < Cap; ++i)
            slots[i].seq.store(i, std::memory_order_relaxed);
    }

    bool push(const T& item, uint32_t effective_cap)
    {
        const uint32_t bound = (effective_cap > 0 && effective_cap <= Cap) ? effective_cap : Cap;
        uint64_t pos = head.load(std::memory_order_relaxed);
        for (;;) {
            const uint64_t current_tail = tail.load(std::memory_order_acquire);
            if (pos >= current_tail + bound)
                return false;
            Slot& slot = slots[pos & (Cap - 1u)];
            const uint64_t seq = slot.seq.load(std::memory_order_acquire);
            const int64_t diff = static_cast<int64_t>(seq) - static_cast<int64_t>(pos);
            if (diff == 0) {
                if (head.compare_exchange_weak(pos, pos + 1u, std::memory_order_relaxed)) {
                    slot.data = item;
                    slot.seq.store(pos + 1u, std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) {
                return false;
            } else {
                pos = head.load(std::memory_order_relaxed);
            }
        }
    }

    bool pop(T& out)
    {
        uint64_t pos = tail.load(std::memory_order_relaxed);
        Slot& slot = slots[pos & (Cap - 1u)];
        const uint64_t seq = slot.seq.load(std::memory_order_acquire);
        const int64_t diff = static_cast<int64_t>(seq) - static_cast<int64_t>(pos + 1u);
        if (diff < 0)
            return false;
        if (diff > 0) {
            // Concurrent producer still committing or another consumer? Single consumer here.
            return false;
        }
        out = slot.data;
        tail.store(pos + 1u, std::memory_order_release);
        slot.seq.store(pos + Cap, std::memory_order_release);
        return true;
    }
};

struct SampleIndexEntry {
    char sample_id[24]{};
    char file[40]{};
    char category[32]{};
    char producer[16]{};
    char role[16]{};
    uint8_t replayable = 0;
};

struct SeenModel {
    uint32_t modelset_id = 0;
    uint32_t first_owner_id = 0;
    uint8_t saw_multi = 0;
    uint8_t valid = 0;
};

/* Global host-only state */
EntryTable g_entries;
ViewState g_view_state;
ModelPacketSet g_model_packets[kModelPacketSets];
std::atomic<uint32_t> g_model_packets_written{0};
SpuActiveJob g_spu_jobs[kMaxSpus];
// A model packet GET can refresh attribution but must not reset the execution clock.
struct alignas(64) JobClock191 {
    std::atomic<uint64_t> start{0};
    std::atomic<uint32_t> id{0}, image{0}, overlay{0}, module{0};
};
JobClock191 g_clock191[kMaxSpus];
bool g_scope191 = true;
JSet g_j_table[kJSets];
AuxCacheEntry<80> g_k_cache[kAuxCacheCap];
AuxCacheEntry<48> g_m_cache[kAuxCacheCap];
AuxCacheEntry<8> g_e_cache[kAuxCacheCap];
SpuLsState g_spu_ls[kMaxSpus];

std::atomic<uint32_t> g_test_proof_seq{0};
TestGeomProofSlot g_test_proofs[kMaxTestProofs];

std::atomic<uint32_t> g_replay_seq{0};
SampleReplaySlot g_sample_replays[kMaxSampleReplays];

std::atomic<uint32_t> g_seen_model_seq{0};
SeenModel g_seen_models[kMaxSeenModels];

BoundedRing<OwnerLinkRecord, kLinkRingCap> g_link_rings[kLinkShards];
BoundedRing<OwnerSampleRecord, kSampleRingCap> g_sample_ring;

// Capture the actual 20 x XYZ x four-lane output, never a guessed 16-point
// surface. These observations do not create a geometry certificate.
struct Eval192 {
    OwnerLinkRecord link;
    uint32_t start, n, group, selector[4];
    uint8_t result[960];
    uint32_t base, index, edge, edge_ls, matrix_ls;
    uint64_t matrix_dma, edge_dma;
    uint8_t matrix[48], bytes[8];
};
static BoundedRing<Eval192, 64> eval_ring192;
static std::atomic<unsigned> eval_count192{0};
static thread_local Eval192 evaluation192{};
static thread_local bool eval_armed192;
static bool pair194;
static std::atomic<unsigned> generic194{0}, probes194{0}, paired194{0};
static constexpr unsigned kProbeLimit194 = 32768;

thread_local SubmitSnapshot t_submit{};
// Restore the enclosing submit after nested model/part calls. A protected
// inner call hides the outer identity. Over-depth work stays unidentified.
static constexpr unsigned kParentLimit194 = 8;
thread_local SubmitSnapshot t_parents194[kParentLimit194];
thread_local unsigned t_depth194 = 0;

std::atomic<uint64_t> g_run_id{0};
std::atomic<uint64_t> g_qpc_hz{10000000ull};
std::atomic<uint64_t> g_next_submit_seq{1};
std::atomic<uint64_t> g_next_job_seq{1};
std::atomic<uint64_t> g_next_dma_seq{1};
std::atomic<uint64_t> g_next_j_gen{1};
std::atomic<uint64_t> g_next_write_seq{1};
std::atomic<uint64_t> g_next_get_gen{1};

/* Cumulative & window counters */
std::atomic<uint64_t> g_attempted{0};
// One category increment per event. A drain cannot tear the numerator
// away from its denominator and does not serialize the SPU producers.
struct alignas(64) Window191 {
    std::atomic<uint64_t> bin[4]{};
    std::atomic<uint64_t> project[2]{};
    std::atomic<uint64_t> ordinal{0};
    std::atomic<uint64_t> skipped{0};
    std::atomic<uint64_t> total_skipped{0};
};
Window191 g_window191[kLinkShards];
uint32_t g_link_stride191 = 1;
bool g_hub191 = true;
bool g_window_stats_enabled = true;
std::atomic<uint64_t> g_recorded{0};
std::atomic<uint64_t> g_dropped{0};
std::atomic<uint64_t> g_overflow{0};
std::atomic<uint64_t> g_unmatched{0};
std::atomic<uint64_t> g_ambiguous{0};
std::atomic<uint64_t> g_invalid{0};
std::atomic<uint64_t> g_sampled_queued{0};
std::atomic<uint64_t> g_sampled_written{0};
std::atomic<uint64_t> g_matched{0};
std::atomic<uint64_t> g_owner_verified{0};
std::atomic<uint64_t> g_ai_owner_verified{0};
std::atomic<uint64_t> g_dist_size_passed{0};
std::atomic<uint64_t> g_quality_certified{0};
std::atomic<uint64_t> g_applied{0};
std::atomic<uint64_t> g_pre_provider_rejected{0};
std::atomic<uint64_t> g_pre_reject_reasons[8]{};
std::atomic<uint64_t> g_ppu_direct_links{0};
std::atomic<uint64_t> g_spu_img236_links{0};
std::atomic<uint64_t> g_sample_cat_mask{0};

/* Last-link snapshot for deterministic tests */
std::atomic<uint32_t> g_last_seq{0};
uint32_t g_last_role = OWNER_ROLE_UNKNOWN;
uint32_t g_last_owner_id = 0;
uint32_t g_last_owner_gen = 0;
uint32_t g_last_matched = 0;
uint32_t g_last_ai_owner_verified = 0;
uint32_t g_last_live_unfocused = 0;
uint32_t g_last_dist_size_pass = 0;
uint32_t g_last_quality_certified = 0;
uint32_t g_last_applied = 0;
uint8_t g_last_reject_code = REJ_NONE;

/* Output config (cold path only) */
char g_out_dir[512]{};
uint32_t g_max_links = kDefaultMaxLinks;
uint32_t g_max_samples = kDefaultMaxSamples;
uint32_t g_sample_stride = kDefaultSampleStride;
uint32_t g_effective_ring_cap = kLinkRingCap;
bool g_initialized = false;
bool g_provider_registered = false;
bool g_dirs_created = false;
FILE* g_links_fp = nullptr;
SampleIndexEntry g_sample_index[kMaxSampleIndex]{};
uint32_t g_sample_index_count = 0;

/* -------------------- Helper lookups (hot-path safe) -------------------- */

uint32_t classify_role(uint32_t driver_vt, uint32_t ctl_ai_flag,
                       uint32_t bspec_active, uint32_t player_owned_hint,
                       uint32_t entry_ea, uint32_t car_slot_ea,
                       uint32_t render_instance_id, int alive)
{
    if (!alive)
        return OWNER_ROLE_UNKNOWN;
    if (driver_vt == GT6_OWNER_VT_HUMAN)
        return OWNER_ROLE_PLAYER_HUMAN;
    if (bspec_active != 0 || player_owned_hint != 0)
        return OWNER_ROLE_BSPEC_PLAYER;
    if (ctl_ai_flag == 0)
        return OWNER_ROLE_PLAYER_HUMAN;
    if (driver_vt == GT6_OWNER_VT_GROVE && entry_ea != 0 && car_slot_ea != 0 && render_instance_id != 0)
        return OWNER_ROLE_AI;
    return OWNER_ROLE_UNKNOWN;
}

bool lookup_entry_by_render_instance(uint32_t render_instance_id, EntryRecord& out)
{
    if (render_instance_id == 0)
        return false;
    for (;;) {
        const uint32_t s1 = g_entries.seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        bool found = false;
        EntryRecord tmp{};
        for (uint32_t i = 0; i < kMaxEntries; ++i) {
            const auto& e = g_entries.slots[i];
            if (e.valid && e.render_instance_id == render_instance_id) {
                tmp = e;
                found = true;
                break;
            }
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_entries.seq.load(std::memory_order_acquire) == s1) {
            if (found)
                out = tmp;
            return found;
        }
    }
}

bool lookup_entry_by_owner_id(uint32_t owner_id, EntryRecord& out)
{
    if (owner_id == 0)
        return false;
    for (;;) {
        const uint32_t s1 = g_entries.seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        bool found = false;
        EntryRecord tmp{};
        for (uint32_t i = 0; i < kMaxEntries; ++i) {
            const auto& e = g_entries.slots[i];
            if (e.valid && e.owner_id == owner_id) {
                tmp = e;
                found = true;
                break;
            }
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_entries.seq.load(std::memory_order_acquire) == s1) {
            if (found)
                out = tmp;
            return found;
        }
    }
}

void read_view_state(ViewState& out)
{
    for (;;) {
        const uint32_t s1 = g_view_state.seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        out.race_gen = g_view_state.race_gen;
        out.view_gen = g_view_state.view_gen;
        out.focused_render_instance_id = g_view_state.focused_render_instance_id;
        out.is_replay = g_view_state.is_replay;
        out.is_pit = g_view_state.is_pit;
        out.zoom_or_transition = g_view_state.zoom_or_transition;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_view_state.seq.load(std::memory_order_acquire) == s1)
            return;
    }
}

bool lookup_j_entry(uint32_t j_ea, JEntry& out)
{
    if (j_ea == 0)
        return false;
    JSet& set = g_j_table[hash_ea(j_ea) & (kJSets - 1u)];
    for (;;) {
        const uint32_t s1 = set.seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        bool found = false;
        JEntry tmp{};
        for (uint32_t w = 0; w < kJWays; ++w) {
            if (set.ways[w].valid && set.ways[w].j_ea == j_ea) {
                tmp = set.ways[w];
                found = true;
                break;
            }
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        if (set.seq.load(std::memory_order_acquire) == s1) {
            if (found)
                out = tmp;
            return found;
        }
    }
}

template <size_t Bytes>
void store_aux_cache(AuxCacheEntry<Bytes>* table, uint32_t ea, uint32_t spu_id,
                     uint64_t dma_seq, const uint8_t* data)
{
    if (!ea || !data)
        return;
    auto& slot = table[hash_ea(ea) & (kAuxCacheCap - 1u)];
    uint32_t acq = 0;
    seqlock_acquire(slot.seq, acq);
    slot.ea = ea;
    slot.spu_id = spu_id;
    slot.dma_seq = dma_seq;
    std::memcpy(slot.data, data, Bytes);
    slot.valid = 1;
    seqlock_release(slot.seq, acq);
}

template <size_t Bytes>
bool lookup_aux_cache(AuxCacheEntry<Bytes>* table, uint32_t ea,
                      uint8_t* out_data, uint64_t* out_dma_seq)
{
    if (!ea)
        return false;
    auto& slot = table[hash_ea(ea) & (kAuxCacheCap - 1u)];
    for (;;) {
        const uint32_t s1 = slot.seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        const bool ok = (slot.valid && slot.ea == ea);
        uint64_t seq_val = slot.dma_seq;
        uint8_t buf[Bytes]{};
        if (ok)
            std::memcpy(buf, slot.data, Bytes);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (slot.seq.load(std::memory_order_acquire) == s1) {
            if (ok) {
                std::memcpy(out_data, buf, Bytes);
                if (out_dma_seq)
                    *out_dma_seq = seq_val;
            }
            return ok;
        }
    }
}

inline uint32_t spu_slot_index(uint32_t spu_id)
{
    return spu_id & (kMaxSpus - 1u);
}

bool lookup_ls_get(uint32_t spu_id, uint32_t lsa, LsGetSlot& out)
{
    SpuLsState& st = g_spu_ls[spu_slot_index(spu_id)];
    const uint32_t idx = (lsa >> 4) & (kLsSlotsPerSpu - 1u);
    for (;;) {
        const uint32_t s1 = st.seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        const LsGetSlot cand = st.slots[idx];
        std::atomic_thread_fence(std::memory_order_acquire);
        if (st.seq.load(std::memory_order_acquire) == s1) {
            if (cand.valid && cand.lsa == lsa && cand.spu == spu_id) {
                out = cand;
                return true;
            }
            return false;
        }
    }
}

bool lookup_test_geom_proof(uint32_t j_ea, int& unchanged_edges, float& error_m)
{
    if (!j_ea)
        return false;
    for (;;) {
        const uint32_t s1 = g_test_proof_seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        bool found = false;
        int ue = 0;
        float em = 0.0f;
        for (uint32_t i = 0; i < kMaxTestProofs; ++i) {
            const auto& p = g_test_proofs[i];
            if (p.valid && p.j_ea == j_ea) {
                found = true;
                ue = p.unchanged_edges;
                em = p.error_m;
                break;
            }
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_test_proof_seq.load(std::memory_order_acquire) == s1) {
            if (found) {
                unchanged_edges = ue;
                error_m = em;
            }
            return found;
        }
    }
}

bool lookup_sample_replay(uint32_t j_ea, SampleReplaySlot& out)
{
    if (!j_ea)
        return false;
    for (;;) {
        const uint32_t s1 = g_replay_seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        bool found = false;
        SampleReplaySlot tmp{};
        for (uint32_t i = 0; i < kMaxSampleReplays; ++i) {
            if (g_sample_replays[i].valid && g_sample_replays[i].j_ea == j_ea) {
                tmp = g_sample_replays[i];
                found = true;
                break;
            }
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_replay_seq.load(std::memory_order_acquire) == s1) {
            if (found)
                out = tmp;
            return found;
        }
    }
}

bool check_same_model_multi_owner(uint32_t modelset_id, uint32_t owner_id)
{
    if (!modelset_id || !owner_id)
        return false;
    uint32_t acq = 0;
    seqlock_acquire(g_seen_model_seq, acq);
    bool multi = false;
    int empty_idx = -1;
    for (uint32_t i = 0; i < kMaxSeenModels; ++i) {
        auto& m = g_seen_models[i];
        if (!m.valid) {
            if (empty_idx < 0)
                empty_idx = static_cast<int>(i);
            continue;
        }
        if (m.modelset_id == modelset_id) {
            if (m.first_owner_id != owner_id) {
                m.saw_multi = 1;
                multi = true;
            } else {
                multi = (m.saw_multi != 0);
            }
            seqlock_release(g_seen_model_seq, acq);
            return multi;
        }
    }
    if (empty_idx >= 0) {
        auto& m = g_seen_models[empty_idx];
        m.modelset_id = modelset_id;
        m.first_owner_id = owner_id;
        m.saw_multi = 0;
        m.valid = 1;
    }
    seqlock_release(g_seen_model_seq, acq);
    return false;
}

void write_j_entry_common(uint32_t j_ea, uint32_t header_ea, uint32_t prev_j_ea,
                          uint8_t producer, uint32_t part_id, uint32_t patch_group_id,
                          uint32_t ctx_pc, uint32_t put_spu_id, uint32_t put_image_id,
                          uint32_t put_overlay_id, uint64_t put_dma_seq, uint64_t job_seq,
                          const SubmitSnapshot& snap, const uint8_t* j_bytes_96,
                          const uint8_t* m_bytes_48, const uint8_t* k_bytes_80,
                          const uint8_t* e_bytes_8, uint32_t guest_frame,
                          uint32_t present, uint64_t qpc)
{
    if (j_ea == 0)
        return;

    // If chaining from prev_j_ea, note forward link in host table only (never mutate guest).
    if (prev_j_ea != 0) {
        JSet& pset = g_j_table[hash_ea(prev_j_ea) & (kJSets - 1u)];
        uint32_t pacq = 0;
        seqlock_acquire(pset.seq, pacq);
        for (uint32_t w = 0; w < kJWays; ++w) {
            if (pset.ways[w].valid && pset.ways[w].j_ea == prev_j_ea) {
                pset.ways[w].next_j_ea = j_ea;
                break;
            }
        }
        seqlock_release(pset.seq, pacq);
    }

    JSet& set = g_j_table[hash_ea(j_ea) & (kJSets - 1u)];
    uint32_t acq = 0;
    seqlock_acquire(set.seq, acq);

    int target_way = -1;
    uint64_t oldest_wseq = UINT64_MAX;
    int oldest_way = 0;
    for (uint32_t w = 0; w < kJWays; ++w) {
        if (set.ways[w].valid && set.ways[w].j_ea == j_ea) {
            target_way = static_cast<int>(w);
            break;
        }
        if (!set.ways[w].valid && target_way < 0)
            target_way = static_cast<int>(w);
        if (set.ways[w].write_seq < oldest_wseq) {
            oldest_wseq = set.ways[w].write_seq;
            oldest_way = static_cast<int>(w);
        }
    }
    if (target_way < 0)
        target_way = oldest_way;

    JEntry& dst = set.ways[target_way];
    const bool same_ea = (dst.valid && dst.j_ea == j_ea);
    const bool dup_put = same_ea &&
                         ((snap.submit_seq != 0 && dst.submit_seq == snap.submit_seq &&
                           dst.view_gen == snap.view_gen && dst.race_gen == snap.race_gen) ||
                          (job_seq != 0 && dst.job_seq == job_seq &&
                           dst.view_gen == snap.view_gen));

    const uint64_t new_j_gen = g_next_j_gen.fetch_add(1, std::memory_order_relaxed);
    const uint64_t new_wseq = g_next_write_seq.fetch_add(1, std::memory_order_relaxed);

    dst = JEntry{};
    dst.j_ea = j_ea;
    dst.header_ea = header_ea;
    dst.producer = producer;
    dst.j_gen = new_j_gen;
    dst.write_seq = new_wseq;
    dst.duplicate_put = dup_put ? 1u : 0u;
    dst.ambiguous = dup_put ? 1u : 0u;
    dst.race_gen = snap.race_gen;
    dst.view_gen = snap.view_gen;
    dst.submit_seq = snap.submit_seq;
    dst.owner_id = snap.owner_id;
    dst.owner_gen = snap.owner_gen;
    dst.role = snap.role;
    dst.render_instance_id = snap.render_instance_id;
    dst.modelset_id = snap.modelset_id;
    dst.part_id = part_id ? part_id : snap.part_id;
    dst.patch_group_id = patch_group_id ? patch_group_id : snap.patch_group_id;
    dst.view_id = snap.view_id;
    dst.pass_kind = snap.pass_kind;
    dst.focus_flag = snap.focus_flag;
    dst.is_replay = snap.is_replay;
    dst.is_pit = snap.is_pit;
    dst.zoom_or_transition = snap.zoom_or_transition;
    dst.guest_frame = guest_frame ? guest_frame : snap.guest_frame;
    dst.present = present ? present : snap.present;
    dst.ctx_pc = (ctx_pc || producer == GT6_OWNER_PRODUCER_SPU_IMG236) ? ctx_pc : snap.ctx_pc;
    dst.put_spu_id = put_spu_id;
    dst.put_image_id = put_image_id;
    dst.put_overlay_id = put_overlay_id;
    dst.put_dma_seq = put_dma_seq;
    dst.job_seq = job_seq;
    dst.put_qpc = qpc ? qpc : (snap.qpc ? snap.qpc : host_qpc_now());
    // A real J write timestamp is useful even without a verified car.
    // Never use the synthetic put_qpc fallback or infer a submit/role.
    if (collect_origin199() && collect_job200() && !dup_put && j_bytes_96 && qpc)
        dst.job_run200 = g_run_id.load(std::memory_order_relaxed);
    if (collect_origin199() && !dup_put && j_bytes_96 && snap.active && snap.submit_seq &&
        snap.owner_id && snap.owner_gen && snap.race_gen && snap.view_gen &&
        snap.request_run199 == g_run_id.load(std::memory_order_relaxed) &&
        snap.request_qpc199 && qpc >= snap.request_qpc199) {
        dst.request_qpc199 = snap.request_qpc199;
        dst.request_run199 = snap.request_run199;
        dst.write_qpc199 = qpc;
        dst.input_plan206 = snap.input_plan206;
        if (producer == GT6_OWNER_PRODUCER_SPU_IMG236 && snap.model206 &&
            snap.request_qpc199 <= snap.model206 && snap.model206 <= snap.observed206 &&
            snap.observed206 <= qpc) {
            dst.model206 = snap.model206;
            dst.observed206 = snap.observed206;
            dst.serial208 = snap.serial208;
        }
    }
    dst.viewport_w = snap.viewport_w;
    dst.viewport_h = snap.viewport_h;
    dst.render_scale_x = snap.render_scale_x;
    dst.render_scale_y = snap.render_scale_y;
    dst.sphere_is_world_space = static_cast<uint8_t>(snap.sphere_is_world_space != 0);
    dst.sphere_x = snap.sphere_x;
    dst.sphere_y = snap.sphere_y;
    dst.sphere_z = snap.sphere_z;
    dst.sphere_radius_m = snap.sphere_radius_m;

    if (j_bytes_96) {
        std::memcpy(dst.j_bytes, j_bytes_96, 96);
        dst.has_j_bytes = 1;
        dst.next_j_ea = read_be32(j_bytes_96 + 0x00);
        dst.k_ea = read_be32(j_bytes_96 + 0x04);
        dst.m_ea = read_be32(j_bytes_96 + 0x24);
        dst.source_s_bits = read_be32(j_bytes_96 + 0x3C);
    }
    if (m_bytes_48) {
        std::memcpy(dst.m_bytes, m_bytes_48, 48);
        dst.has_m_bytes = 1;
    }
    if (k_bytes_80) {
        std::memcpy(dst.k_bytes, k_bytes_80, 80);
        dst.has_k_bytes = 1;
    } else if (snap.has_k_bytes) {
        std::memcpy(dst.k_bytes, snap.k_bytes, 80);
        dst.has_k_bytes = 1;
    }
    if (e_bytes_8) {
        std::memcpy(dst.e_bytes, e_bytes_8, 8);
        dst.has_e_bytes = 1;
    }
    dst.valid = 1;
    if (producer==GT6_OWNER_PRODUCER_PPU_DIRECT && packet206.ctx) {
        auto& q=packet206;
        if (q.expected!=j_ea || q.count==256u || !dst.has_j_bytes || dst.ambiguous ||
            dst.next_j_ea || (q.run!=dst.job_run200 && q.run!=dst.request_run199)) {
            q.ctx=nullptr;
        } else {
            q.nodes[q.count++]={j_ea,new_j_gen};
            q.expected=0;
        }
    }
    seqlock_release(set.seq, acq);
}

void push_link_record(const OwnerLinkRecord& rec)
{
    const uint32_t shard = rec.spu_id & (kLinkShards - 1u);
    auto& w = g_window191[shard];
    if (g_window_stats_enabled && rec.reject_code != REJ_INVALID) {
        const uint32_t bin = ((rec.source_s_bits & 0x7fffffffu) ? 2u : 0u) + !!rec.dist_size_pass;
        w.bin[bin].fetch_add(1, std::memory_order_relaxed);
    }
    if (g_link_stride191 > 1u) {
        const uint64_t i = w.ordinal.fetch_add(1, std::memory_order_relaxed);
        // Rotate the sampled lane to avoid aliasing a periodic part order.
        if (i % g_link_stride191 != ((i / g_link_stride191 + shard) % g_link_stride191)) {
            w.skipped.fetch_add(1, std::memory_order_relaxed);
            w.total_skipped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
    if (!g_link_rings[shard].push(rec, g_effective_ring_cap)) {
        g_overflow.fetch_add(1, std::memory_order_relaxed);
        g_dropped.fetch_add(1, std::memory_order_relaxed);
    }
}

void maybe_queue_sample(const OwnerSampleRecord& sample_in, bool same_model_multi)
{
    if (g_max_samples == 0)
        return;
    const uint64_t already = g_sampled_queued.load(std::memory_order_relaxed);
    if (already >= g_max_samples)
        return;

    // Bitmask categories:
    // 0: ppu_direct, 1: spu_img236, 2: same_model_diff_cars, 3: player,
    // 4: near, 5: far, 6: focus_switch, 7: threshold_boundary, 8: conflict_unmatched
    uint32_t bit = 31;
    const char* cat = nullptr;
    const auto& lk = sample_in.link;
    if (!lk.matched || lk.reject_code == REJ_AMBIGUOUS_DUP_PUT) {
        bit = 8;
        cat = "conflict_unmatched";
    } else if (lk.reject_code == REJ_CAMERA_FOCUSED || lk.reject_code == REJ_STALE_VIEW_GEN) {
        bit = 6;
        cat = "focus_switch";
    } else if (lk.role == OWNER_ROLE_PLAYER_HUMAN || lk.role == OWNER_ROLE_BSPEC_PLAYER) {
        bit = 3;
        cat = "player";
    } else if (same_model_multi) {
        bit = 2;
        cat = "same_model_diff_cars";
    } else if (std::isfinite(lk.depth_m) &&
               ((lk.depth_m >= 70.0f && lk.depth_m <= 95.0f) ||
                (std::isfinite(lk.diam_px) && lk.diam_px >= 40.0f && lk.diam_px <= 56.0f) ||
                (std::isfinite(lk.error_px) && lk.error_px >= 0.20f && lk.error_px <= 0.30f))) {
        bit = 7;
        cat = "threshold_boundary";
    } else if (std::isfinite(lk.depth_m) && (lk.depth_m < 80.0f || (std::isfinite(lk.diam_px) && lk.diam_px > 48.0f))) {
        bit = 4;
        cat = "near";
    } else if (lk.dist_size_pass && lk.role == OWNER_ROLE_AI) {
        bit = 5;
        cat = "far";
    } else if (lk.producer == GT6_OWNER_PRODUCER_PPU_DIRECT) {
        bit = 0;
        cat = "ppu_direct";
    } else if (lk.producer == GT6_OWNER_PRODUCER_SPU_IMG236) {
        bit = 1;
        cat = "spu_img236";
    }

    bool take = false;
    if (bit < 9) {
        const uint64_t mask = 1ull << bit;
        const uint64_t prev = g_sample_cat_mask.fetch_or(mask, std::memory_order_relaxed);
        if ((prev & mask) == 0)
            take = true;
    }
    if (!take && g_sample_stride > 0) {
        const uint64_t attempt = g_attempted.load(std::memory_order_relaxed);
        if ((attempt % g_sample_stride) == 0) {
            take = true;
            if (!cat)
                cat = producer_str(lk.producer);
        }
    }
    if (!take)
        return;

    const uint64_t cur = g_sampled_queued.fetch_add(1, std::memory_order_relaxed);
    if (cur >= g_max_samples) {
        g_sampled_queued.fetch_sub(1, std::memory_order_relaxed);
        return;
    }

    OwnerSampleRecord rec = sample_in;
    std::snprintf(rec.category, sizeof(rec.category), "%s", cat ? cat : "stride");
    SampleReplaySlot replay{};
    if (lookup_sample_replay(lk.j_ea, replay)) {
        rec.has_replay = 1;
        rec.replay = replay;
    }
    if (!g_sample_ring.push(rec, kSampleRingCap)) {
        g_sampled_queued.fetch_sub(1, std::memory_order_relaxed);
    }
}

void record_last_status(const OwnerLinkRecord& rec, uint32_t live_unfocused)
{
    uint32_t acq = 0;
    seqlock_acquire(g_last_seq, acq);
    g_last_role = rec.role;
    g_last_owner_id = rec.owner_id;
    g_last_owner_gen = rec.owner_gen;
    g_last_matched = rec.matched;
    g_last_ai_owner_verified = rec.ai_owner_verified;
    g_last_live_unfocused = live_unfocused;
    g_last_dist_size_pass = rec.dist_size_pass;
    g_last_quality_certified = rec.quality_certified;
    g_last_applied = rec.applied;
    g_last_reject_code = rec.reject_code;
    seqlock_release(g_last_seq, acq);
}

/* -------------------- Gt6Lod0190ProofProvider -------------------- */

int provide_lod_0190(const Gt6Lod0190Link* request, Gt6Lod0190View* view)
{
    gt6_eval_ready194 = 0;
    if (__atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED))
        gt6_vehicle_production210.signal(false);
    if (gt6_owner_scope210()) gcm_tls192.address = 0;
    if (collect_origin199()) { gcm_tls199 = {}; gcm_job200 = {}; gcm_tls206 = {}; gcm_tls208 = {}; }
    evaluation192.link.matched = 0;
    eval_armed192 = false;
    if (!view)
        return 0;
    std::memset(view, 0, sizeof(*view));
    view->error_m = std::numeric_limits<float>::quiet_NaN();

    const uint64_t qpc_now = host_qpc_now();
    const uint64_t attempted_idx = g_attempted.fetch_add(1, std::memory_order_relaxed) + 1u;
    (void)attempted_idx;

    OwnerLinkRecord rec{};
    rec.run_id = g_run_id.load(std::memory_order_relaxed);
    rec.qpc = qpc_now;

    if (!request || !request->context) {
        rec.reject_code = REJ_INVALID;
        g_invalid.fetch_add(1, std::memory_order_relaxed);
        record_last_status(rec, 0);
        push_link_record(rec);
        return 0;
    }

    const struct spu_context* ctx = request->context;
    rec.spu_id = ctx->spu_id;
    rec.image_id = request->image_id;
    rec.overlay = static_cast<uint32_t>(ctx->resident_ovl);
    rec.ctx_pc = ctx->pc;
    rec.ls_slot = request->ls_address;
    rec.source_s_bits = request->source_s_bits;
    rec.depth_m = std::numeric_limits<float>::quiet_NaN();
    rec.radius_m = std::numeric_limits<float>::quiet_NaN();
    rec.diam_px = std::numeric_limits<float>::quiet_NaN();
    rec.error_px = std::numeric_limits<float>::quiet_NaN();

    const uint32_t j3c_bits = read_be32(request->link + 0x3C);
    rec.r16_match = (j3c_bits == request->source_s_bits) ? 1u : 0u;
    if (!rec.r16_match) {
        rec.reject_code = REJ_R16_MISMATCH;
        g_invalid.fetch_add(1, std::memory_order_relaxed);
        record_last_status(rec, 0);
        push_link_record(rec);
        return 0;
    }

    // Grab current SPU job_seq if tracked.
    {
        SpuActiveJob& job = g_spu_jobs[spu_slot_index(ctx->spu_id)];
        for (;;) {
            const uint32_t s1 = job.seq.load(std::memory_order_acquire);
            if (s1 & 1u)
                continue;
            const uint64_t js = job.valid ? job.job_seq : 0ull;
            std::atomic_thread_fence(std::memory_order_acquire);
            if (job.seq.load(std::memory_order_acquire) == s1) {
                rec.job_seq = js;
                break;
            }
        }
    }

    // 1. Lookup SPU LS GET entry for (spu_id, ls_address).
    LsGetSlot get_slot{};
    if (!lookup_ls_get(ctx->spu_id, request->ls_address, get_slot)) {
        rec.reject_code = REJ_UNMATCHED_MISSING_GET;
        g_unmatched.fetch_add(1, std::memory_order_relaxed);
        record_last_status(rec, 0);
        push_link_record(rec);
        OwnerSampleRecord samp{};
        samp.link = rec;
        samp.has_j = 1;
        std::memcpy(samp.j_bytes, request->link, 96);
        maybe_queue_sample(samp, false);
        return 0;
    }
    rec.j_ea = get_slot.ea;
    rec.dma_seq = get_slot.dma_seq;
    if (get_slot.size != 96u || get_slot.image_id != rec.image_id || get_slot.overlay_id != rec.overlay) {
        rec.reject_code = REJ_UNMATCHED_SHORT_GET;
        g_unmatched.fetch_add(1, std::memory_order_relaxed);
        record_last_status(rec, 0);
        push_link_record(rec);
        return 0;
    }
    if (get_slot.dma_seq == 0) {
        rec.reject_code = REJ_UNMATCHED_MISSING_DMA_SEQ;
        g_unmatched.fetch_add(1, std::memory_order_relaxed);
        record_last_status(rec, 0);
        push_link_record(rec);
        return 0;
    }

    // 2. Lookup producer J-EA table entry.
    JEntry j_entry{};
    if (!lookup_j_entry(get_slot.ea, j_entry)) {
        rec.reject_code = REJ_UNMATCHED_J_EA;
        g_unmatched.fetch_add(1, std::memory_order_relaxed);
        record_last_status(rec, 0);
        push_link_record(rec);
        OwnerSampleRecord samp{};
        samp.link = rec;
        samp.has_j = 1;
        std::memcpy(samp.j_bytes, request->link, 96);
        maybe_queue_sample(samp, false);
        return 0;
    }

    rec.producer = j_entry.producer;
    rec.race_gen = j_entry.race_gen;
    rec.view_gen = j_entry.view_gen;
    rec.submit_seq = j_entry.submit_seq;
    rec.owner_id = j_entry.owner_id;
    rec.owner_gen = j_entry.owner_gen;
    rec.role = j_entry.role;
    rec.render_instance_id = j_entry.render_instance_id;
    rec.modelset_id = j_entry.modelset_id;
    rec.part_id = j_entry.part_id;
    rec.patch_group_id = j_entry.patch_group_id;
    rec.view_id = j_entry.view_id;
    rec.pass_kind = j_entry.pass_kind;
    rec.j_gen = j_entry.j_gen;
    rec.guest_frame = j_entry.guest_frame;
    rec.present = j_entry.present;
    if (rec.job_seq == 0)
        rec.job_seq = j_entry.job_seq;

    if (j_entry.producer == GT6_OWNER_PRODUCER_PPU_DIRECT)
        g_ppu_direct_links.fetch_add(1, std::memory_order_relaxed);
    else if (j_entry.producer == GT6_OWNER_PRODUCER_SPU_IMG236)
        g_spu_img236_links.fetch_add(1, std::memory_order_relaxed);

    // Check duplicate PUT / ambiguous write.
    if (j_entry.duplicate_put || j_entry.ambiguous) {
        rec.reject_code = REJ_AMBIGUOUS_DUP_PUT;
        g_ambiguous.fetch_add(1, std::memory_order_relaxed);
        record_last_status(rec, 0);
        push_link_record(rec);
        OwnerSampleRecord samp{};
        samp.link = rec;
        samp.has_j = 1;
        std::memcpy(samp.j_bytes, request->link, 96);
        maybe_queue_sample(samp, false);
        return 0;
    }

    // Verify exact write generation at GET matches current write generation in J-EA table.
    if (get_slot.j_gen_at_get == 0 || get_slot.j_gen_at_get != j_entry.j_gen) {
        rec.reject_code = REJ_UNMATCHED_STALE_J_GEN;
        g_unmatched.fetch_add(1, std::memory_order_relaxed);
        record_last_status(rec, 0);
        push_link_record(rec);
        OwnerSampleRecord samp{};
        samp.link = rec;
        samp.has_j = 1;
        std::memcpy(samp.j_bytes, request->link, 96);
        maybe_queue_sample(samp, false);
        return 0;
    }

    // Verify J+0x04..0x5F payload & J+0x3C == source_s_bits (J+0x00 may be updated by next-link chain).
    if (j_entry.source_s_bits != request->source_s_bits ||
        (j_entry.has_j_bytes && std::memcmp(request->link + 4, j_entry.j_bytes + 4, 92) != 0)) {
        rec.reject_code = REJ_J_PAYLOAD_MISMATCH;
        g_unmatched.fetch_add(1, std::memory_order_relaxed);
        record_last_status(rec, 0);
        push_link_record(rec);
        return 0;
    }

    // Matched producer -> DMA GET -> consumer!
    rec.matched = 1;
    if (gt6_owner_scope210()) {
        auto& s = gcm_tls192;
        if (s.module == 249 && s.run == rec.run_id && s.spu == rec.spu_id &&
            s.image == rec.image_id && s.overlay == rec.overlay && s.tick[2] &&
            s.tick[0] <= get_slot.qpc && get_slot.qpc <= s.tick[2]) {
            s.job = rec.job_seq ? rec.job_seq : s.scope;
            s.generation = get_slot.j_gen_at_get;
            s.dma = get_slot.dma_seq;
            s.tick[1] = get_slot.qpc;
            s.tick[3] = rec.qpc;
            s.link = get_slot.ea;
            s.address = read_be32(request->link + 12);
            s.pc = 0x15b0cu;
        }
    }
    g_matched.fetch_add(1, std::memory_order_relaxed);

    // 3. Verify owner against live EntryTable (role, owner_gen, race_gen).
    ViewState vs{};
    read_view_state(vs);
    EntryRecord entry_rec{};
    const bool has_owner = lookup_entry_by_owner_id(j_entry.owner_id, entry_rec);
    const bool owner_alive_same_gen = has_owner && entry_rec.alive &&
                                      entry_rec.owner_gen == j_entry.owner_gen;
    const uint32_t live_role = owner_alive_same_gen ? entry_rec.role : OWNER_ROLE_UNKNOWN;
    rec.role = live_role;

    const bool known_owner = owner_alive_same_gen &&
                             (live_role == OWNER_ROLE_PLAYER_HUMAN ||
                              live_role == OWNER_ROLE_BSPEC_PLAYER ||
                              live_role == OWNER_ROLE_AI);
    rec.owner_verified = known_owner ? 1u : 0u;
    rec.ai_owner_verified = (owner_alive_same_gen && live_role == OWNER_ROLE_AI) ? 1u : 0u;
    if (rec.owner_verified)
        g_owner_verified.fetch_add(1, std::memory_order_relaxed);
    if (rec.ai_owner_verified)
        g_ai_owner_verified.fetch_add(1, std::memory_order_relaxed);

    view->ai_owner_verified = rec.ai_owner_verified ? 1 : 0;

    // 4. Verify live unfocused main view (no stale race/view gen, no focus, no replay, no non-main pass).
    const bool race_gen_ok = (vs.race_gen == 0 || j_entry.race_gen == vs.race_gen) &&
                             (!owner_alive_same_gen || entry_rec.race_gen == j_entry.race_gen);
    const bool view_gen_ok = (vs.view_gen == 0 || j_entry.view_gen == vs.view_gen);
    if (collect_origin199()) {
        const auto& scope = gcm_tls192;
        // Separate, single-use packet provenance. This can never authorize
        // adaptive LOD, vehicle attribution, or a request timestamp.
        if (collect_job200() && scope.run && scope.run == rec.run_id &&
            scope.run == j_entry.job_run200 && scope.scope && scope.address &&
            !(scope.address & 3u) && scope.link == get_slot.ea &&
            scope.generation == j_entry.j_gen && scope.dma == get_slot.dma_seq &&
            scope.dma && scope.dma != last_job_dma200 && get_slot.full_j_match199 &&
            j_entry.has_j_bytes && j_entry.put_qpc && j_entry.put_qpc <= get_slot.qpc &&
            get_slot.qpc <= qpc_now && match_packet206(j_entry,request->link)) {
            gcm_job200 = {0, 0, j_entry.put_qpc, scope.run, scope.scope,
                          scope.generation, scope.dma, scope.link, scope.address};
            last_job_dma200 = scope.dma;
        }
        if (known_owner && entry_rec.render_instance_id == j_entry.render_instance_id &&
            race_gen_ok && view_gen_ok && vs.race_gen && vs.view_gen &&
            scope.run && scope.run == rec.run_id && scope.run == j_entry.request_run199 &&
            scope.scope && scope.address && !(scope.address & 3u) && scope.link == get_slot.ea &&
            scope.generation == j_entry.j_gen && scope.dma == get_slot.dma_seq &&
            get_slot.dma_seq != last_origin_dma199 && get_slot.full_j_match199 && j_entry.has_j_bytes &&
            j_entry.submit_seq && j_entry.request_qpc199 &&
            j_entry.request_qpc199 <= j_entry.write_qpc199 &&
            j_entry.write_qpc199 <= get_slot.qpc && get_slot.qpc <= qpc_now &&
            match_packet206(j_entry,request->link)) {
            gcm_tls199 = {j_entry.submit_seq, j_entry.request_qpc199, j_entry.write_qpc199,
                          scope.run, scope.scope, scope.generation, scope.dma, scope.link, scope.address};
            last_origin_dma199 = get_slot.dma_seq;
            if (route201_enabled && j_entry.producer == GT6_OWNER_PRODUCER_SPU_IMG236 &&
                j_entry.put_dma_seq && j_entry.ctx_pc && get_slot.pc) {
                rec.route201 = {j_entry.request_qpc199, j_entry.write_qpc199, get_slot.qpc,
                    j_entry.put_dma_seq, j_entry.ctx_pc, get_slot.pc, j_entry.put_spu_id,
                    j_entry.put_image_id, j_entry.put_overlay_id};
            }
        }
        if ((gcm_tls199.submit || gcm_job200.dma) && j_entry.put_qpc &&
            (!j_entry.issue206 || (j_entry.put_qpc <= j_entry.issue206 && j_entry.issue206 <= get_slot.qpc))) {
            const bool car=gcm_tls199.submit!=0;
            gcm_tls206 = {scope.run,scope.scope,scope.generation,scope.dma,j_entry.put_qpc,
                j_entry.issue206,car ? j_entry.model206 : 0u,car ? j_entry.observed206 : 0u,
                scope.link,scope.address,car ? j_entry.owner_id : 0u,car ? j_entry.owner_gen : 0u,
                car ? j_entry.race_gen : 0u,car ? j_entry.view_gen : 0u,
                car ? j_entry.input_plan206 : 0u};
            if (car && j_entry.serial208) {
                const auto r=gt6_post208::get(j_entry.serial208,scope.run,j_entry.submit_seq,
                                              j_entry.model206,j_entry.observed206);
                gcm_tls208={r.key.run,r.key.submit,r.key.model,r.enter,r.before,r.post,r.advanced,r.retries};
            }
        }
    }
    // After the immutability proof for J, only a host credit can be
    // reserved. The matrix and vertex bytes become available later.
    if (__atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED) && gcm_tls206.input_plan)
        gt6_vehicle_production210.signal(true);
    // Production-only provenance terminates before projection, tessellation
    // or quality policy. Never change the original scalar in this mode.
    if (__atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED) &&
        gt6_lod_0190_mode()==GT6_LOD_0190_OFF) return 0;
    const bool pass_main_ok = (normalize_pass_kind(j_entry.pass_kind) == GT6_PASS_MAIN);
    const bool unfocused_ok = (j_entry.focus_flag == 0) &&
                              (vs.focused_render_instance_id == 0 ||
                               vs.focused_render_instance_id != j_entry.render_instance_id);
    const bool not_replay = (j_entry.is_replay == 0) && (vs.is_replay == 0);
    const bool not_pit = (j_entry.is_pit == 0) && (vs.is_pit == 0);
    const bool not_zoom = (j_entry.zoom_or_transition == 0) && (vs.zoom_or_transition == 0);

    const bool live_unfocused = race_gen_ok && view_gen_ok && pass_main_ok &&
                                unfocused_ok && not_replay && not_pit && not_zoom;
    view->live_unfocused_view_verified = live_unfocused ? 1 : 0;

    // 5. Extract K (80B), M (48B), E (8B) and compute perspective/camera-space bounds.
    const uint32_t k_ea = read_be32(request->link + 0x04);
    const uint32_t m_ea = read_be32(request->link + 0x24);
    uint8_t k_buf[80]{};
    uint8_t m_buf[48]{};
    uint8_t e_buf[8]{};
    uint64_t k_dma_seq = 0;
    bool has_k = lookup_aux_cache(g_k_cache, k_ea, k_buf, &k_dma_seq);
    if (!has_k && j_entry.has_k_bytes && (j_entry.k_ea == 0 || j_entry.k_ea == k_ea)) {
        std::memcpy(k_buf, j_entry.k_bytes, 80);
        has_k = true;
    }
    const bool collecting = !g_hub191 || g_sampled_queued.load(std::memory_order_relaxed) < g_max_samples;
    const bool capture194 = __atomic_load_n(&gt6_eval_trace192, __ATOMIC_RELAXED) != 0;
    const bool candidate194 = capture194 && pair194 && aux192 && rec.ai_owner_verified &&
        rec.owner_id && rec.owner_gen && rec.render_instance_id && rec.submit_seq && rec.race_gen &&
        rec.view_gen && race_gen_ok && view_gen_ok && entry_rec.render_instance_id == rec.render_instance_id &&
        j_entry.role == OWNER_ROLE_AI && pending192.run == rec.run_id && pending192.m == m_ea &&
        pending192.e_seq && pending192.index == read_be16(request->link + 0x3A);
    bool has_m = collecting && lookup_aux_cache(g_m_cache, m_ea, m_buf, nullptr);
    if (candidate194) {
        // A later producer may have replaced the global matrix cache. Use
        // this GET's own data and still verify generation and live LS in take().
        std::memcpy(m_buf, pending192.matrix, sizeof m_buf);
        has_m = true;
    }
    if (collecting && !has_m && j_entry.has_m_bytes) {
        std::memcpy(m_buf, j_entry.m_bytes, 48);
        has_m = true;
    }
    uint32_t e_ea = 0;
    bool has_e = false;
    if (has_m) {
        const uint32_t e_base = read_be32(m_buf + 0x08);
        const uint16_t j_idx = read_be16(request->link + 0x3A);
        const uint64_t target = uint64_t(e_base) + 8ull * j_idx;
        if (e_base && target <= UINT32_MAX - 7u) {
            e_ea = uint32_t(target);
            has_e = aux192 ? pending192.take(rec.run_id, get_slot, e_ea, ctx->ls, m_buf, e_buf)
                           : lookup_aux_cache(g_e_cache, e_ea, e_buf, nullptr);
        }
    }
    if (capture194) {
        auto& v = evaluation192;
        v.edge = 0;
        if (candidate194 && has_e) {
            v.base = read_be32(m_buf + 8);
            v.index = pending192.index;
            v.edge = e_ea;
            v.matrix_dma = pending192.m_seq;
            v.edge_dma = pending192.e_seq;
            v.matrix_ls = pending192.m_lsa;
            v.edge_ls = pending192.e_lsa;
            std::memcpy(v.bytes, e_buf, sizeof e_buf);
            std::memcpy(v.matrix, m_buf, sizeof m_buf);
        }
        if (v.edge || !pair194 || generic194.load(std::memory_order_relaxed) < 8u) {
            v.link = rec;
            gt6_eval_ready194 = 1;
        }
    }
    if (collecting && !has_e && j_entry.has_e_bytes) {
        std::memcpy(e_buf, j_entry.e_bytes, 8);
        has_e = true;
    }

    float p00 = 0.0f, p11 = 0.0f, near_m = 0.0f;
    bool persp_ok = false;
    float focal_x_px = 0.0f, focal_y_px = 0.0f;
    float x_m = 0.0f, y_m = 0.0f, depth_m = std::numeric_limits<float>::quiet_NaN();
    float radius_m = j_entry.sphere_radius_m;
    bool has_sphere = radius_m > 0.0f && std::isfinite(radius_m) &&
                      std::isfinite(j_entry.sphere_x) && std::isfinite(j_entry.sphere_y) &&
                      std::isfinite(j_entry.sphere_z);

    double diam_px_d = std::numeric_limits<double>::quiet_NaN();
    double px_per_m = std::numeric_limits<double>::quiet_NaN();
    double z_lower_d = std::numeric_limits<double>::quiet_NaN();
    bool dist_size_ok = false;

    // Share only pure projection within one submission. Owner, focus,
    // geometry proof, edge continuity and error limits are checked per link.
    struct Projection191 {
        uint64_t run, submit;
        uint32_t race, view, camera, owner, generation, instance, world, control;
        float shape[6];
        uint8_t matrix[80];
        float x, y, depth, fx, fy, diameter;
        double pixels, lower;
        bool valid, perspective, sphere, eligible;
    };
    static thread_local Projection191 slots[16]{};
    auto& h = slots[(j_entry.owner_id ^ j_entry.render_instance_id) & 15u];
    const float shape[] = {j_entry.sphere_x, j_entry.sphere_y, j_entry.sphere_z,
                           radius_m, j_entry.viewport_w, j_entry.viewport_h};
    const bool use = g_hub191 && has_k && has_sphere && j_entry.submit_seq && owner_alive_same_gen;
    const uint32_t control = use ? (_mm_getcsr() & ~63u) : 0;
    const bool reuse = use && h.valid && h.run == rec.run_id && h.submit == j_entry.submit_seq &&
        h.race == j_entry.race_gen && h.view == j_entry.view_gen && h.camera == j_entry.view_id &&
        h.owner == j_entry.owner_id && h.generation == j_entry.owner_gen &&
        h.instance == j_entry.render_instance_id && h.world == j_entry.sphere_is_world_space &&
        h.control == control && !std::memcmp(h.shape, shape, sizeof(shape)) &&
        (projection192 ? same_projection192(h.matrix, k_buf, j_entry.sphere_is_world_space != 0)
                       : !std::memcmp(h.matrix, k_buf, sizeof(k_buf)));
    if (use && g_window_stats_enabled)
        g_window191[rec.spu_id & (kLinkShards - 1u)].project[reuse].fetch_add(1, std::memory_order_relaxed);
    if (reuse) {
        x_m = h.x; y_m = h.y; depth_m = h.depth;
        focal_x_px = h.fx; focal_y_px = h.fy; rec.diam_px = h.diameter;
        px_per_m = h.pixels; z_lower_d = h.lower;
        persp_ok = h.perspective; has_sphere = h.sphere; dist_size_ok = h.eligible;
    } else {
        if (has_k) {
            p00 = read_be_f32(k_buf + 0x40);
            p11 = read_be_f32(k_buf + 0x44);
            near_m = read_be_f32(k_buf + 0x48);
            persp_ok = std::isfinite(p00) && std::isfinite(p11) && std::isfinite(near_m) &&
                       p00 > 0.0f && p11 > 0.0f && near_m > 0.0f &&
                       std::isfinite(j_entry.viewport_w) && std::isfinite(j_entry.viewport_h) &&
                       j_entry.viewport_w > 0.0f && j_entry.viewport_h > 0.0f;
            if (persp_ok) {
                focal_x_px = std::fabs(p00) * j_entry.viewport_w * 0.5f;
                focal_y_px = std::fabs(p11) * j_entry.viewport_h * 0.5f;
                if (j_entry.sphere_is_world_space) {
                    const float sx = j_entry.sphere_x;
                    const float sy = j_entry.sphere_y;
                    const float sz = j_entry.sphere_z;
                    const float k0 = read_be_f32(k_buf + 0x00), k4 = read_be_f32(k_buf + 0x10),
                                k8 = read_be_f32(k_buf + 0x20), k12 = read_be_f32(k_buf + 0x30);
                    const float k1 = read_be_f32(k_buf + 0x04), k5 = read_be_f32(k_buf + 0x14),
                                k9 = read_be_f32(k_buf + 0x24), k13 = read_be_f32(k_buf + 0x34);
                    const float k3 = read_be_f32(k_buf + 0x0C), k7 = read_be_f32(k_buf + 0x1C),
                                k11 = read_be_f32(k_buf + 0x2C), k15 = read_be_f32(k_buf + 0x3C);
                    const float x_clip = sx * k0 + sy * k4 + sz * k8 + k12;
                    const float y_clip = sx * k1 + sy * k5 + sz * k9 + k13;
                    const float w_clip = sx * k3 + sy * k7 + sz * k11 + k15;
                    depth_m = w_clip;
                    x_m = x_clip / p00;
                    y_m = y_clip / p11;
                } else {
                    x_m = j_entry.sphere_x;
                    y_m = j_entry.sphere_y;
                    depth_m = j_entry.sphere_z;
                }
                has_sphere = has_sphere && std::isfinite(x_m) && std::isfinite(y_m) &&
                             std::isfinite(depth_m) && depth_m > radius_m;
            }
        }

        if (persp_ok && has_sphere) {
            z_lower_d = static_cast<double>(depth_m) - static_cast<double>(radius_m);
            const double radial = std::hypot(static_cast<double>(x_m), static_cast<double>(y_m)) +
                                  static_cast<double>(radius_m);
            const double f = std::fmax(static_cast<double>(focal_x_px),
                                       static_cast<double>(focal_y_px));
            if (z_lower_d > 0.0 && f > 0.0) {
                px_per_m = (f / z_lower_d) * std::hypot(1.0, radial / z_lower_d);
                diam_px_d = 2.0 * static_cast<double>(radius_m) * px_per_m;
                rec.diam_px = static_cast<float>(diam_px_d);
                dist_size_ok = std::isfinite(diam_px_d) && z_lower_d >= 80.0 &&
                               diam_px_d > 0.0 && diam_px_d <= 48.0;
            }
        }

        if (use) {
            h.run = rec.run_id; h.submit = j_entry.submit_seq;
            h.race = j_entry.race_gen; h.view = j_entry.view_gen; h.camera = j_entry.view_id;
            h.owner = j_entry.owner_id; h.generation = j_entry.owner_gen;
            h.instance = j_entry.render_instance_id; h.world = j_entry.sphere_is_world_space;
            h.control = control;
            std::memcpy(h.shape, shape, sizeof(shape));
            std::memcpy(h.matrix, k_buf, sizeof(k_buf));
            h.x = x_m; h.y = y_m; h.depth = depth_m;
            h.fx = focal_x_px; h.fy = focal_y_px; h.diameter = rec.diam_px;
            h.pixels = px_per_m; h.lower = z_lower_d;
            h.perspective = persp_ok; h.sphere = has_sphere; h.eligible = dist_size_ok;
            h.valid = true;
        }
    }

    view->perspective_verified = persp_ok ? 1 : 0;
    view->x_m = x_m;
    view->y_m = y_m;
    view->depth_m = depth_m;
    view->radius_m = radius_m;
    view->focal_x_px = focal_x_px;
    view->focal_y_px = focal_y_px;
    rec.depth_m = depth_m;
    rec.radius_m = radius_m;

    // 6. Optional verified geometry proof (NEVER fabricated!).
    int proof_edges = 0;
    float proof_err_m = std::numeric_limits<float>::quiet_NaN();
    const bool has_geom_proof = lookup_test_geom_proof(rec.j_ea, proof_edges, proof_err_m);
    const bool geom_proof_valid = has_geom_proof && (proof_edges == 1) &&
                                  std::isfinite(proof_err_m) && (proof_err_m >= 0.0f);
    if (geom_proof_valid) {
        view->unchanged_edges = 1;
        view->error_m = proof_err_m;
        if (std::isfinite(px_per_m))
            rec.error_px = static_cast<float>(static_cast<double>(proof_err_m) * px_per_m);
    } else {
        view->unchanged_edges = 0;
        view->error_m = std::numeric_limits<float>::quiet_NaN();
        rec.error_px = std::numeric_limits<float>::quiet_NaN();
    }

    // In owner_links funnel (aligned with analyze_0190.py), protected roles stop before dist_size_pass.
    const bool ai_and_live = (rec.ai_owner_verified == 1) && live_unfocused;
    rec.dist_size_pass = (ai_and_live && dist_size_ok) ? 1u : 0u;
    if (rec.dist_size_pass)
        g_dist_size_passed.fetch_add(1, std::memory_order_relaxed);

    // 7. Determine exact rejection reason (if any) & certification.
    uint8_t rej = REJ_NONE;
    if (live_role == OWNER_ROLE_PLAYER_HUMAN) {
        rej = REJ_PLAYER_PROTECTED;
    } else if (live_role == OWNER_ROLE_BSPEC_PLAYER) {
        rej = REJ_BSPEC_PROTECTED;
    } else if (!has_owner || !entry_rec.alive) {
        rej = has_owner ? REJ_STALE_OWNER_GEN : REJ_UNKNOWN_OWNER;
    } else if (entry_rec.owner_gen != j_entry.owner_gen) {
        rej = REJ_STALE_OWNER_GEN;
    } else if (live_role != OWNER_ROLE_AI) {
        rej = REJ_UNKNOWN_OWNER;
    } else if (!race_gen_ok) {
        rej = REJ_STALE_RACE_GEN;
    } else if (!view_gen_ok) {
        rej = REJ_STALE_VIEW_GEN;
    } else if (!pass_main_ok) {
        rej = REJ_NON_MAIN_PASS;
    } else if (!unfocused_ok) {
        rej = REJ_CAMERA_FOCUSED;
    } else if (!not_replay) {
        rej = REJ_REPLAY_MODE;
    } else if (!not_pit) {
        rej = REJ_PIT_MODE;
    } else if (!not_zoom) {
        rej = REJ_CAMERA_ZOOM_TRANSITION;
    } else if (!has_k) {
        rej = REJ_MISSING_CAMERA_K;
    } else if (!persp_ok) {
        rej = REJ_UNVERIFIED_PERSPECTIVE;
    } else if (!has_sphere) {
        rej = REJ_MISSING_SPHERE;
    } else if (z_lower_d < 80.0) {
        rej = REJ_DIST_LT_80M;
    } else if (!dist_size_ok) {
        rej = REJ_DIAM_GT_48PX;
    } else if (!geom_proof_valid) {
        rej = REJ_UNVERIFIED_GEOM_ERROR_OR_EDGES;
    } else {
        Gt6Lod0190Proof proj_check{};
        if (!gt6_lod_0190_project(view, &proj_check)) {
            rej = REJ_ERROR_GT_0_25PX;
        }
    }

    rec.reject_code = rej;
    const int mode = gt6_lod_0190_mode();
    if (rej == REJ_NONE) {
        rec.quality_certified = 1;
        g_quality_certified.fetch_add(1, std::memory_order_relaxed);
        if (mode == GT6_LOD_0190_APPLY) {
            rec.applied = 1;
            g_applied.fetch_add(1, std::memory_order_relaxed);
        }
    }

    record_last_status(rec, live_unfocused ? 1u : 0u);
    push_link_record(rec);

    if (collecting) {
        const bool same_model_multi = check_same_model_multi_owner(rec.modelset_id, rec.owner_id);
        OwnerSampleRecord samp{};
        samp.link = rec;
        samp.k_ea = k_ea;
        samp.m_ea = m_ea;
        samp.e_ea = e_ea;
        samp.x_m = x_m;
        samp.y_m = y_m;
        samp.focal_x_px = focal_x_px;
        samp.focal_y_px = focal_y_px;
        samp.viewport_w = j_entry.viewport_w;
        samp.viewport_h = j_entry.viewport_h;
        samp.render_scale_x = j_entry.render_scale_x;
        samp.render_scale_y = j_entry.render_scale_y;
        float s_val = 0.0f;
        std::memcpy(&s_val, &request->source_s_bits, sizeof(s_val));
        samp.source_s = s_val;
        samp.perspective_verified = persp_ok ? 1u : 0u;
        samp.has_j = 1;
        std::memcpy(samp.j_bytes, request->link, 96);
        if (has_m) {
            samp.has_m = 1;
            std::memcpy(samp.m_bytes, m_buf, 48);
        }
        if (has_k) {
            samp.has_k = 1;
            std::memcpy(samp.k_bytes, k_buf, 80);
        }
        if (has_e) {
            samp.has_e = 1;
            std::memcpy(samp.e_bytes, e_buf, 8);
        }
        maybe_queue_sample(samp, same_model_multi);
    }

    return (rej == REJ_NONE) ? 1 : 0;
}

/* -------------------- Cold-path file I/O helpers -------------------- */

void ensure_dir_recursive(const char* path)
{
    if (!path || !path[0])
        return;
    char tmp[512]{};
    std::snprintf(tmp, sizeof(tmp), "%s", path);
    for (char* p = tmp + 1; *p; ++p) {
        if (*p == '\\' || *p == '/') {
            const char saved = *p;
            *p = '\0';
            CreateDirectoryA(tmp, nullptr);
            *p = saved;
        }
    }
    CreateDirectoryA(tmp, nullptr);
}

void ensure_output_dirs()
{
    if (g_dirs_created || !g_out_dir[0])
        return;
    ensure_dir_recursive(g_out_dir);
    char samples_dir[560]{};
    std::snprintf(samples_dir, sizeof(samples_dir), "%s\\owner_samples", g_out_dir);
    ensure_dir_recursive(samples_dir);
    g_dirs_created = true;
}

void open_links_file_if_needed()
{
    if (g_links_fp || !g_out_dir[0])
        return;
    ensure_output_dirs();
    char path[560]{};
    std::snprintf(path, sizeof(path), "%s\\owner_links.jsonl", g_out_dir);
    g_links_fp = std::fopen(path, "wb");
}

void write_opt_float(FILE* fp, float v)
{
    if (std::isfinite(v))
        std::fprintf(fp, "%.6g", static_cast<double>(v));
    else
        std::fputs("null", fp);
}

void write_hex_bytes(FILE* fp, const uint8_t* buf, size_t len)
{
    std::fputc('"', fp);
    for (size_t i = 0; i < len; ++i)
        std::fprintf(fp, "%02X", static_cast<unsigned>(buf[i]));
    std::fputc('"', fp);
}

void write_link_jsonl_line(FILE* fp, const OwnerLinkRecord& r)
{
    std::fprintf(fp,
        "{\"run_id\":%llu,\"race_gen\":%u,\"view_gen\":%u,\"submit_seq\":%llu,"
        "\"producer\":\"%s\",\"owner_id\":%u,\"owner_gen\":%u,\"role\":\"%s\","
        "\"render_instance_id\":%u,\"modelset_id\":%u,\"part_id\":%u,\"patch_group_id\":%u,"
        "\"view_id\":%u,\"pass_kind\":\"%s\",\"j_ea\":\"0x%08X\",\"j_gen\":%llu,"
        "\"dma_seq\":%llu,\"ls_slot\":%u,\"guest_frame\":%u,\"present\":%u,"
        "\"qpc\":%llu,\"job_seq\":%llu,\"spu_id\":%u,\"image_id\":%u,\"overlay\":%u,"
        "\"ctx_pc\":\"0x%X\",\"matched\":%s,\"owner_verified\":%s,\"dist_size_pass\":%s,"
        "\"quality_certified\":%s,\"applied\":%s,\"reject_reason\":\"%s\",",
        static_cast<unsigned long long>(r.run_id),
        r.race_gen, r.view_gen,
        static_cast<unsigned long long>(r.submit_seq),
        producer_str(r.producer),
        r.owner_id, r.owner_gen,
        role_str(r.role),
        r.render_instance_id, r.modelset_id, r.part_id, r.patch_group_id,
        r.view_id, pass_str(r.pass_kind),
        r.j_ea, static_cast<unsigned long long>(r.j_gen),
        static_cast<unsigned long long>(r.dma_seq),
        r.ls_slot, r.guest_frame, r.present,
        static_cast<unsigned long long>(r.qpc),
        static_cast<unsigned long long>(r.job_seq),
        r.spu_id, r.image_id, r.overlay, r.ctx_pc,
        r.matched ? "true" : "false",
        r.owner_verified ? "true" : "false",
        r.dist_size_pass ? "true" : "false",
        r.quality_certified ? "true" : "false",
        r.applied ? "true" : "false",
        reject_reason_str(r.reject_code));
    const auto& route = r.route201;
    if (route.write_dma && r.matched && r.owner_verified) {
        std::fprintf(fp, "\"route201\":{\"request\":%llu,\"write\":%llu,\"get\":%llu,"
            "\"write_dma\":%llu,\"write_pc\":\"0x%X\",\"get_pc\":\"0x%X\","
            "\"writer\":%u,\"image\":%u,\"overlay\":%u},",
            static_cast<unsigned long long>(route.request),
            static_cast<unsigned long long>(route.write),
            static_cast<unsigned long long>(route.get),
            static_cast<unsigned long long>(route.write_dma), route.write_pc, route.get_pc,
            route.writer, route.image, route.overlay);
    }
    std::fputs("\"depth_m\":", fp);
    write_opt_float(fp, r.depth_m);
    std::fputs(",\"radius_m\":", fp);
    write_opt_float(fp, r.radius_m);
    std::fputs(",\"diam_px\":", fp);
    write_opt_float(fp, r.diam_px);
    std::fputs(",\"error_px\":", fp);
    write_opt_float(fp, r.error_px);
    std::fprintf(fp, ",\"source_s_hex\":\"0x%08X\",\"r16_match\":%s}\n",
                 r.source_s_bits, r.r16_match ? "true" : "false");
}

void write_sample_file(const OwnerSampleRecord& s)
{
    if (!g_out_dir[0])
        return;
    const uint64_t idx = g_sampled_written.load(std::memory_order_relaxed);
    if (idx >= g_max_samples || idx >= kMaxSampleIndex)
        return;
    ensure_output_dirs();

    char sid[24]{};
    char fname[40]{};
    char full_path[580]{};
    std::snprintf(sid, sizeof(sid), "sample_%04llu", static_cast<unsigned long long>(idx));
    std::snprintf(fname, sizeof(fname), "sample_%04llu.json", static_cast<unsigned long long>(idx));
    std::snprintf(full_path, sizeof(full_path), "%s\\owner_samples\\%s", g_out_dir, fname);

    FILE* fp = std::fopen(full_path, "wb");
    if (!fp)
        return;

    const auto& r = s.link;
    const bool is_protected = (r.role == OWNER_ROLE_PLAYER_HUMAN || r.role == OWNER_ROLE_BSPEC_PLAYER);
    const bool replayable = (s.has_replay != 0 && s.replay.num_control_points >= 3);

    std::fprintf(fp, "{\n");
    std::fprintf(fp, "  \"sample_id\": \"%s\",\n", sid);
    std::fprintf(fp, "  \"category\": \"%s\",\n", s.category);
    std::fprintf(fp, "  \"producer\": \"%s\",\n", producer_str(r.producer));
    std::fprintf(fp, "  \"role\": \"%s\",\n", role_str(r.role));
    std::fprintf(fp, "  \"protected\": %s,\n", is_protected ? "true" : "false");
    std::fprintf(fp, "  \"replayable\": %s,\n", replayable ? "true" : "false");
    std::fprintf(fp, "  \"run_id\": %llu,\n", static_cast<unsigned long long>(r.run_id));
    std::fprintf(fp, "  \"race_gen\": %u,\n", r.race_gen);
    std::fprintf(fp, "  \"view_gen\": %u,\n", r.view_gen);
    std::fprintf(fp, "  \"submit_seq\": %llu,\n", static_cast<unsigned long long>(r.submit_seq));
    std::fprintf(fp, "  \"owner_id\": %u,\n", r.owner_id);
    std::fprintf(fp, "  \"owner_gen\": %u,\n", r.owner_gen);
    std::fprintf(fp, "  \"render_instance_id\": %u,\n", r.render_instance_id);
    std::fprintf(fp, "  \"modelset_id\": %u,\n", r.modelset_id);
    std::fprintf(fp, "  \"part_id\": %u,\n", r.part_id);
    std::fprintf(fp, "  \"boundary_id\": %u,\n", r.patch_group_id);
    std::fprintf(fp, "  \"j_ea\": \"0x%08X\",\n", r.j_ea);
    std::fprintf(fp, "  \"j_gen\": %llu,\n", static_cast<unsigned long long>(r.j_gen));
    std::fprintf(fp, "  \"m_ea\": \"0x%08X\",\n", s.m_ea);
    std::fprintf(fp, "  \"k_ea\": \"0x%08X\",\n", s.k_ea);
    std::fprintf(fp, "  \"e_ea\": \"0x%08X\",\n", s.e_ea);
    std::fprintf(fp, "  \"dma_seq\": %llu,\n", static_cast<unsigned long long>(r.dma_seq));
    std::fprintf(fp, "  \"source_s_hex\": \"0x%08X\",\n", r.source_s_bits);
    std::fputs("  \"source_s\": ", fp);
    write_opt_float(fp, (std::isfinite(s.source_s) && s.source_s > 0.0f) ? s.source_s
                                                                         : std::numeric_limits<float>::quiet_NaN());
    std::fputs(",\n", fp);

    std::fputs("  \"j_bytes_hex\": ", fp);
    if (s.has_j) write_hex_bytes(fp, s.j_bytes, 96); else std::fputs("null", fp);
    std::fputs(",\n  \"m_bytes_hex\": ", fp);
    if (s.has_m) write_hex_bytes(fp, s.m_bytes, 48); else std::fputs("null", fp);
    std::fputs(",\n  \"k_bytes_hex\": ", fp);
    if (s.has_k) write_hex_bytes(fp, s.k_bytes, 80); else std::fputs("null", fp);
    std::fputs(",\n  \"e_bytes_hex\": ", fp);
    if (s.has_e) write_hex_bytes(fp, s.e_bytes, 8); else std::fputs("null", fp);
    std::fputs(",\n", fp);

    std::fputs("  \"view\": {\n", fp);
    std::fprintf(fp, "    \"perspective_verified\": %s,\n", s.perspective_verified ? "true" : "false");
    std::fputs("    \"x_m\": ", fp); write_opt_float(fp, s.x_m); std::fputs(",\n", fp);
    std::fputs("    \"y_m\": ", fp); write_opt_float(fp, s.y_m); std::fputs(",\n", fp);
    std::fputs("    \"depth_m\": ", fp); write_opt_float(fp, r.depth_m); std::fputs(",\n", fp);
    std::fputs("    \"radius_m\": ", fp); write_opt_float(fp, r.radius_m); std::fputs(",\n", fp);
    std::fputs("    \"focal_x_px\": ", fp); write_opt_float(fp, s.focal_x_px); std::fputs(",\n", fp);
    std::fputs("    \"focal_y_px\": ", fp); write_opt_float(fp, s.focal_y_px); std::fputs(",\n", fp);
    std::fputs("    \"viewport_w\": ", fp); write_opt_float(fp, s.viewport_w); std::fputs(",\n", fp);
    std::fputs("    \"viewport_h\": ", fp); write_opt_float(fp, s.viewport_h); std::fputs(",\n", fp);
    std::fputs("    \"render_scale_x\": ", fp); write_opt_float(fp, s.render_scale_x); std::fputs(",\n", fp);
    std::fputs("    \"render_scale_y\": ", fp); write_opt_float(fp, s.render_scale_y); std::fputs("\n", fp);
    std::fputs("  }", fp);

    if (replayable) {
        std::fputs(",\n  \"control_points\": [", fp);
        for (uint32_t i = 0; i < s.replay.num_control_points; ++i) {
            if (i > 0) std::fputs(",", fp);
            std::fprintf(fp, "[%.6g,%.6g,%.6g]",
                         static_cast<double>(s.replay.control_points_xyz[i * 3 + 0]),
                         static_cast<double>(s.replay.control_points_xyz[i * 3 + 1]),
                         static_cast<double>(s.replay.control_points_xyz[i * 3 + 2]));
        }
        std::fputs("],\n", fp);
        std::fprintf(fp, "  \"topology\": {\"patch_type\": \"%s\", \"original_bin\": %d, \"output_capacity\": %u},\n",
                     s.replay.patch_type[0] ? s.replay.patch_type : "unknown",
                     s.replay.original_bin, s.replay.output_capacity);
        std::fprintf(fp, "  \"shared_edges\": [{\"edge_id\": 0, \"unchanged_edges\": %s, "
                         "\"shared_subdiv_consistent\": %s, \"subdiv_full\": %d, \"subdiv_scaled\": %d}]",
                     s.replay.unchanged_edges ? "true" : "false",
                     s.replay.shared_subdiv_consistent ? "true" : "false",
                     s.replay.subdiv_full, s.replay.subdiv_scaled);
        if (s.replay.raw_patch_size > 0) {
            std::fputs(",\n  \"obb_or_patch_bytes_hex\": ", fp);
            write_hex_bytes(fp, s.replay.raw_patch_bytes, s.replay.raw_patch_size);
        }
    }

    std::fputs("\n}\n", fp);
    std::fclose(fp);

    auto& ie = g_sample_index[g_sample_index_count++];
    std::snprintf(ie.sample_id, sizeof(ie.sample_id), "%s", sid);
    std::snprintf(ie.file, sizeof(ie.file), "%s", fname);
    std::snprintf(ie.category, sizeof(ie.category), "%s", s.category);
    std::snprintf(ie.producer, sizeof(ie.producer), "%s", producer_str(r.producer));
    std::snprintf(ie.role, sizeof(ie.role), "%s", role_str(r.role));
    ie.replayable = replayable ? 1u : 0u;
    g_sampled_written.fetch_add(1, std::memory_order_relaxed);
}

void write_samples_index_and_stats()
{
    if (!g_out_dir[0])
        return;
    ensure_output_dirs();

    char idx_path[580]{};
    std::snprintf(idx_path, sizeof(idx_path), "%s\\owner_samples\\samples_index.json", g_out_dir);
    FILE* sfp = std::fopen(idx_path, "wb");
    if (sfp) {
        std::fputs("{\n  \"samples\": [\n", sfp);
        for (uint32_t i = 0; i < g_sample_index_count; ++i) {
            const auto& e = g_sample_index[i];
            std::fprintf(sfp,
                "    {\"sample_id\":\"%s\",\"file\":\"%s\",\"category\":\"%s\","
                "\"producer\":\"%s\",\"role\":\"%s\",\"replayable\":%s}%s\n",
                e.sample_id, e.file, e.category, e.producer, e.role,
                e.replayable ? "true" : "false",
                (i + 1u < g_sample_index_count) ? "," : "");
        }
        std::fputs("  ]\n}\n", sfp);
        std::fclose(sfp);
    }

    char st_path[580]{};
    std::snprintf(st_path, sizeof(st_path), "%s\\owner_stats.json", g_out_dir);
    FILE* stfp = std::fopen(st_path, "wb");
    if (stfp) {
        uint64_t thinned = 0;
        for (auto& w : g_window191) thinned += w.total_skipped.load(std::memory_order_relaxed);
        std::fprintf(stfp,
            "{\n"
            "  \"run_id\": %llu,\n"
            "  \"mode\": %d,\n"
            "  \"qpc_hz\": %llu,\n"
            "  \"attempted\": %llu,\n"
            "  \"recorded\": %llu,\n"
            "  \"thinned\": %llu,\n"
            "  \"link_stride\": %u,\n"
            "  \"dropped\": %llu,\n"
            "  \"overflow\": %llu,\n"
            "  \"unmatched\": %llu,\n"
            "  \"ambiguous\": %llu,\n"
            "  \"invalid\": %llu,\n"
            "  \"sampled\": %llu,\n"
            "  \"matched\": %llu,\n"
            "  \"owner_verified\": %llu,\n"
            "  \"ai_owner_verified\": %llu,\n"
            "  \"dist_size_passed\": %llu,\n"
            "  \"quality_certified\": %llu,\n"
            "  \"applied\": %llu,\n"
            "  \"pre_provider_rejected\": %llu\n"
            "}\n",
            static_cast<unsigned long long>(g_run_id.load(std::memory_order_relaxed)),
            gt6_lod_0190_mode(),
            static_cast<unsigned long long>(g_qpc_hz.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_attempted.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_recorded.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(thinned), g_link_stride191,
            static_cast<unsigned long long>(g_dropped.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_overflow.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_unmatched.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_ambiguous.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_invalid.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_sampled_written.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_matched.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_owner_verified.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_ai_owner_verified.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_dist_size_passed.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_quality_certified.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_applied.load(std::memory_order_relaxed)),
            static_cast<unsigned long long>(g_pre_provider_rejected.load(std::memory_order_relaxed)));
        std::fclose(stfp);
    }
}

void drain_rings_to_disk()
{
    if (g_out_dir[0])
        open_links_file_if_needed();

    OwnerLinkRecord rec{};
    for (uint32_t s = 0; s < kLinkShards; ++s) {
        while (g_link_rings[s].pop(rec)) {
            const uint64_t cur_rec = g_recorded.load(std::memory_order_relaxed);
            if (cur_rec < g_max_links) {
                if (g_links_fp)
                    write_link_jsonl_line(g_links_fp, rec);
                g_recorded.fetch_add(1, std::memory_order_relaxed);
            } else {
                g_dropped.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    if (g_links_fp)
        std::fflush(g_links_fp);

    OwnerSampleRecord samp{};
    Eval192 raw{};
    while (eval_ring192.pop(raw)) {
        const auto& l = raw.link;
        // Single bounded line on the existing consumer thread; no file I/O in the SPU hook.
        char hex[1921];
        static constexpr char digits[] = "0123456789abcdef";
        for (size_t i = 0; i < sizeof raw.result; ++i) {
            hex[2*i] = digits[raw.result[i] >> 4];
            hex[2*i+1] = digits[raw.result[i] & 15];
        }
        hex[1920] = 0;
        std::fprintf(stderr, "[r26-192] run=%llu submit=%llu j=%08x gen=%llu dma=%llu "
            "spu=%u owner=%u owner_gen=%u instance=%u part=%u patch=%u present=%u "
            "view=%u pass=%u lsa=%05x n=%u r100=%u r31=%08x,%08x,%08x,%08x r26_hex=%s\n",
            (unsigned long long)l.run_id, (unsigned long long)l.submit_seq, l.j_ea,
            (unsigned long long)l.j_gen, (unsigned long long)l.dma_seq,
            l.spu_id, l.owner_id, l.owner_gen, l.render_instance_id, l.part_id, l.patch_group_id,
            l.present, l.view_id, l.pass_kind, raw.start, raw.n, raw.group, raw.selector[0],
            raw.selector[1], raw.selector[2], raw.selector[3], hex);
        if (raw.edge) {
            char ehex[17]{};
            for (unsigned i = 0; i < sizeof raw.bytes; ++i) {
                ehex[2*i] = digits[raw.bytes[i] >> 4];
                ehex[2*i+1] = digits[raw.bytes[i] & 15];
            }
            std::fprintf(stderr, "[tess194] run=%llu submit=%llu j=%08x gen=%llu dma=%llu "
                "spu=%u owner=%u owner_gen=%u instance=%u part=%u patch=%u present=%u "
                "view=%u pass=%u lsa=%05x n=%u r100=%u race_gen=%u view_gen=%u "
                "s=%08x m_dma=%llu e_dma=%llu base=%08x idx=%u ea=%08x e_hex=%s\n",
                (unsigned long long)l.run_id, (unsigned long long)l.submit_seq, l.j_ea,
                (unsigned long long)l.j_gen, (unsigned long long)l.dma_seq,
                l.spu_id, l.owner_id, l.owner_gen, l.render_instance_id, l.part_id, l.patch_group_id,
                l.present, l.view_id, l.pass_kind, raw.start, raw.n, raw.group, l.race_gen, l.view_gen,
                l.source_s_bits, (unsigned long long)raw.matrix_dma, (unsigned long long)raw.edge_dma,
                raw.base, raw.index, raw.edge, ehex);
        }
    }
    while (g_sample_ring.pop(samp)) {
        write_sample_file(samp);
    }
}

void clear_all_state(const char* out_dir, uint32_t max_links,
                     uint32_t max_samples, uint32_t sample_stride)
{
    if (g_links_fp) {
        std::fclose(g_links_fp);
        g_links_fp = nullptr;
    }
    g_dirs_created = false;
    g_sample_index_count = 0;
    std::memset(g_sample_index, 0, sizeof(g_sample_index));

    if (out_dir && out_dir[0])
        std::snprintf(g_out_dir, sizeof(g_out_dir), "%s", out_dir);
    else
        g_out_dir[0] = '\0';

    g_max_links = max_links ? max_links : kDefaultMaxLinks;
    g_max_samples = max_samples ? max_samples : kDefaultMaxSamples;
    g_sample_stride = sample_stride ? sample_stride : kDefaultSampleStride;
    g_effective_ring_cap = (g_max_links < kLinkRingCap)
                               ? std::max(16u, g_max_links)
                               : kLinkRingCap;

    std::memset(g_entries.slots, 0, sizeof(g_entries.slots));
    g_entries.seq.store(0, std::memory_order_relaxed);
    g_entries.next_owner_id = 1;

    g_view_state.seq.store(0, std::memory_order_relaxed);
    g_view_state.race_gen = 0;
    g_view_state.view_gen = 0;
    g_view_state.focused_render_instance_id = 0;
    g_view_state.is_replay = 0;
    g_view_state.is_pit = 0;
    g_view_state.zoom_or_transition = 0;

    for (auto& set : g_model_packets) {
        set.seq.store(0, std::memory_order_relaxed);
        std::memset(set.ways, 0, sizeof(set.ways));
    }
    g_model_packets_written.store(0u, std::memory_order_relaxed);
    char scope[4]{};
    g_scope191 = GetEnvironmentVariableA("GT6_SPU_SCOPE_0191", scope, sizeof(scope)) != 1 ||
                 scope[0] != '0';
    for (auto& clk : g_clock191) clk.start.store(0, std::memory_order_relaxed);
    for (auto& j : g_spu_jobs) {
        j.seq.store(0, std::memory_order_relaxed);
        j.valid = 0;
        j.matched_submit = 0;
        j.job_seq = 0;
    }
    for (auto& set : g_j_table) {
        set.seq.store(0, std::memory_order_relaxed);
        std::memset(set.ways, 0, sizeof(set.ways));
    }
    for (auto& k : g_k_cache) { k.seq.store(0, std::memory_order_relaxed); k.valid = 0; }
    for (auto& m : g_m_cache) { m.seq.store(0, std::memory_order_relaxed); m.valid = 0; }
    for (auto& e : g_e_cache) { e.seq.store(0, std::memory_order_relaxed); e.valid = 0; }
    for (auto& ls : g_spu_ls) {
        ls.seq.store(0, std::memory_order_relaxed);
        for (auto& p : ls.active_j_pages) p.store(0, std::memory_order_relaxed);
        std::memset(ls.slots, 0, sizeof(ls.slots));
    }
    g_test_proof_seq.store(0, std::memory_order_relaxed);
    std::memset(g_test_proofs, 0, sizeof(g_test_proofs));
    g_replay_seq.store(0, std::memory_order_relaxed);
    std::memset(g_sample_replays, 0, sizeof(g_sample_replays));
    g_seen_model_seq.store(0, std::memory_order_relaxed);
    std::memset(g_seen_models, 0, sizeof(g_seen_models));

    for (auto& r : g_link_rings)
        r.reset();
    g_sample_ring.reset();
    eval_ring192.reset();
    eval_count192.store(0, std::memory_order_relaxed);
    char capture192[4]{};
    pair194 = GetEnvironmentVariableA("GT6_TESS_PAIR_0194", capture192, sizeof capture192) == 1 &&
        capture192[0] == '1';
    generic194 = probes194 = paired194 = 0;
    gt6_eval_ready194 = 0;
    __atomic_store_n(&gt6_eval_trace192, GetEnvironmentVariableA("GT6_R26_TRACE_0192",
        capture192, sizeof capture192) == 1 && capture192[0] == '1', __ATOMIC_RELEASE);
    t_submit = SubmitSnapshot{};
    if (collect_origin199()) {
        gcm_tls199 = {};
        gcm_job200 = {}; gcm_tls206 = {}; gcm_tls208 = {};
        last_origin_dma199 = last_job_dma200 = 0;
    }
    t_depth194 = 0;
    auto& submit194 = gt6_submit_stats194;
    submit194.primary = submit194.alternate = submit194.direct = 0;
    submit194.id_only = submit194.rejected = 0;

    g_qpc_hz.store(host_qpc_hz(), std::memory_order_relaxed);
    const uint64_t new_rid = (host_qpc_now() ^ (static_cast<uint64_t>(GetCurrentProcessId()) << 32)) | 1ull;
    g_run_id.store(new_rid, std::memory_order_relaxed);
    g_next_submit_seq.store(1, std::memory_order_relaxed);
    g_next_job_seq.store(1, std::memory_order_relaxed);
    g_next_dma_seq.store(1, std::memory_order_relaxed);
    g_next_j_gen.store(1, std::memory_order_relaxed);
    g_next_write_seq.store(1, std::memory_order_relaxed);
    g_next_get_gen.store(1, std::memory_order_relaxed);

    g_attempted.store(0, std::memory_order_relaxed);
    g_link_stride191 = 1;
    for (auto& w : g_window191) {
        w.ordinal.store(0, std::memory_order_relaxed);
        w.total_skipped.store(0, std::memory_order_relaxed);
    }
    char hub_switch[8]{};
    route201_enabled = GetEnvironmentVariableA("GT6_OWNER_CHAIN_0201", hub_switch, sizeof(hub_switch)) == 1 &&
                       hub_switch[0] == '1';
    aux192 = GetEnvironmentVariableA("GT6_OWNER_E_0192", hub_switch, sizeof(hub_switch)) != 1 ||
             hub_switch[0] != '0';
    projection192 = GetEnvironmentVariableA("GT6_HUB_PROJECTION_0192", hub_switch, sizeof(hub_switch)) != 1 ||
                    hub_switch[0] != '0';
    g_hub191 = GetEnvironmentVariableA("GT6_VEHICLE_HUB_0191", hub_switch, sizeof(hub_switch)) != 1 ||
               hub_switch[0] != '0';
    Gt6Owner191WindowStats discarded{};
    gt6_owner191_take_window_stats(&discarded);
    char window_switch[2]{};
    g_window_stats_enabled =
        GetEnvironmentVariableA("GT6_OWNER_WINDOW_0191", window_switch, sizeof(window_switch)) != 1 ||
        window_switch[0] != '0';
    g_recorded.store(0, std::memory_order_relaxed);
    g_dropped.store(0, std::memory_order_relaxed);
    g_overflow.store(0, std::memory_order_relaxed);
    g_unmatched.store(0, std::memory_order_relaxed);
    g_ambiguous.store(0, std::memory_order_relaxed);
    g_invalid.store(0, std::memory_order_relaxed);
    g_sampled_queued.store(0, std::memory_order_relaxed);
    g_sampled_written.store(0, std::memory_order_relaxed);
    g_matched.store(0, std::memory_order_relaxed);
    g_owner_verified.store(0, std::memory_order_relaxed);
    g_ai_owner_verified.store(0, std::memory_order_relaxed);
    g_dist_size_passed.store(0, std::memory_order_relaxed);
    g_quality_certified.store(0, std::memory_order_relaxed);
    g_applied.store(0, std::memory_order_relaxed);
    g_pre_provider_rejected.store(0, std::memory_order_relaxed);
    for (auto& c : g_pre_reject_reasons) c.store(0, std::memory_order_relaxed);
    g_ppu_direct_links.store(0, std::memory_order_relaxed);
    g_spu_img236_links.store(0, std::memory_order_relaxed);
    g_sample_cat_mask.store(0, std::memory_order_relaxed);

    g_last_seq.store(0, std::memory_order_relaxed);
    g_last_role = OWNER_ROLE_UNKNOWN;
    g_last_owner_id = 0;
    g_last_owner_gen = 0;
    g_last_matched = 0;
    g_last_ai_owner_verified = 0;
    g_last_live_unfocused = 0;
    g_last_dist_size_pass = 0;
    g_last_quality_certified = 0;
    g_last_applied = 0;
    g_last_reject_code = REJ_NONE;

    gt6_lod_0190_set_provider(provide_lod_0190);
    const int graph210=gt6_vehicle_graph210_enabled() ? 1 : 0;
    if (graph210) gt6_vehicle_production210.reset();
    __atomic_store_n(&gt6_graph_active210,graph210,__ATOMIC_RELEASE);
    gt6_lod_0190_set_graph210(graph210);
    gt6_lod_0190_set_pre_reject_sink(gt6_owner190_note_pre_provider_reject);
    spu_dma_set_get_hook(gt6_owner190_note_spu_get);
    spu_dma_set_put_obs_hook(gt6_owner190_note_spu_put);
    g_provider_registered = true;
    g_initialized = true;
}

std::atomic<int> g_owner190_active{0};
std::atomic<uint32_t> g_owner190_race_gen{1};
std::atomic<uint32_t> g_owner190_view_gen{1};
std::atomic<gt6_owner190_job_put_sink_fn> g_job_put_sink{nullptr};
/* Lock-free 64KB committed-page bitmap (8KB total for full 4GB guest space).
 * Eliminates VirtualQuery kernel VAD-lock contention against RSX GetWriteWatch. */
std::atomic<uint64_t> g_owner190_vm_p64_bits[1024]{};
std::atomic<const uint8_t*> g_owner190_vm_base_cached{nullptr};

void clear_vm_p64_bitmap(bool mmapper_only)
{
    if (mmapper_only) {
        /* 0x40000000..0x4FFFFFFF = 64KB pages 16384..20479 = words 256..319 */
        for (uint32_t w = 256u; w < 320u; ++w)
            g_owner190_vm_p64_bits[w].store(0ull, std::memory_order_relaxed);
    } else {
        for (auto& w : g_owner190_vm_p64_bits)
            w.store(0ull, std::memory_order_relaxed);
    }
}

extern "C" uint64_t gt6_owner190_qpc_now_host(void) { return host_qpc_now(); }
extern "C" uint32_t gt6_owner190_current_race_gen(void) { return g_owner190_race_gen.load(std::memory_order_relaxed); }
extern "C" uint32_t gt6_owner190_bump_race_gen(void)
{
    clear_vm_p64_bitmap(true);
    return g_owner190_race_gen.fetch_add(1, std::memory_order_acq_rel) + 1u;
}
extern "C" uint32_t gt6_owner190_current_view_gen(void) { return g_owner190_view_gen.load(std::memory_order_relaxed); }
extern "C" uint32_t gt6_owner190_bump_view_gen(void) { return g_owner190_view_gen.fetch_add(1, std::memory_order_acq_rel) + 1u; }
extern "C" int gt6_owner190_vm_readable(const uint8_t* base, uint32_t ea, uint32_t len)
{
    if (!base || ea < 0x10000u || len == 0u || (uint64_t)ea + len > 0xF0000000ull)
        return 0;
    const uint8_t* prev_base = g_owner190_vm_base_cached.load(std::memory_order_relaxed);
    if (__builtin_expect(prev_base != base, 0)) {
        clear_vm_p64_bitmap(false);
        g_owner190_vm_base_cached.store(base, std::memory_order_release);
    }
    const uint32_t first_p64 = ea >> 16;
    const uint32_t last_p64 = (uint32_t)(((uint64_t)ea + len - 1ull) >> 16);
    for (uint32_t p64 = first_p64; p64 <= last_p64; ++p64) {
        const uint64_t mask = 1ull << (p64 & 63u);
        if (__builtin_expect((g_owner190_vm_p64_bits[p64 >> 6].load(std::memory_order_relaxed) & mask) != 0ull, 1))
            continue;
        MEMORY_BASIC_INFORMATION mbi{};
        const uintptr_t query_addr = reinterpret_cast<uintptr_t>(base) + (static_cast<uintptr_t>(p64) << 16);
        if (!VirtualQuery(reinterpret_cast<LPCVOID>(query_addr), &mbi, sizeof(mbi)) ||
            mbi.State != MEM_COMMIT ||
            (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
            return 0;
        }
        /* Mark all fully-covered committed 64KB pages in this VAD region so steady-state needs 0 syscalls. */
        const uintptr_t reg_beg = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t reg_end = reg_beg + mbi.RegionSize;
        const uintptr_t base_addr = reinterpret_cast<uintptr_t>(base);
        if (reg_beg >= base_addr && reg_end >= query_addr + 0x10000u) {
            const uint32_t mark_lo = p64;
            const uintptr_t rel_end = reg_end - base_addr;
            uint32_t mark_hi = static_cast<uint32_t>(rel_end >> 16);
            if (mark_hi > 0xF000u) mark_hi = 0xF000u;
            /* Cap per-query span to avoid marking across mmapper window boundary. */
            if (mark_lo < 0x4000u && mark_hi > 0x4000u) mark_hi = 0x4000u;
            if (mark_lo >= 0x4000u && mark_lo < 0x5000u && mark_hi > 0x5000u) mark_hi = 0x5000u;
            for (uint32_t q = mark_lo; q < mark_hi; ++q)
                g_owner190_vm_p64_bits[q >> 6].fetch_or(1ull << (q & 63u), std::memory_order_relaxed);
        } else {
            /* Sub-64KB committed region: verify exact requested byte span within [ea, ea+len). */
            const uintptr_t req_beg = base_addr + ea;
            const uintptr_t req_end = req_beg + len;
            if (req_beg < reg_beg || req_end > reg_end)
                return 0;
        }
    }
    return 1;
}

uint32_t read_env_u32(const char* name, uint32_t fallback)
{
    char buf[64]{};
    const DWORD n = GetEnvironmentVariableA(name, buf, sizeof(buf));
    if (n == 0 || n >= sizeof(buf))
        return fallback;
    char* end = nullptr;
    const unsigned long v = std::strtoul(buf, &end, 10);
    return (end && *end == '\0' && v > 0) ? static_cast<uint32_t>(v) : fallback;
}

} // namespace

void gt6_request206::begin_packet(const void* ctx,uint32_t list,uint32_t header)
{
    auto& q=packet206;
    q.ctx=nullptr;
    if (!collect_origin199() || !ctx || !list || header<0x10000u ||
        header>UINT32_MAX-143u || (header&15u)) return;
    q.run=g_run_id.load(std::memory_order_relaxed);
    if (!q.run) return;
    q.ctx=ctx;
    q.list=list;
    q.header=header;
    q.expected=header+48u;
    q.count=0;
}

void gt6_request206::link_packet(const void* ctx,uint32_t list,uint32_t previous,uint32_t next)
{
    auto& q=packet206;
    if (!ctx || ctx!=q.ctx || list!=q.list || q.expected || !q.count || q.count>=256u ||
        previous!=q.nodes[q.count-1u].ea || next<0x10000u || next>UINT32_MAX-95u || (next&15u) ||
        (uint64_t(next)<uint64_t(q.header)+48u && uint64_t(q.header)<uint64_t(next)+96u)) {
        q.ctx=nullptr;
        return;
    }
    for (uint32_t i=0;i<q.count;++i) {
        const auto ea=q.nodes[i].ea;
        if (uint64_t(next)<uint64_t(ea)+96u && uint64_t(ea)<uint64_t(next)+96u) {
            q.ctx=nullptr;
            return;
        }
    }
    q.expected=next;
}

void gt6_request206::send_packet(const void* ctx,uint32_t list,uint32_t header,uint64_t issued)
{
    auto& q=packet206;
    const bool valid=ctx && ctx==q.ctx && list==q.list && header==q.header && !q.expected &&
        q.count && issued && q.run==g_run_id.load(std::memory_order_relaxed);
    q.ctx=nullptr;
    if (!valid || !collect_origin199()) return;
    // This is entry to the queue wrapper, not CAS completion. The stamp
    // belongs only to an individually witnessed, unchanged J generation.
    for (uint32_t i=0;i<q.count;++i) {
        const auto node=q.nodes[i];
        JSet& set=g_j_table[hash_ea(node.ea)&(kJSets-1u)];
        uint32_t acq=0;
        seqlock_acquire(set.seq,acq);
        for (auto& j:set.ways) {
            if (!j.valid || j.j_ea!=node.ea || j.j_gen!=node.gen || j.issue206 ||
                j.ambiguous || !j.has_j_bytes || j.next_j_ea || j.put_qpc>issued ||
                j.producer!=GT6_OWNER_PRODUCER_PPU_DIRECT ||
                (j.job_run200!=q.run && j.request_run199!=q.run)) continue;
            j.next206=i+1u<q.count ? q.nodes[i+1u].ea : 0u;
            j.issue206=issued;
            break;
        }
        seqlock_release(set.seq,acq);
    }
}

/* -------------------- Exported C API -------------------- */

extern "C" int gt6_owner190_is_active(void)
{
    return g_owner190_active.load(std::memory_order_relaxed);
}

extern "C" void gt6_owner190_set_job_put_sink(gt6_owner190_job_put_sink_fn sink)
{
    g_job_put_sink.store(sink, std::memory_order_release);
}

extern "C" int gt6_owner190_init(void)
{
    char dir_buf[512]{};
    const DWORD n = GetEnvironmentVariableA("GT6_OWNER_TRACE_0190_DIR", dir_buf, sizeof(dir_buf));
    const char* out_dir = (n > 0 && n < sizeof(dir_buf)) ? dir_buf : nullptr;
    const int mode = gt6_lod_0190_mode();
    if (!out_dir && mode == GT6_LOD_0190_OFF && !gt6_vehicle_graph210_enabled()) {
        g_owner190_active.store(0, std::memory_order_release);
        return 0;
    }
    const uint32_t max_links = read_env_u32("GT6_OWNER_TRACE_0190_MAX_LINKS", kDefaultMaxLinks);
    const uint32_t max_samples = read_env_u32("GT6_OWNER_TRACE_0190_MAX_SAMPLES", kDefaultMaxSamples);
    const uint32_t stride = read_env_u32("GT6_OWNER_TRACE_0190_SAMPLE_STRIDE", kDefaultSampleStride);

    clear_all_state(out_dir, max_links, max_samples, stride);
    char stride_text[16]{};
    const DWORD len = GetEnvironmentVariableA("GT6_OWNER_STRIDE_0191", stride_text, sizeof(stride_text));
    if (!(len == 1 && stride_text[0] == '0'))
        g_link_stride191 = std::min(4096u, read_env_u32("GT6_OWNER_STRIDE_0191", 32u));
    g_owner190_active.store(1, std::memory_order_release);
    std::fprintf(stderr,
        "[gt6-owner190-init] registered=1 mode=%d run_id=%llu qpc_hz=%llu "
        "dir=%s max_links=%u max_samples=%u sample_stride=%u\n",
        mode,
        static_cast<unsigned long long>(g_run_id.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_qpc_hz.load(std::memory_order_relaxed)),
        g_out_dir[0] ? g_out_dir : "(none)",
        g_max_links, g_max_samples, g_sample_stride);
    return 1;
}

extern "C" void gt6_owner190_reset_for_test(const char* out_dir, uint32_t max_links,
                                            uint32_t max_samples, uint32_t sample_stride)
{
    clear_all_state(out_dir, max_links, max_samples, sample_stride);
    g_owner190_active.store(1, std::memory_order_release);
    const int mode = gt6_lod_0190_mode();
    std::fprintf(stderr,
        "[gt6-owner190-init] registered=1 mode=%d run_id=%llu qpc_hz=%llu "
        "dir=%s max_links=%u max_samples=%u sample_stride=%u\n",
        mode,
        static_cast<unsigned long long>(g_run_id.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_qpc_hz.load(std::memory_order_relaxed)),
        g_out_dir[0] ? g_out_dir : "(none)",
        g_max_links, g_max_samples, g_sample_stride);
}

extern "C" void gt6_owner191_take_window_stats(Gt6Owner191WindowStats* out_stats)
{
    if (!out_stats)
        return;
    *out_stats = {};
    for (auto& w : g_window191) {
        const uint64_t z = w.bin[1].exchange(0, std::memory_order_relaxed);
        const uint64_t nz = w.bin[3].exchange(0, std::memory_order_relaxed);
        out_stats->source_s_zero += w.bin[0].exchange(0, std::memory_order_relaxed) + z;
        out_stats->source_s_nonzero += w.bin[2].exchange(0, std::memory_order_relaxed) + nz;
        out_stats->source_s_zero_dist_size_pass += z;
        out_stats->source_s_nonzero_dist_size_pass += nz;
        out_stats->project_misses += w.project[0].exchange(0, std::memory_order_relaxed);
        out_stats->project_hits += w.project[1].exchange(0, std::memory_order_relaxed);
        out_stats->thinned += w.skipped.exchange(0, std::memory_order_relaxed);
    }
}

static void emit_owner191_window(uint64_t qpc_now, uint32_t present, uint32_t guest_frame, bool final)
{
    if (!g_window_stats_enabled)
        return;
    Gt6Owner191WindowStats stats{};
    gt6_owner191_take_window_stats(&stats);
    std::fprintf(stderr,
        "[gt6-owner191-win] qpc=%llu present=%u guest_frame=%u final=%u "
        "source_s_zero=%llu source_s_nonzero=%llu "
        "source_s_zero_dist_size_pass=%llu source_s_nonzero_dist_size_pass=%llu "
        "project_hits=%llu project_misses=%llu thinned=%llu link_stride=%u\n",
        static_cast<unsigned long long>(qpc_now), present, guest_frame, final ? 1u : 0u,
        static_cast<unsigned long long>(stats.source_s_zero),
        static_cast<unsigned long long>(stats.source_s_nonzero),
        static_cast<unsigned long long>(stats.source_s_zero_dist_size_pass),
        static_cast<unsigned long long>(stats.source_s_nonzero_dist_size_pass),
        static_cast<unsigned long long>(stats.project_hits),
        static_cast<unsigned long long>(stats.project_misses),
        static_cast<unsigned long long>(stats.thinned), g_link_stride191);
}

extern "C" void gt6_owner190_window(uint64_t qpc_now, uint32_t present, uint32_t guest_frame)
{
    if (!g_initialized)
        return;
    drain_rings_to_disk();
    const uint64_t flush_qpc = qpc_now ? qpc_now : host_qpc_now();
    emit_owner191_window(flush_qpc, present, guest_frame, false);
    std::fprintf(stderr,
        "[gt6-lod190-win] mode=%d present=%u guest_frame=%u "
        "attempted=%llu recorded=%llu dropped=%llu overflow=%llu "
        "unmatched=%llu ambiguous=%llu invalid=%llu sampled=%llu "
        "pre_rej=%llu pre_r2=%llu pre_r3=%llu pre_r4=%llu pre_r6=%llu pre_r7=%llu owner_verified=%llu dist_size_pass=%llu "
        "quality_certified=%llu runtime_applied=%llu qpc_hz=%llu flush_qpc=%llu\n",
        gt6_lod_0190_mode(), present, guest_frame,
        static_cast<unsigned long long>(g_attempted.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_recorded.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_dropped.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_overflow.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_unmatched.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_ambiguous.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_invalid.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_sampled_written.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_pre_provider_rejected.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_pre_reject_reasons[2].load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_pre_reject_reasons[3].load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_pre_reject_reasons[4].load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_pre_reject_reasons[6].load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_pre_reject_reasons[7].load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_owner_verified.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_dist_size_passed.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_quality_certified.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_applied.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_qpc_hz.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(flush_qpc));
}

extern "C" void gt6_owner190_shutdown(void)
{
    __atomic_store_n(&gt6_eval_trace192, 0, __ATOMIC_RELEASE);
    if (!g_initialized)
        return;
    g_owner190_active.store(0, std::memory_order_release);
    if (__atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED)) {
        gt6_vehicle_production210.signal(false);
        gt6_vehicle_production210.reset();
    }
    gt6_lod_0190_set_graph210(0);
    __atomic_store_n(&gt6_graph_active210,0,__ATOMIC_RELEASE);
    gt6_lod_0190_set_provider(nullptr);
    gt6_lod_0190_set_pre_reject_sink(nullptr);
    spu_dma_set_get_hook(nullptr);
    spu_dma_set_put_obs_hook(nullptr);
    g_provider_registered = false;

    drain_rings_to_disk();
    emit_owner191_window(host_qpc_now(), 0, 0, true);
    if (g_links_fp) {
        std::fclose(g_links_fp);
        g_links_fp = nullptr;
    }
    write_samples_index_and_stats();
    if (pair194) std::fprintf(stderr, "[tess194-summary] probes=%u paired=%u total=%u\n",
        probes194.load(), paired194.load(), eval_count192.load());

    if (gt6_owner_select194_on() && gt6_pass_view_0192_on()) {
        auto& s = gt6_submit_stats194;
        std::fprintf(stderr, "[submit194] primary=%llu alternate=%llu direct=%llu id_only=%llu rejected=%llu\n",
            (unsigned long long)s.primary.load(), (unsigned long long)s.alternate.load(),
            (unsigned long long)s.direct.load(), (unsigned long long)s.id_only.load(),
            (unsigned long long)s.rejected.load());
    }

    std::fprintf(stderr,
        "[gt6-owner190-summary] run_id=%llu mode=%d "
        "attempted=%llu recorded=%llu dropped=%llu overflow=%llu "
        "unmatched=%llu ambiguous=%llu invalid=%llu sampled=%llu "
        "matched=%llu owner_verified=%llu ai_owner_verified=%llu "
        "dist_size_pass=%llu quality_certified=%llu runtime_applied=%llu "
        "ppu_direct=%llu spu_img236=%llu pre_rej=%llu qpc_hz=%llu\n",
        static_cast<unsigned long long>(g_run_id.load(std::memory_order_relaxed)),
        gt6_lod_0190_mode(),
        static_cast<unsigned long long>(g_attempted.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_recorded.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_dropped.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_overflow.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_unmatched.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_ambiguous.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_invalid.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_sampled_written.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_matched.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_owner_verified.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_ai_owner_verified.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_dist_size_passed.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_quality_certified.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_applied.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_ppu_direct_links.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_spu_img236_links.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_pre_provider_rejected.load(std::memory_order_relaxed)),
        static_cast<unsigned long long>(g_qpc_hz.load(std::memory_order_relaxed)));
    g_initialized = false;
}

extern "C" void gt6_owner190_sync_entry(uint32_t race_gen,
                                        uint32_t entry_ea,
                                        uint32_t car_slot_ea,
                                        uint32_t entry_index,
                                        uint32_t sim_obj_ea,
                                        uint32_t render_instance_id,
                                        uint32_t driver_ea,
                                        uint32_t driver_vt,
                                        uint32_t ctl_ea,
                                        uint32_t ctl_ai_flag,
                                        uint32_t bspec_active,
                                        uint32_t player_owned_hint,
                                        int alive)
{
    if (race_gen != 0) {
        uint32_t vacq = 0;
        seqlock_acquire(g_view_state.seq, vacq);
        if (g_view_state.race_gen!=race_gen && __atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED))
            gt6_vehicle_production210.reset();
        g_view_state.race_gen = race_gen;
        seqlock_release(g_view_state.seq, vacq);
    }

    if (gt6_owner_select194_on() && alive && driver_vt == GT6_OWNER_VT_HUMAN)
        player_owned_hint = 1;
    const uint32_t role = classify_role(driver_vt, ctl_ai_flag, bspec_active,
                                        player_owned_hint, entry_ea,
                                        car_slot_ea, render_instance_id, alive);

    uint32_t acq = 0;
    seqlock_acquire(g_entries.seq, acq);

    int match = -1;
    int empty = -1;
    for (uint32_t i = 0; i < kMaxEntries; ++i) {
        const auto& e = g_entries.slots[i];
        if (!e.valid) {
            if (empty < 0)
                empty = static_cast<int>(i);
            continue;
        }
        if ((render_instance_id != 0 && e.render_instance_id == render_instance_id) ||
            (entry_ea != 0 && e.entry_ea == entry_ea &&
             (render_instance_id == 0 || e.render_instance_id == 0))) {
            match = static_cast<int>(i);
            break;
        }
    }

    if (match >= 0) {
        auto& dst = g_entries.slots[match];
        // Remember positive player evidence across a driver hand-off even
        // if the controller or the one-frame B-Spec indication changes.
        // Never carry it to a different entry or race.
        if (gt6_owner_select194_on() && dst.player_owned_hint && race_gen &&
            dst.race_gen == race_gen && entry_ea && dst.entry_ea == entry_ea)
            player_owned_hint = 1;
        const uint32_t eff_render_id =
            (render_instance_id != 0) ? render_instance_id
            : (dst.race_gen == race_gen ? dst.render_instance_id : 0u);
        const uint32_t eff_role = classify_role(driver_vt, ctl_ai_flag, bspec_active,
                                                player_owned_hint, entry_ea,
                                                car_slot_ea, eff_render_id, alive);
        const bool identity_changed =
            (gt6_owner_select194_on() && (dst.entry_index != (entry_index & 0x1Fu) ||
                dst.role != eff_role || dst.player_owned_hint != player_owned_hint ||
                dst.ctl_ai_flag != ctl_ai_flag)) ||
            (dst.race_gen != race_gen) ||
            (dst.entry_ea != entry_ea) ||
            (dst.car_slot_ea != car_slot_ea) ||
            (dst.sim_obj_ea != sim_obj_ea) ||
            (dst.render_instance_id != eff_render_id) ||
            (dst.driver_ea != driver_ea) ||
            (dst.driver_vt != driver_vt) ||
            (dst.bspec_active != bspec_active) ||
            (dst.alive != (alive ? 1u : 0u));
        if (identity_changed) {
            if (__atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED))
                gt6_vehicle_production210.rebind(dst.owner_id);
            dst.owner_gen += 1u;
        }
        dst.race_gen = race_gen;
        dst.entry_ea = entry_ea;
        dst.car_slot_ea = car_slot_ea;
        dst.entry_index = entry_index & 0x1Fu;
        dst.sim_obj_ea = sim_obj_ea;
        dst.render_instance_id = eff_render_id;
        dst.driver_ea = driver_ea;
        dst.driver_vt = driver_vt;
        dst.ctl_ea = ctl_ea;
        dst.ctl_ai_flag = ctl_ai_flag;
        dst.bspec_active = bspec_active;
        dst.player_owned_hint = player_owned_hint;
        dst.role = eff_role;
        dst.alive = alive ? 1u : 0u;
    } else if (empty >= 0) {
        auto& dst = g_entries.slots[empty];
        dst.owner_id = g_entries.next_owner_id++;
        dst.owner_gen = 1u;
        dst.race_gen = race_gen;
        dst.entry_ea = entry_ea;
        dst.car_slot_ea = car_slot_ea;
        dst.entry_index = entry_index & 0x1Fu;
        dst.sim_obj_ea = sim_obj_ea;
        dst.render_instance_id = render_instance_id;
        dst.driver_ea = driver_ea;
        dst.driver_vt = driver_vt;
        dst.ctl_ea = ctl_ea;
        dst.ctl_ai_flag = ctl_ai_flag;
        dst.bspec_active = bspec_active;
        dst.player_owned_hint = player_owned_hint;
        dst.role = role;
        dst.alive = alive ? 1u : 0u;
        dst.valid = 1u;
    }

    seqlock_release(g_entries.seq, acq);
}

extern "C" int gt6_owner194_bind_unique(uint32_t race_gen, uint32_t entry_index,
                                        uint32_t render_instance_id)
{
    if (render_instance_id == 0 || entry_index >= 32u)
        return 0;
    uint32_t acq = 0;
    seqlock_acquire(g_entries.seq, acq);
    int match = -1;
    int match_count = 0;
    for (uint32_t i = 0; i < kMaxEntries; ++i) {
        const auto& e = g_entries.slots[i];
        if (!e.valid || !e.alive)
            continue;
        if (race_gen != 0 && e.race_gen != race_gen)
            continue;
        if (e.entry_index == entry_index) {
            match = static_cast<int>(i);
            match_count++;
        }
    }
    if (match_count == 1 && match >= 0) {
        for (uint32_t i = 0; i < kMaxEntries; ++i) {
            if (static_cast<int>(i) == match)
                continue;
            auto& other = g_entries.slots[i];
            if (other.valid && other.render_instance_id == render_instance_id) {
                if (__atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED))
                    gt6_vehicle_production210.rebind(other.owner_id);
                other.render_instance_id = 0u;
                other.owner_gen += 1u;
                other.role = classify_role(other.driver_vt, other.ctl_ai_flag, other.bspec_active,
                                           other.player_owned_hint, other.entry_ea,
                                           other.car_slot_ea, 0u, other.alive);
            }
        }
        auto& dst = g_entries.slots[match];
        if (dst.render_instance_id != render_instance_id) {
            if (__atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED))
                gt6_vehicle_production210.rebind(dst.owner_id);
            dst.render_instance_id = render_instance_id;
            dst.owner_gen += 1u;
            dst.role = classify_role(dst.driver_vt, dst.ctl_ai_flag, dst.bspec_active,
                                     dst.player_owned_hint, dst.entry_ea,
                                     dst.car_slot_ea, render_instance_id, dst.alive);
        }
    }
    seqlock_release(g_entries.seq, acq);
    return match_count == 1;
}

extern "C" void gt6_owner190_bind_render_instance(uint32_t race_gen,
                                                  uint32_t entry_index,
                                                  uint32_t render_instance_id)
{
    (void)gt6_owner194_bind_unique(race_gen, entry_index, render_instance_id);
}

extern "C" void gt6_owner190_set_view_state(uint32_t race_gen,
                                            uint32_t view_gen,
                                            uint32_t focused_render_instance_id,
                                            uint32_t is_replay,
                                            uint32_t is_pit,
                                            uint32_t zoom_or_transition)
{
    uint32_t acq = 0;
    seqlock_acquire(g_view_state.seq, acq);
    if (((race_gen && race_gen!=g_view_state.race_gen) || (view_gen && view_gen!=g_view_state.view_gen)) &&
        __atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED)) gt6_vehicle_production210.reset();
    if (race_gen != 0)
        g_view_state.race_gen = race_gen;
    if (view_gen != 0)
        g_view_state.view_gen = view_gen;
    g_view_state.focused_render_instance_id = focused_render_instance_id;
    g_view_state.is_replay = is_replay;
    g_view_state.is_pit = is_pit;
    g_view_state.zoom_or_transition = zoom_or_transition;
    seqlock_release(g_view_state.seq, acq);
}

extern "C" uint64_t gt6_owner190_begin_car_submit(uint32_t race_gen,
                                                  uint32_t view_gen,
                                                  uint32_t render_instance_id,
                                                  uint32_t modelset_id,
                                                  uint32_t view_id,
                                                  uint32_t pass_kind,
                                                  uint32_t focus_flag,
                                                  uint32_t is_replay,
                                                  uint32_t is_pit,
                                                  uint32_t zoom_or_transition,
                                                  float viewport_w,
                                                  float viewport_h,
                                                  float render_scale_x,
                                                  float render_scale_y,
                                                  int sphere_is_world_space,
                                                  float sphere_x,
                                                  float sphere_y,
                                                  float sphere_z,
                                                  float sphere_radius_m,
                                                  uint32_t guest_frame,
                                                  uint32_t present)
{
    const uint64_t sseq = g_next_submit_seq.fetch_add(1, std::memory_order_relaxed);
    ViewState vs{};
    read_view_state(vs);

    EntryRecord entry{};
    const bool found = lookup_entry_by_render_instance(render_instance_id, entry);

    SubmitSnapshot snap{};
    snap.submit_seq = sseq;
    snap.race_gen = race_gen ? race_gen : vs.race_gen;
    snap.view_gen = view_gen ? view_gen : vs.view_gen;
    if (found && entry.alive && (snap.race_gen == 0 || entry.race_gen == snap.race_gen)) {
        snap.owner_id = entry.owner_id;
        snap.owner_gen = entry.owner_gen;
        snap.role = entry.role;
    } else {
        snap.owner_id = 0;
        snap.owner_gen = 0;
        snap.role = OWNER_ROLE_UNKNOWN;
    }
    snap.render_instance_id = render_instance_id;
    snap.modelset_id = modelset_id;
    snap.view_id = view_id;
    snap.pass_kind = normalize_pass_kind(pass_kind);
    snap.focus_flag = (focus_flag != 0 ||
                       (vs.focused_render_instance_id != 0 &&
                        vs.focused_render_instance_id == render_instance_id)) ? 1u : 0u;
    snap.is_replay = (is_replay != 0 || vs.is_replay != 0) ? 1u : 0u;
    snap.is_pit = (is_pit != 0 || vs.is_pit != 0) ? 1u : 0u;
    snap.zoom_or_transition = (zoom_or_transition != 0 || vs.zoom_or_transition != 0) ? 1u : 0u;
    snap.viewport_w = viewport_w;
    snap.viewport_h = viewport_h;
    snap.render_scale_x = (render_scale_x > 0.0f) ? render_scale_x : 1.0f;
    snap.render_scale_y = (render_scale_y > 0.0f) ? render_scale_y : 1.0f;
    snap.sphere_is_world_space = sphere_is_world_space;
    snap.sphere_x = sphere_x;
    snap.sphere_y = sphere_y;
    snap.sphere_z = sphere_z;
    snap.sphere_radius_m = sphere_radius_m;
    snap.guest_frame = guest_frame;
    snap.present = present;
    snap.qpc = host_qpc_now();
    snap.active = 1;
    if (collect_origin199() && snap.owner_id && snap.owner_gen && vs.race_gen && vs.view_gen &&
        snap.race_gen == vs.race_gen && snap.view_gen == vs.view_gen &&
        (gt6_owner_select194_on() || !t_submit.active)) {
        snap.request_qpc199 = snap.qpc;
        snap.request_run199 = g_run_id.load(std::memory_order_relaxed);
        if (gt6_plan_enabled206()) {
            const bool graph=gt6_vehicle_graph210_enabled();
            snap.input_plan206=plan206.announce(snap.request_run199,snap.race_gen,snap.view_gen,
                snap.present,snap.owner_id,snap.owner_gen,snap.submit_seq,gt6_cohort_enabled207(),graph);
            if (graph && !gt6_vehicle_production210.publish({snap.request_run199,snap.submit_seq,
                    snap.input_plan206,snap.race_gen,snap.view_gen,snap.present,snap.owner_id,
                    snap.owner_gen,snap.render_instance_id,snap.modelset_id,snap.pass_kind}))
                snap.input_plan206=0;
        }
    }

    if (gt6_owner_select194_on()) {
        if (t_depth194 && t_depth194 <= kParentLimit194) t_parents194[t_depth194 - 1] = t_submit;
        if (++t_depth194 > kParentLimit194 + 1u) snap = SubmitSnapshot{};
    }
    t_submit = snap;
    return sseq;
}

extern "C" void gt6_owner190_end_car_submit(void)
{
    t_submit.active = 0;
    if (gt6_owner_select194_on() && t_depth194) {
        const unsigned depth = --t_depth194;
        if (depth && depth <= kParentLimit194) {
            const auto& parent = t_parents194[depth - 1];
            if (parent.race_gen == gt6_owner190_current_race_gen() &&
                parent.view_gen == gt6_owner190_current_view_gen()) t_submit = parent;
        }
    }
}

extern "C" void gt6_owner190_note_ppu_j(uint32_t j_ea,
                                        uint32_t prev_j_ea,
                                        uint32_t part_id,
                                        uint32_t patch_group_id,
                                        uint32_t ctx_pc,
                                        const uint8_t* j_bytes_96,
                                        const uint8_t* m_bytes_48,
                                        const uint8_t* k_bytes_80,
                                        const uint8_t* e_bytes_8,
                                        uint32_t guest_frame,
                                        uint32_t present,
                                        uint64_t qpc)
{
    const SubmitSnapshot snap = t_submit.active ? t_submit : SubmitSnapshot{};
    write_j_entry_common(j_ea, 0, prev_j_ea, GT6_OWNER_PRODUCER_PPU_DIRECT,
                         part_id, patch_group_id, ctx_pc,
                         0, 0, 0, 0, 0, snap,
                         j_bytes_96, m_bytes_48, k_bytes_80, e_bytes_8,
                         guest_frame, present, qpc);
}

extern "C" void gt6_owner190_note_modelset_submit(uint32_t packet_ea,
                                                  uint32_t part_id,
                                                  uint32_t patch_group_id,
                                                  uint32_t ctx_pc,
                                                  const uint8_t* k_bytes_80,
                                                  uint32_t guest_frame,
                                                  uint32_t present,
                                                  uint64_t qpc)
{
    if (packet_ea == 0)
        return;
    SubmitSnapshot snap = t_submit.active ? t_submit : SubmitSnapshot{};
    snap.part_id = part_id ? part_id : snap.part_id;
    snap.patch_group_id = patch_group_id ? patch_group_id : snap.patch_group_id;
    snap.ctx_pc = ctx_pc;
    if (guest_frame) snap.guest_frame = guest_frame;
    if (present) snap.present = present;
    snap.qpc = qpc ? qpc : host_qpc_now();
    if (collect_origin199() && (!qpc || qpc < snap.request_qpc199))
        snap.request_qpc199 = 0;
    if (collect_origin199() && snap.request_qpc199 && gt6_request206::enabled())
        snap.model206 = qpc;
    if (k_bytes_80) {
        std::memcpy(snap.k_bytes, k_bytes_80, 80);
        snap.has_k_bytes = 1;
    }

    ModelPacketSet& set = g_model_packets[hash_ea(packet_ea) & (kModelPacketSets - 1u)];
    uint32_t acq = 0;
    seqlock_acquire(set.seq, acq);
    int way = -1;
    uint64_t oldest = UINT64_MAX;
    int oldest_way = 0;
    for (uint32_t w = 0; w < kModelPacketWays; ++w) {
        if (set.ways[w].valid && set.ways[w].packet_ea == packet_ea) {
            way = static_cast<int>(w);
            break;
        }
        if (!set.ways[w].valid && way < 0)
            way = static_cast<int>(w);
        if (set.ways[w].submit_gen < oldest) {
            oldest = set.ways[w].submit_gen;
            oldest_way = static_cast<int>(w);
        }
    }
    if (way < 0)
        way = oldest_way;
    if (collect_origin199() && set.ways[way].valid &&
        set.ways[way].packet_ea == packet_ea) {
        // The observed GET has an EA, not a model packet generation.
        // Do not assign a reused address to whichever request wrote last.
        snap.request_qpc199 = 0;
    }
    set.ways[way].packet_ea = packet_ea;
    set.ways[way].submit_gen = snap.submit_seq ? snap.submit_seq
                                               : g_next_submit_seq.fetch_add(1, std::memory_order_relaxed);
    if (snap.request_qpc199 && snap.model206 && gt6_post208::active())
        snap.serial208=gt6_post208::associate(packet_ea,snap.request_run199,snap.submit_seq,snap.model206);
    set.ways[way].snap = snap;
    set.ways[way].valid = 1;
    seqlock_release(set.seq, acq);
    g_model_packets_written.store(1u, std::memory_order_relaxed);
}

extern "C" void gt6_owner190_note_spu_job_begin(uint32_t spu_id,
                                                uint32_t image_id,
                                                uint32_t overlay_id,
                                                uint32_t pc,
                                                uint32_t packet_ea,
                                                uint64_t job_seq,
                                                uint32_t guest_frame,
                                                uint32_t present,
                                                uint64_t qpc)
{
    SubmitSnapshot snap{};
    bool matched = false;
    if (packet_ea != 0) {
        ModelPacketSet& set = g_model_packets[hash_ea(packet_ea) & (kModelPacketSets - 1u)];
        for (;;) {
            const uint32_t s1 = set.seq.load(std::memory_order_acquire);
            if (s1 & 1u)
                continue;
            bool found = false;
            SubmitSnapshot tmp{};
            for (uint32_t w = 0; w < kModelPacketWays; ++w) {
                if (set.ways[w].valid && set.ways[w].packet_ea == packet_ea) {
                    tmp = set.ways[w].snap;
                    found = true;
                    break;
                }
            }
            std::atomic_thread_fence(std::memory_order_acquire);
            if (set.seq.load(std::memory_order_acquire) == s1) {
                if (found) {
                    snap = tmp;
                    matched = true;
                }
                break;
            }
        }
    }

    const uint64_t assigned_job_seq = job_seq ? job_seq
                                              : g_next_job_seq.fetch_add(1, std::memory_order_relaxed);
    if (guest_frame) snap.guest_frame = guest_frame;
    if (present) snap.present = present;
    if (collect_origin199() && (!qpc || qpc < snap.qpc))
        snap.request_qpc199 = 0;
    if (matched && snap.model206 && snap.request_qpc199 && qpc >= snap.model206)
        snap.observed206 = qpc;
    if (qpc) snap.qpc = qpc;

    SpuActiveJob& job = g_spu_jobs[spu_slot_index(spu_id)];
    uint32_t acq = 0;
    seqlock_acquire(job.seq, acq);
    job.spu_id = spu_id;
    job.image_id = image_id;
    job.overlay_id = overlay_id;
    job.pc = pc;
    job.packet_ea = packet_ea;
    job.job_seq = assigned_job_seq;
    job.matched_submit = matched ? 1u : 0u;
    job.snap = snap;
    job.valid = 1u;
    seqlock_release(job.seq, acq);
}

extern "C" void gt6_owner192_eval(const struct spu_context* ctx, int entering)
{
    const bool armed = eval_armed192;
    eval_armed192 = false;
    auto& v = evaluation192;
    const auto& l = v.link;
    if (!ctx || !ctx->ls || ctx->irq_frame || !gt6_eval_ready194 || !l.matched || (!entering && !armed) ||
        l.spu_id != ctx->spu_id || l.image_id != uint32_t(ctx->image_id) ||
        l.overlay != uint32_t(ctx->resident_ovl) || l.run_id != g_run_id.load(std::memory_order_relaxed) ||
        !__atomic_load_n(&gt6_eval_trace192, __ATOMIC_RELAXED)) return;
    LsGetSlot slot{};
    JEntry origin{};
    if (!lookup_ls_get(l.spu_id, l.ls_slot, slot) || slot.dma_seq != l.dma_seq ||
        slot.j_gen_at_get != l.j_gen || slot.ea != l.j_ea || !lookup_j_entry(l.j_ea, origin) ||
        origin.j_gen != l.j_gen || !origin.has_j_bytes || slot.lsa > SPU_LS_SIZE - 96u ||
        std::memcmp(ctx->ls + slot.lsa + 4u, origin.j_bytes + 4u, 92u)) return;
    if (v.edge) {
        EntryRecord current{};
        ViewState vs{};
        read_view_state(vs);
        if (origin.ambiguous || origin.duplicate_put || origin.submit_seq != l.submit_seq ||
            origin.owner_id != l.owner_id || origin.owner_gen != l.owner_gen ||
            !lookup_entry_by_owner_id(l.owner_id, current) || !current.alive ||
            current.role != OWNER_ROLE_AI || current.owner_gen != l.owner_gen ||
            current.render_instance_id != l.render_instance_id || current.race_gen != l.race_gen ||
            vs.race_gen != l.race_gen || vs.view_gen != l.view_gen ||
            std::memcmp(v.matrix, ctx->ls + v.matrix_ls, sizeof v.matrix) ||
            std::memcmp(v.bytes, ctx->ls + v.edge_ls, sizeof v.bytes)) {
            gt6_eval_ready194 = 0;
            return;
        }
    }
    if (entering) {
        v.start = ctx->gpr[26]._u32[0];
        v.n = ctx->gpr[30]._u32[0];
        if ((v.start & 15u) || v.start > SPU_LS_SIZE - sizeof v.result || !v.n || v.n > 64) return;
        v.group = ctx->gpr[100]._u32[0];
        std::memcpy(v.selector, ctx->gpr[31]._u32, sizeof v.selector);
        eval_armed192 = true;
        return;
    }
    if (v.group != ctx->gpr[100]._u32[0] || ctx->gpr[30]._u32[0]) return;
    if (pair194) {
        gt6_eval_ready194 = 0;
        if (!v.edge && generic194.fetch_add(1, std::memory_order_relaxed) >= 8u) return;
    }
    const unsigned index = eval_count192.fetch_add(1, std::memory_order_relaxed);
    if (index >= 63) __atomic_store_n(&gt6_eval_trace192, 0, __ATOMIC_RELEASE);
    if (index >= 64) return;
    std::memcpy(v.result, ctx->ls + v.start, sizeof v.result);
    if (eval_ring192.push(v, 64) && v.edge) paired194.fetch_add(1, std::memory_order_relaxed);
}

extern "C" void gt6_owner192_stage(const struct spu_context* ctx, uint32_t point)
{
    auto& s = gcm_tls192;
    if (!ctx || !gt6_owner_scope210() || !s.scope || ctx->irq_frame || s.module != 249 ||
        s.spu != ctx->spu_id || s.image != uint32_t(ctx->image_id) ||
        s.overlay != uint32_t(ctx->resident_ovl) || point < 2 || point > 7) return;
    if ((point==2 || point==4 || s.tick[point]) && __atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED))
        gt6_vehicle_production210.signal(false);
    if (point == 2) {
        if (collect_origin199()) { gcm_tls199 = {}; gcm_job200 = {}; gcm_tls206 = {}; gcm_tls208 = {}; }
        ++s.block194;
        s.address = 0;
        std::memset(s.tick + 1, 0, 7 * sizeof(uint64_t));
    } else if (s.tick[point]) {
        s.address = 0; // multiple blocks cannot be treated as a single kernel
        if (collect_origin199()) { gcm_tls199 = {}; gcm_job200 = {}; gcm_tls206 = {}; gcm_tls208 = {}; }
        return;
    }
    s.tick[point] = host_qpc_now();
}

extern "C" void gt6_owner191_job_scope(uint32_t id, uint32_t image, uint32_t overlay, uint32_t module, int enter)
{
    if (!gt6_owner190_is_active() || !g_scope191 || (module != 236u && module != 249u)) return;
    const auto slot = spu_slot_index(id);
    auto& clk = g_clock191[slot];
    pending192.run = 0;
    gt6_eval_ready194 = 0;
    evaluation192.link.matched = 0;
    eval_armed192 = false;
    if (__atomic_load_n(&gt6_graph_active210,__ATOMIC_RELAXED)) gt6_vehicle_production210.signal(false);
    if (gt6_owner_scope210()) gcm_tls192 = {};
    if (collect_origin199()) { gcm_tls199 = {}; gcm_job200 = {}; gcm_tls206 = {}; gcm_tls208 = {}; }
    if (!enter && (clk.id.load() != id || clk.module.load() != module)) return;
    clk.start.store(0);
    auto& job = g_spu_jobs[slot];
    uint32_t acq = 0;
    seqlock_acquire(job.seq, acq);
    if (enter || job.spu_id == id) {
        job.valid = job.matched_submit = 0;
        job.job_seq = 0;
    }
    seqlock_release(job.seq, acq);
    if (enter) {
        clk.id.store(id);
        clk.image.store(image);
        clk.overlay.store(overlay);
        clk.module.store(module);
        const uint64_t now = host_qpc_now();
        clk.start.store(now);
        if (gt6_owner_scope210()) {
            auto& s = gcm_tls192;
            s.run = g_run_id.load(std::memory_order_relaxed);
            s.scope = scope192.fetch_add(1, std::memory_order_relaxed);
            s.tick[0] = now;
            s.spu = id; s.image = image; s.overlay = overlay; s.module = module;
        }
    }
}

extern "C" void gt6_owner190_note_spu_put(uint32_t spu_id,
                                          uint32_t image_id,
                                          uint32_t overlay_id,
                                          uint32_t pc,
                                          uint32_t lsa,
                                          uint32_t ea,
                                          uint32_t size,
                                          const uint8_t* data)
{
    (void)lsa;
    if (ea == 0)
        return;
    if (const auto jp_sink = g_job_put_sink.load(std::memory_order_relaxed)) {
        uint64_t jstart = 0;
        int jmatched = 0;
        uint32_t module = overlay_id;
        const auto index = spu_slot_index(spu_id);
        if (g_scope191) {
            auto& clk = g_clock191[index];
            const auto start = clk.start.load(std::memory_order_acquire);
            if (start && clk.id.load(std::memory_order_relaxed) == spu_id &&
                clk.image.load(std::memory_order_relaxed) == image_id &&
                clk.overlay.load(std::memory_order_relaxed) == overlay_id) {
                const auto tag = clk.module.load(std::memory_order_relaxed);
                if (clk.start.load(std::memory_order_acquire) == start) {
                    jstart = start;
                    module = tag;
                    jmatched = 1;
                }
            }
        } else {
            SpuActiveJob& job = g_spu_jobs[index];
            const uint32_t s1 = job.seq.load(std::memory_order_acquire);
            if (!(s1 & 1u) && job.valid && job.spu_id == spu_id) {
                jstart = job.snap.qpc;
                jmatched = 1;
            }
        }
        jp_sink(image_id, module, pc, jstart, jmatched ? host_qpc_now() : 1ull, jmatched);
    }
    const bool is_img236 = (image_id == 236u || overlay_id == 236u ||
                            ((size == 96u || size == 144u) && pc >= 0x1D000u && pc <= 0x25400u));
    if (!is_img236)
        return;

    // 4-byte PUT updating J+0x00 next link pointer on an existing J entry.
    if (size == 4u && data != nullptr) {
        const uint32_t next_ea = read_be32(data);
        JSet& set = g_j_table[hash_ea(ea) & (kJSets - 1u)];
        uint32_t acq = 0;
        seqlock_acquire(set.seq, acq);
        for (uint32_t w = 0; w < kJWays; ++w) {
            if (set.ways[w].valid && set.ways[w].j_ea == ea) {
                set.ways[w].next_j_ea = next_ea;
                break;
            }
        }
        seqlock_release(set.seq, acq);
        return;
    }

    if (size != 96u && size != 144u)
        return;

    const uint64_t dma_seq = g_next_dma_seq.fetch_add(1, std::memory_order_relaxed);
    const uint32_t header_ea = (size == 144u) ? ea : 0u;
    const uint32_t j_ea = (size == 144u) ? (ea + 48u) : ea;
    const uint8_t* j_data = data ? ((size == 144u) ? (data + 48) : data) : nullptr;

    SubmitSnapshot snap{};
    uint64_t job_seq = 0;
    SpuActiveJob& job = g_spu_jobs[spu_slot_index(spu_id)];
    for (;;) {
        const uint32_t s1 = job.seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        const bool ok = (job.valid && job.spu_id == spu_id && job.matched_submit);
        SubmitSnapshot tmp = ok ? job.snap : SubmitSnapshot{};
        if (collect_origin199() && (job.image_id != image_id || job.overlay_id != overlay_id))
            tmp.request_qpc199 = 0;
        const uint64_t jseq = job.valid ? job.job_seq : 0ull;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (job.seq.load(std::memory_order_acquire) == s1) {
            snap = tmp;
            job_seq = jseq;
            break;
        }
    }

    const uint64_t put_qpc = host_qpc_now();
    if (collect_origin199() && put_qpc < snap.qpc) snap.request_qpc199 = 0;
    write_j_entry_common(j_ea, header_ea, 0, GT6_OWNER_PRODUCER_SPU_IMG236,
                         snap.part_id, snap.patch_group_id, pc,
                         spu_id, image_id, overlay_id, dma_seq, job_seq,
                         snap, j_data, nullptr, nullptr, nullptr,
                         snap.guest_frame, snap.present, put_qpc);
}

extern "C" void gt6_owner190_note_spu_get(uint32_t spu_id,
                                          uint32_t image_id,
                                          uint32_t overlay_id,
                                          uint32_t pc,
                                          uint32_t lsa,
                                          uint32_t ea,
                                          uint32_t size,
                                          const uint8_t* data)
{
    if (ea != 0 && size >= 16u && size <= 1024u &&
        g_model_packets_written.load(std::memory_order_relaxed) != 0u) {
        ModelPacketSet& mset = g_model_packets[hash_ea(ea) & (kModelPacketSets - 1u)];
        const uint32_t ms1 = mset.seq.load(std::memory_order_acquire);
        if (!(ms1 & 1u)) {
            bool hit = false;
            for (uint32_t w = 0; w < kModelPacketWays; ++w) {
                if (mset.ways[w].valid && mset.ways[w].packet_ea == ea) {
                    hit = true;
                    break;
                }
            }
            if (hit) {
                gt6_owner190_note_spu_job_begin(spu_id, image_id, overlay_id, pc, ea, 0ull, 0u, 0u, host_qpc_now());
            }
        }
    }
    if (size == 80u) {
        const uint64_t dma_seq = g_next_dma_seq.fetch_add(1, std::memory_order_relaxed);
        store_aux_cache(g_k_cache, ea, spu_id, dma_seq, data);
    } else if (size == 48u) {
        const uint64_t dma_seq = g_next_dma_seq.fetch_add(1, std::memory_order_relaxed);
        store_aux_cache(g_m_cache, ea, spu_id, dma_seq, data);
    } else if (size == 8u) {
        const uint64_t dma_seq = g_next_dma_seq.fetch_add(1, std::memory_order_relaxed);
        store_aux_cache(g_e_cache, ea, spu_id, dma_seq, data);
    }

    SpuLsState& st = g_spu_ls[spu_slot_index(spu_id)];

    if (!size) return;
    const bool invalid = uint64_t(lsa) + size > SPU_LS_SIZE;
    const uint32_t first = invalid || lsa < 95u ? 0u : lsa - 95u;
    const uint32_t limit = invalid ? SPU_LS_SIZE : lsa + size;
    const auto invalidate = [&]() {
        // A trailing-byte overwrite may begin on the page AFTER the J's start.
        const uint32_t start = first >> 4;
        const uint32_t count = std::min<uint32_t>(kLsSlotsPerSpu, ((limit + 15u) >> 4) - start);
        for (uint32_t k = 0; k < count; ++k) {
            auto& old = st.slots[(start + k) & (kLsSlotsPerSpu - 1u)];
            if (old.valid && (invalid || (lsa < old.lsa + old.size && limit > old.lsa)))
                old.valid = 0;
        }
    };
    if (size != 96u || invalid || !data) {
        if (aux192 && pending192.run)
            pending192.complete(spu_id, image_id, overlay_id, lsa, ea, size, data, g_next_dma_seq);
        for (uint32_t p = first >> 10; p <= ((limit - 1u) >> 10); ++p) {
            if (st.active_j_pages[p >> 6].load(std::memory_order_relaxed) & (1ull << (p & 63u))) {
                uint32_t acq = 0;
                seqlock_acquire(st.seq, acq);
                invalidate();
                seqlock_release(st.seq, acq);
                break;
            }
        }
        return;
    }
    const uint64_t dma_seq = g_next_dma_seq.fetch_add(1, std::memory_order_relaxed);

    // 96-byte J GET: snapshot the producer's current j_gen for `ea` at DMA completion time.
    JEntry je{};
    const uint64_t j_gen_snap = lookup_j_entry(ea, je) ? je.j_gen : 0ull;
    const uint64_t get_gen = g_next_get_gen.fetch_add(1, std::memory_order_relaxed);

    const uint32_t page = (lsa & SPU_LS_MASK) >> 10;
    if (page < 256u) {
        st.active_j_pages[page >> 6].fetch_or(1ull << (page & 63u), std::memory_order_relaxed);
    }

    uint32_t acq = 0;
    seqlock_acquire(st.seq, acq);
    auto& slot = st.slots[(lsa >> 4) & (kLsSlotsPerSpu - 1u)];
    invalidate();
    slot.spu = spu_id;
    slot.lsa = lsa;
    slot.ea = ea;
    slot.size = size;
    slot.image_id = image_id;
    slot.overlay_id = overlay_id;
    slot.pc = pc;
    slot.dma_seq = dma_seq;
    slot.get_gen = get_gen;
    slot.j_gen_at_get = j_gen_snap;
    slot.qpc = host_qpc_now();
    slot.full_j_match199 = collect_origin199() && (je.request_qpc199 || je.job_run200) &&
                           je.has_j_bytes &&
                           match_packet206(je,data);
    slot.valid = 1;
    const bool probe = pair194 && aux192 && je.role == OWNER_ROLE_AI && je.owner_id && je.submit_seq &&
        __atomic_load_n(&gt6_eval_trace192, __ATOMIC_RELAXED) &&
        probes194.load(std::memory_order_relaxed) < kProbeLimit194 &&
        probes194.fetch_add(1, std::memory_order_relaxed) < kProbeLimit194;
    if (aux192 && (probe || g_sampled_queued.load(std::memory_order_relaxed) < g_max_samples))
        pending192.begin(g_run_id.load(std::memory_order_relaxed), slot, data);
    else pending192.run = 0;
    seqlock_release(st.seq, acq);
}

extern "C" void gt6_owner190_note_pre_provider_reject(uint32_t reason)
{
    g_pre_provider_rejected.fetch_add(1, std::memory_order_relaxed);
    const uint32_t idx = (reason < 8u) ? reason : 0u;
    g_pre_reject_reasons[idx].fetch_add(1, std::memory_order_relaxed);
}

extern "C" void gt6_owner190_set_test_geom_proof(uint32_t j_ea, int unchanged_edges, float error_m)
{
    if (!j_ea)
        return;
    uint32_t acq = 0;
    seqlock_acquire(g_test_proof_seq, acq);
    int target = -1;
    int empty = -1;
    for (uint32_t i = 0; i < kMaxTestProofs; ++i) {
        if (g_test_proofs[i].valid && g_test_proofs[i].j_ea == j_ea) {
            target = static_cast<int>(i);
            break;
        }
        if (!g_test_proofs[i].valid && empty < 0)
            empty = static_cast<int>(i);
    }
    const int idx = (target >= 0) ? target : empty;
    if (idx >= 0) {
        g_test_proofs[idx].j_ea = j_ea;
        g_test_proofs[idx].unchanged_edges = unchanged_edges;
        g_test_proofs[idx].error_m = error_m;
        g_test_proofs[idx].valid = 1;
    }
    seqlock_release(g_test_proof_seq, acq);
}

extern "C" void gt6_owner190_clear_test_geom_proofs(void)
{
    uint32_t acq = 0;
    seqlock_acquire(g_test_proof_seq, acq);
    std::memset(g_test_proofs, 0, sizeof(g_test_proofs));
    seqlock_release(g_test_proof_seq, acq);
}

extern "C" void gt6_owner190_attach_sample_replay(uint32_t j_ea, const Gt6Owner190SampleReplay* replay)
{
    if (!j_ea || !replay)
        return;
    uint32_t acq = 0;
    seqlock_acquire(g_replay_seq, acq);
    int target = -1;
    int empty = -1;
    for (uint32_t i = 0; i < kMaxSampleReplays; ++i) {
        if (g_sample_replays[i].valid && g_sample_replays[i].j_ea == j_ea) {
            target = static_cast<int>(i);
            break;
        }
        if (!g_sample_replays[i].valid && empty < 0)
            empty = static_cast<int>(i);
    }
    const int idx = (target >= 0) ? target : empty;
    if (idx >= 0) {
        auto& dst = g_sample_replays[idx];
        dst = SampleReplaySlot{};
        dst.j_ea = j_ea;
        const uint32_t npts = std::min<uint32_t>(32u, replay->num_control_points);
        dst.num_control_points = npts;
        if (replay->control_points_xyz && npts > 0)
            std::memcpy(dst.control_points_xyz, replay->control_points_xyz, npts * 3 * sizeof(float));
        dst.original_bin = replay->original_bin;
        dst.output_capacity = replay->output_capacity;
        if (replay->patch_type)
            std::snprintf(dst.patch_type, sizeof(dst.patch_type), "%s", replay->patch_type);
        dst.unchanged_edges = replay->unchanged_edges;
        dst.shared_subdiv_consistent = replay->shared_subdiv_consistent;
        dst.subdiv_full = replay->subdiv_full;
        dst.subdiv_scaled = replay->subdiv_scaled;
        const uint32_t rsz = std::min<uint32_t>(256u, replay->raw_patch_size);
        dst.raw_patch_size = rsz;
        if (replay->raw_patch_bytes && rsz > 0)
            std::memcpy(dst.raw_patch_bytes, replay->raw_patch_bytes, rsz);
        dst.valid = 1;
    }
    seqlock_release(g_replay_seq, acq);
}

extern "C" void gt6_owner190_get_stats(Gt6Owner190Stats* out_stats)
{
    if (!out_stats)
        return;
    std::memset(out_stats, 0, sizeof(*out_stats));
    out_stats->run_id = g_run_id.load(std::memory_order_relaxed);
    out_stats->qpc_hz = g_qpc_hz.load(std::memory_order_relaxed);
    out_stats->attempted = g_attempted.load(std::memory_order_relaxed);
    out_stats->recorded = g_recorded.load(std::memory_order_relaxed);
    out_stats->dropped = g_dropped.load(std::memory_order_relaxed);
    out_stats->overflow = g_overflow.load(std::memory_order_relaxed);
    out_stats->unmatched = g_unmatched.load(std::memory_order_relaxed);
    out_stats->ambiguous = g_ambiguous.load(std::memory_order_relaxed);
    out_stats->invalid = g_invalid.load(std::memory_order_relaxed);
    out_stats->sampled = g_sampled_written.load(std::memory_order_relaxed);
    out_stats->matched = g_matched.load(std::memory_order_relaxed);
    out_stats->owner_verified = g_owner_verified.load(std::memory_order_relaxed);
    out_stats->ai_owner_verified = g_ai_owner_verified.load(std::memory_order_relaxed);
    out_stats->dist_size_passed = g_dist_size_passed.load(std::memory_order_relaxed);
    out_stats->quality_certified = g_quality_certified.load(std::memory_order_relaxed);
    out_stats->applied = g_applied.load(std::memory_order_relaxed);
    out_stats->pre_provider_rejected = g_pre_provider_rejected.load(std::memory_order_relaxed);
    out_stats->ppu_direct_links = g_ppu_direct_links.load(std::memory_order_relaxed);
    out_stats->spu_img236_links = g_spu_img236_links.load(std::memory_order_relaxed);
    out_stats->provider_registered = g_provider_registered ? 1 : 0;

    for (;;) {
        const uint32_t s1 = g_last_seq.load(std::memory_order_acquire);
        if (s1 & 1u)
            continue;
        out_stats->last_role = g_last_role;
        out_stats->last_owner_id = g_last_owner_id;
        out_stats->last_owner_gen = g_last_owner_gen;
        out_stats->last_matched = g_last_matched;
        out_stats->last_ai_owner_verified = g_last_ai_owner_verified;
        out_stats->last_live_unfocused = g_last_live_unfocused;
        out_stats->last_dist_size_pass = g_last_dist_size_pass;
        out_stats->last_quality_certified = g_last_quality_certified;
        out_stats->last_applied = g_last_applied;
        const uint8_t rc = g_last_reject_code;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_last_seq.load(std::memory_order_acquire) == s1) {
            std::snprintf(out_stats->last_reject_reason,
                          sizeof(out_stats->last_reject_reason),
                          "%s", reject_reason_str(rc));
            break;
        }
    }
}
