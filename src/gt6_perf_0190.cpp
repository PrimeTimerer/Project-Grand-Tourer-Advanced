#include "gt6_perf_0190.h"
#include "rsx_live_draw.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
#if defined(_MSC_VER)
__declspec(selectany) void (*g_gt6_perf190_6688_cb)(
    int admitted, uint32_t reject_reason, uint32_t prefix_words) = nullptr;
__declspec(selectany) void (*g_gt6_perf190_25a00_cb)(
    int admitted, uint32_t reject_reason, uint32_t prefix_iters, uint32_t bytes_copied) = nullptr;
#else
__attribute__((weak)) void (*g_gt6_perf190_6688_cb)(
    int admitted, uint32_t reject_reason, uint32_t prefix_words) = nullptr;
__attribute__((weak)) void (*g_gt6_perf190_25a00_cb)(
    int admitted, uint32_t reject_reason, uint32_t prefix_iters, uint32_t bytes_copied) = nullptr;
#endif
}

namespace {

using A64 = std::atomic<uint64_t>;

constexpr unsigned kShards = 32;
constexpr unsigned kPutBuckets = 256;

struct alignas(64) S6688Stats {
    A64 count{};
    A64 admitted{};
    A64 reject[GT6_FILL_REJECT_COUNT]{};
    A64 prefix_words{};
};

struct alignas(64) S25a00Stats {
    A64 count{};
    A64 admitted{};
    A64 reject[6]{}; /* 0=ok, 1=disabled_or_count, 2=ls_watch_diag, 3=align_or_bounds, 4=overlap, 5=code_page */
    A64 prefix_iters{};
    A64 bytes_copied{};
};

struct OwnerPutStats {
    A64 matched{};
    A64 unmatched{};
    A64 invalid{};
    A64 matched_qpc_sum{};
    A64 matched_qpc_max{};
    A64 unmatched_qpc_sum{};
};

struct alignas(64) PerfShard {
    S6688Stats s6688;
    S25a00Stats s25a00;
    OwnerPutStats put[4]; /* 0=img249, 1=img236, 2=img260, 3=other */
};

struct alignas(64) SpuPutBucket {
    A64 tag{};
    std::atomic<uint32_t> image_id{};
    std::atomic<uint32_t> overlay_id{};
    std::atomic<uint32_t> pc{};
    A64 matched{};
    A64 unmatched{};
    A64 invalid{};
    A64 matched_qpc_sum{};
    A64 matched_qpc_max{};
    A64 unmatched_qpc_sum{};
};

struct alignas(64) HaltPhaseStats {
    A64 paired{};
    A64 unpaired{};
    A64 put_before_wait{};
    A64 prepark_skips{};
    A64 wait_to_put_n{};
    A64 wait_to_put_qpc{};
    A64 put_to_ret_n{};
    A64 put_to_ret_qpc{};
    A64 ret_to_read_n{};
    A64 ret_to_read_qpc{};
    A64 unchanged{};
};

PerfShard g_shards[kShards];
SpuPutBucket g_put_buckets[kPutBuckets];
HaltPhaseStats g_halt_phase;

std::atomic<int> g_active{0};
SRWLOCK g_io_lock = SRWLOCK_INIT;
FILE* g_csv_file = nullptr;
bool g_atexit_registered = false;
bool g_window_open = false;
uint64_t g_window_idx = 0;
uint64_t g_qpc_hz = 0;
uint64_t g_last_window_qpc = 0;
uint64_t g_prev_write_qpc = 0;
rsx_perf190_snapshot_t g_prev_rsx{};

PerfShard& current_shard()
{
    static std::atomic<unsigned> next_slot{0};
    static thread_local const unsigned slot =
        next_slot.fetch_add(1u, std::memory_order_relaxed) % kShards;
    return g_shards[slot];
}

uint64_t take64(A64& v)
{
    return v.exchange(0u, std::memory_order_relaxed);
}

void add64(A64& v, uint64_t delta)
{
    v.fetch_add(delta, std::memory_order_relaxed);
}

void update_max64(A64& dst, uint64_t val)
{
    uint64_t cur = dst.load(std::memory_order_relaxed);
    while (val > cur &&
           !dst.compare_exchange_weak(cur, val, std::memory_order_relaxed)) {
    }
}

uint64_t query_qpc()
{
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}

uint64_t query_qpc_hz()
{
    LARGE_INTEGER f{};
    QueryPerformanceFrequency(&f);
    return static_cast<uint64_t>(f.QuadPart);
}

uint64_t diff_u64(uint64_t cur, uint64_t prev)
{
    return cur >= prev ? (cur - prev) : 0u;
}

unsigned owner_bucket_index(uint32_t image_id, uint32_t overlay_id)
{
    const uint32_t owner =
        (overlay_id && overlay_id != UINT32_MAX) ? overlay_id : image_id;
    if (owner == 249u) return 0u;
    if (owner == 236u) return 1u;
    if (owner == 260u || owner > 255u) return 2u;
    return 3u;
}

void on_img249_6688(int admitted, uint32_t reject_reason, uint32_t prefix_words)
{
    S6688Stats& s = current_shard().s6688;
    add64(s.count, 1u);
    if (admitted) {
        add64(s.admitted, 1u);
        add64(s.reject[0], 1u);
        add64(s.prefix_words, prefix_words);
    } else {
        const uint32_t r = (reject_reason >= GT6_FILL_DISABLED && reject_reason < GT6_FILL_REJECT_COUNT)
            ? reject_reason : static_cast<uint32_t>(GT6_FILL_GUARD);
        add64(s.reject[r], 1u);
    }
}

void on_img236_25a00(
    int admitted, uint32_t reject_reason, uint32_t prefix_iters, uint32_t bytes_copied)
{
    S25a00Stats& s = current_shard().s25a00;
    add64(s.count, 1u);
    if (admitted) {
        add64(s.admitted, 1u);
        add64(s.reject[0], 1u);
        add64(s.prefix_iters, prefix_iters);
        add64(s.bytes_copied, bytes_copied);
    } else {
        const uint32_t r = (reject_reason >= 1u && reject_reason <= 5u) ? reject_reason : 1u;
        add64(s.reject[r], 1u);
    }
}

SpuPutBucket* find_or_claim_put_bucket(uint32_t image_id, uint32_t overlay_id, uint32_t pc)
{
    const uint32_t owner =
        (overlay_id && overlay_id != UINT32_MAX) ? overlay_id : image_id;
    const uint64_t tag =
        (UINT64_C(1) << 63) |
        (static_cast<uint64_t>(owner & 0x7FFFFFFFu) << 32) |
        static_cast<uint64_t>(pc);
    const unsigned start = static_cast<unsigned>((tag ^ (tag >> 32)) * 2654435761u) % kPutBuckets;
    for (unsigned probe = 0; probe < kPutBuckets; ++probe) {
        SpuPutBucket& b = g_put_buckets[(start + probe) % kPutBuckets];
        uint64_t cur = b.tag.load(std::memory_order_acquire);
        if (cur == tag) return &b;
        if (cur == 0u) {
            uint64_t expected = 0u;
            if (b.tag.compare_exchange_strong(
                    expected, tag, std::memory_order_acq_rel, std::memory_order_acquire)) {
                b.image_id.store(image_id, std::memory_order_relaxed);
                b.overlay_id.store(overlay_id, std::memory_order_relaxed);
                b.pc.store(pc, std::memory_order_relaxed);
                return &b;
            }
            if (expected == tag) return &b;
        }
    }
    return nullptr;
}

void write_csv_header(FILE* fp)
{
    std::fputs(
        "window_idx,qpc_start,qpc_end,qpc_hz,window_ms,flips,busy_us,halt_us,"
        "halt_k1_n,halt_k1_us,halt_k2_n,halt_k2_us,halt_k2_to,halt_k2_put_ovl,"
        "present_count,pull_requests,pull_admit_bypass,pull_direct_uploads,"
        "pull_staged_uploads,pull_witness_copies,pull_reuses,pull_span_count,"
        "pull_draw_vb_bytes,pull_committed_vb_bytes,vb_ring_advance_bytes,"
        "ib_ring_advance_bytes,pull_verify_bytes,pull_witness_copy_bytes,"
        "flush_present,flush_guest_ref,flush_vertex_ring,flush_vconst_ring,"
        "flush_retire,flush_movie,flush_movie_present,flush_readback,"
        "flush_pconst_ring,flush_desc_ring,flush_shutdown,flush_resize,"
        "upload_resets,fence_waits,fence_wait_us,ring_wait_count,ring_wait_us,"
        "slab_draws,slab_subblocks_span,slab_subblocks_visited,"
        "slab_subblocks_skipped,slab_subblocks_converted,"
        "tex_draws,tex_active_slots,tex_set_hits,tex_set_misses,"
        "tex_epoch_reads,tex_unit_visits,tex_unit_hits,tex_slow_binds,"
        "vs_compiles,ps_compiles,pso_creates,pso_value_hits,"
        "s6688_count,s6688_admitted,s6688_rej_disabled,s6688_rej_guard,"
        "s6688_rej_align_count,s6688_rej_code_page,s6688_prefix_words,"
        "s25a00_count,s25a00_admitted,s25a00_rej_disabled_count,"
        "s25a00_rej_ls_watch_diag,s25a00_rej_align_bounds,s25a00_rej_overlap,"
        "s25a00_rej_code_page,s25a00_prefix_iters,s25a00_bytes_copied,"
        "spu_put_matched,spu_put_unmatched,spu_put_invalid,"
        "spu_put_matched_qpc_sum,spu_put_matched_qpc_max,spu_put_unmatched_qpc_sum,"
        "spu_put_249_matched,spu_put_249_unmatched,spu_put_249_qpc_sum,"
        "spu_put_236_matched,spu_put_236_unmatched,spu_put_236_qpc_sum,"
        "spu_put_260_matched,spu_put_260_unmatched,spu_put_260_qpc_sum,"
        "spu_put_other_matched,spu_put_other_unmatched,spu_put_other_qpc_sum,"
        "spu_put_buckets_active,"
        "hp_paired,hp_unpaired,hp_put_before_wait,hp_prepark_skips,"
        "hp_wait_to_put_n,hp_wait_to_put_qpc,hp_put_to_ret_n,hp_put_to_ret_qpc,"
        "hp_ret_to_read_n,hp_ret_to_read_qpc,hp_unchanged,"
        "perf190_flush_qpc,s6688_rej_short_count,s6688_rej_unaligned,s6688_rej_bounds\n",
        fp);
}

void flush_window_locked(
    uint64_t qpc_start,
    uint64_t qpc_end,
    uint64_t qpc_hz,
    uint32_t flips,
    uint64_t busy_us,
    uint64_t halt_us,
    uint64_t halt_k1_n,
    uint64_t halt_k1_us,
    uint64_t halt_k2_n,
    uint64_t halt_k2_us,
    uint64_t halt_k2_to,
    uint64_t halt_k2_put_ovl)
{
    if (!g_csv_file) return;

    const uint64_t t0 = query_qpc();
    const uint64_t hz = qpc_hz ? qpc_hz : (g_qpc_hz ? g_qpc_hz : query_qpc_hz());
    const double window_ms = (hz && qpc_end >= qpc_start)
        ? (static_cast<double>(qpc_end - qpc_start) * 1000.0 / static_cast<double>(hz))
        : 0.0;

    rsx_perf190_snapshot_t cur{};
    rsx_live_draw_perf190_snapshot(&cur);

    rsx_perf190_snapshot_t d{};
    d.present_count = diff_u64(cur.present_count, g_prev_rsx.present_count);
    d.pull_requests = diff_u64(cur.pull_requests, g_prev_rsx.pull_requests);
    d.pull_admit_bypass = diff_u64(cur.pull_admit_bypass, g_prev_rsx.pull_admit_bypass);
    d.pull_direct_uploads = diff_u64(cur.pull_direct_uploads, g_prev_rsx.pull_direct_uploads);
    d.pull_staged_uploads = diff_u64(cur.pull_staged_uploads, g_prev_rsx.pull_staged_uploads);
    d.pull_witness_copies = diff_u64(cur.pull_witness_copies, g_prev_rsx.pull_witness_copies);
    d.pull_reuses = diff_u64(cur.pull_reuses, g_prev_rsx.pull_reuses);
    d.pull_span_count = diff_u64(cur.pull_span_count, g_prev_rsx.pull_span_count);
    d.pull_draw_vb_bytes = diff_u64(cur.pull_draw_vb_bytes, g_prev_rsx.pull_draw_vb_bytes);
    d.pull_committed_vb_bytes = diff_u64(cur.pull_committed_vb_bytes, g_prev_rsx.pull_committed_vb_bytes);
    d.vb_ring_advance_bytes = diff_u64(cur.vb_ring_advance_bytes, g_prev_rsx.vb_ring_advance_bytes);
    d.ib_ring_advance_bytes = diff_u64(cur.ib_ring_advance_bytes, g_prev_rsx.ib_ring_advance_bytes);
    d.pull_verify_bytes = diff_u64(cur.pull_verify_bytes, g_prev_rsx.pull_verify_bytes);
    d.pull_witness_copy_bytes = diff_u64(cur.pull_witness_copy_bytes, g_prev_rsx.pull_witness_copy_bytes);
    for (unsigned i = 0; i < 12u; ++i)
        d.flush_reason[i] = diff_u64(cur.flush_reason[i], g_prev_rsx.flush_reason[i]);
    d.upload_resets = diff_u64(cur.upload_resets, g_prev_rsx.upload_resets);
    d.fence_waits = diff_u64(cur.fence_waits, g_prev_rsx.fence_waits);
    d.fence_wait_us = diff_u64(cur.fence_wait_us, g_prev_rsx.fence_wait_us);
    d.ring_wait_count = diff_u64(cur.ring_wait_count, g_prev_rsx.ring_wait_count);
    d.ring_wait_us = diff_u64(cur.ring_wait_us, g_prev_rsx.ring_wait_us);
    d.slab_draws = diff_u64(cur.slab_draws, g_prev_rsx.slab_draws);
    d.slab_subblocks_span = diff_u64(cur.slab_subblocks_span, g_prev_rsx.slab_subblocks_span);
    d.slab_subblocks_visited = diff_u64(cur.slab_subblocks_visited, g_prev_rsx.slab_subblocks_visited);
    d.slab_subblocks_skipped = diff_u64(cur.slab_subblocks_skipped, g_prev_rsx.slab_subblocks_skipped);
    d.slab_subblocks_converted = diff_u64(cur.slab_subblocks_converted, g_prev_rsx.slab_subblocks_converted);
    d.tex_draws = diff_u64(cur.tex_draws, g_prev_rsx.tex_draws);
    d.tex_active_slots = diff_u64(cur.tex_active_slots, g_prev_rsx.tex_active_slots);
    d.tex_set_hits = diff_u64(cur.tex_set_hits, g_prev_rsx.tex_set_hits);
    d.tex_set_misses = diff_u64(cur.tex_set_misses, g_prev_rsx.tex_set_misses);
    d.tex_epoch_reads = diff_u64(cur.tex_epoch_reads, g_prev_rsx.tex_epoch_reads);
    d.tex_unit_visits = diff_u64(cur.tex_unit_visits, g_prev_rsx.tex_unit_visits);
    d.tex_unit_hits = diff_u64(cur.tex_unit_hits, g_prev_rsx.tex_unit_hits);
    d.tex_slow_binds = diff_u64(cur.tex_slow_binds, g_prev_rsx.tex_slow_binds);
    d.vs_compiles = diff_u64(cur.vs_compiles, g_prev_rsx.vs_compiles);
    d.ps_compiles = diff_u64(cur.ps_compiles, g_prev_rsx.ps_compiles);
    d.pso_creates = diff_u64(cur.pso_creates, g_prev_rsx.pso_creates);
    d.pso_value_hits = diff_u64(cur.pso_value_hits, g_prev_rsx.pso_value_hits);
    g_prev_rsx = cur;

    uint64_t s6688_count = 0, s6688_adm = 0, s6688_rej[GT6_FILL_REJECT_COUNT]{}, s6688_words = 0;
    uint64_t s25a00_count = 0, s25a00_adm = 0, s25a00_rej[6]{}, s25a00_iters = 0, s25a00_bytes = 0;
    uint64_t put_matched = 0, put_unmatched = 0, put_invalid = 0;
    uint64_t put_mqpc = 0, put_mqpc_max = 0, put_uqpc = 0;
    uint64_t owner_m[4]{}, owner_u[4]{}, owner_q[4]{};

    for (unsigned s = 0; s < kShards; ++s) {
        PerfShard& sh = g_shards[s];
        s6688_count += take64(sh.s6688.count);
        s6688_adm += take64(sh.s6688.admitted);
        for (unsigned i = 0; i < GT6_FILL_REJECT_COUNT; ++i) s6688_rej[i] += take64(sh.s6688.reject[i]);
        s6688_words += take64(sh.s6688.prefix_words);

        s25a00_count += take64(sh.s25a00.count);
        s25a00_adm += take64(sh.s25a00.admitted);
        for (unsigned i = 0; i < 6u; ++i) s25a00_rej[i] += take64(sh.s25a00.reject[i]);
        s25a00_iters += take64(sh.s25a00.prefix_iters);
        s25a00_bytes += take64(sh.s25a00.bytes_copied);

        for (unsigned b = 0; b < 4u; ++b) {
            const uint64_t m = take64(sh.put[b].matched);
            const uint64_t u = take64(sh.put[b].unmatched);
            const uint64_t inv = take64(sh.put[b].invalid);
            const uint64_t mq = take64(sh.put[b].matched_qpc_sum);
            const uint64_t m_max = take64(sh.put[b].matched_qpc_max);
            const uint64_t uq = take64(sh.put[b].unmatched_qpc_sum);
            owner_m[b] += m;
            owner_u[b] += u;
            owner_q[b] += mq;
            put_matched += m;
            put_unmatched += u;
            put_invalid += inv;
            put_mqpc += mq;
            if (m_max > put_mqpc_max) put_mqpc_max = m_max;
            put_uqpc += uq;
        }
    }

    uint64_t buckets_active = 0;
    for (unsigned i = 0; i < kPutBuckets; ++i) {
        if (g_put_buckets[i].tag.load(std::memory_order_relaxed) != 0u) {
            const uint64_t m = take64(g_put_buckets[i].matched);
            const uint64_t u = take64(g_put_buckets[i].unmatched);
            const uint64_t inv = take64(g_put_buckets[i].invalid);
            (void)take64(g_put_buckets[i].matched_qpc_sum);
            (void)take64(g_put_buckets[i].matched_qpc_max);
            (void)take64(g_put_buckets[i].unmatched_qpc_sum);
            if (m || u || inv) ++buckets_active;
        }
    }

    const uint64_t hp_paired = take64(g_halt_phase.paired);
    const uint64_t hp_unpaired = take64(g_halt_phase.unpaired);
    const uint64_t hp_pbw = take64(g_halt_phase.put_before_wait);
    const uint64_t hp_prepark = take64(g_halt_phase.prepark_skips);
    const uint64_t hp_wtp_n = take64(g_halt_phase.wait_to_put_n);
    const uint64_t hp_wtp_q = take64(g_halt_phase.wait_to_put_qpc);
    const uint64_t hp_ptr_n = take64(g_halt_phase.put_to_ret_n);
    const uint64_t hp_ptr_q = take64(g_halt_phase.put_to_ret_qpc);
    const uint64_t hp_rtr_n = take64(g_halt_phase.ret_to_read_n);
    const uint64_t hp_rtr_q = take64(g_halt_phase.ret_to_read_qpc);
    const uint64_t hp_unchanged = take64(g_halt_phase.unchanged);

    const uint64_t idx = g_window_idx++;
    const uint64_t t1 = query_qpc();
    const uint64_t flush_qpc = (t1 >= t0 ? (t1 - t0) : 0u) + g_prev_write_qpc;

    char buf[4096];
    const int n = std::snprintf(
        buf, sizeof(buf),
        "%llu,%llu,%llu,%llu,%.4f,%u,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,"
        "%llu,%llu,%llu,%llu\n",
        static_cast<unsigned long long>(idx),
        static_cast<unsigned long long>(qpc_start),
        static_cast<unsigned long long>(qpc_end),
        static_cast<unsigned long long>(hz),
        window_ms,
        static_cast<unsigned>(flips),
        static_cast<unsigned long long>(busy_us),
        static_cast<unsigned long long>(halt_us),
        static_cast<unsigned long long>(halt_k1_n),
        static_cast<unsigned long long>(halt_k1_us),
        static_cast<unsigned long long>(halt_k2_n),
        static_cast<unsigned long long>(halt_k2_us),
        static_cast<unsigned long long>(halt_k2_to),
        static_cast<unsigned long long>(halt_k2_put_ovl),
        static_cast<unsigned long long>(d.present_count),
        static_cast<unsigned long long>(d.pull_requests),
        static_cast<unsigned long long>(d.pull_admit_bypass),
        static_cast<unsigned long long>(d.pull_direct_uploads),
        static_cast<unsigned long long>(d.pull_staged_uploads),
        static_cast<unsigned long long>(d.pull_witness_copies),
        static_cast<unsigned long long>(d.pull_reuses),
        static_cast<unsigned long long>(d.pull_span_count),
        static_cast<unsigned long long>(d.pull_draw_vb_bytes),
        static_cast<unsigned long long>(d.pull_committed_vb_bytes),
        static_cast<unsigned long long>(d.vb_ring_advance_bytes),
        static_cast<unsigned long long>(d.ib_ring_advance_bytes),
        static_cast<unsigned long long>(d.pull_verify_bytes),
        static_cast<unsigned long long>(d.pull_witness_copy_bytes),
        static_cast<unsigned long long>(d.flush_reason[0]),
        static_cast<unsigned long long>(d.flush_reason[1]),
        static_cast<unsigned long long>(d.flush_reason[2]),
        static_cast<unsigned long long>(d.flush_reason[3]),
        static_cast<unsigned long long>(d.flush_reason[4]),
        static_cast<unsigned long long>(d.flush_reason[5]),
        static_cast<unsigned long long>(d.flush_reason[6]),
        static_cast<unsigned long long>(d.flush_reason[7]),
        static_cast<unsigned long long>(d.flush_reason[8]),
        static_cast<unsigned long long>(d.flush_reason[9]),
        static_cast<unsigned long long>(d.flush_reason[10]),
        static_cast<unsigned long long>(d.flush_reason[11]),
        static_cast<unsigned long long>(d.upload_resets),
        static_cast<unsigned long long>(d.fence_waits),
        static_cast<unsigned long long>(d.fence_wait_us),
        static_cast<unsigned long long>(d.ring_wait_count),
        static_cast<unsigned long long>(d.ring_wait_us),
        static_cast<unsigned long long>(d.slab_draws),
        static_cast<unsigned long long>(d.slab_subblocks_span),
        static_cast<unsigned long long>(d.slab_subblocks_visited),
        static_cast<unsigned long long>(d.slab_subblocks_skipped),
        static_cast<unsigned long long>(d.slab_subblocks_converted),
        static_cast<unsigned long long>(d.tex_draws),
        static_cast<unsigned long long>(d.tex_active_slots),
        static_cast<unsigned long long>(d.tex_set_hits),
        static_cast<unsigned long long>(d.tex_set_misses),
        static_cast<unsigned long long>(d.tex_epoch_reads),
        static_cast<unsigned long long>(d.tex_unit_visits),
        static_cast<unsigned long long>(d.tex_unit_hits),
        static_cast<unsigned long long>(d.tex_slow_binds),
        static_cast<unsigned long long>(d.vs_compiles),
        static_cast<unsigned long long>(d.ps_compiles),
        static_cast<unsigned long long>(d.pso_creates),
        static_cast<unsigned long long>(d.pso_value_hits),
        static_cast<unsigned long long>(s6688_count),
        static_cast<unsigned long long>(s6688_adm),
        static_cast<unsigned long long>(s6688_rej[GT6_FILL_DISABLED]),
        static_cast<unsigned long long>(s6688_rej[GT6_FILL_GUARD]),
        static_cast<unsigned long long>(s6688_rej[GT6_FILL_UNALIGNED] +
            s6688_rej[GT6_FILL_BOUNDS] + s6688_rej[GT6_FILL_SHORT_COUNT]),
        static_cast<unsigned long long>(s6688_rej[GT6_FILL_CODE_PAGE]),
        static_cast<unsigned long long>(s6688_words),
        static_cast<unsigned long long>(s25a00_count),
        static_cast<unsigned long long>(s25a00_adm),
        static_cast<unsigned long long>(s25a00_rej[1]),
        static_cast<unsigned long long>(s25a00_rej[2]),
        static_cast<unsigned long long>(s25a00_rej[3]),
        static_cast<unsigned long long>(s25a00_rej[4]),
        static_cast<unsigned long long>(s25a00_rej[5]),
        static_cast<unsigned long long>(s25a00_iters),
        static_cast<unsigned long long>(s25a00_bytes),
        static_cast<unsigned long long>(put_matched),
        static_cast<unsigned long long>(put_unmatched),
        static_cast<unsigned long long>(put_invalid),
        static_cast<unsigned long long>(put_mqpc),
        static_cast<unsigned long long>(put_mqpc_max),
        static_cast<unsigned long long>(put_uqpc),
        static_cast<unsigned long long>(owner_m[0]),
        static_cast<unsigned long long>(owner_u[0]),
        static_cast<unsigned long long>(owner_q[0]),
        static_cast<unsigned long long>(owner_m[1]),
        static_cast<unsigned long long>(owner_u[1]),
        static_cast<unsigned long long>(owner_q[1]),
        static_cast<unsigned long long>(owner_m[2]),
        static_cast<unsigned long long>(owner_u[2]),
        static_cast<unsigned long long>(owner_q[2]),
        static_cast<unsigned long long>(owner_m[3]),
        static_cast<unsigned long long>(owner_u[3]),
        static_cast<unsigned long long>(owner_q[3]),
        static_cast<unsigned long long>(buckets_active),
        static_cast<unsigned long long>(hp_paired),
        static_cast<unsigned long long>(hp_unpaired),
        static_cast<unsigned long long>(hp_pbw),
        static_cast<unsigned long long>(hp_prepark),
        static_cast<unsigned long long>(hp_wtp_n),
        static_cast<unsigned long long>(hp_wtp_q),
        static_cast<unsigned long long>(hp_ptr_n),
        static_cast<unsigned long long>(hp_ptr_q),
        static_cast<unsigned long long>(hp_rtr_n),
        static_cast<unsigned long long>(hp_rtr_q),
        static_cast<unsigned long long>(hp_unchanged),
        static_cast<unsigned long long>(flush_qpc),
        static_cast<unsigned long long>(s6688_rej[GT6_FILL_SHORT_COUNT]),
        static_cast<unsigned long long>(s6688_rej[GT6_FILL_UNALIGNED]),
        static_cast<unsigned long long>(s6688_rej[GT6_FILL_BOUNDS]));

    if (n > 0 && static_cast<size_t>(n) < sizeof(buf)) {
        std::fwrite(buf, 1u, static_cast<size_t>(n), g_csv_file);
        std::fflush(g_csv_file);
    }
    const uint64_t t2 = query_qpc();
    g_prev_write_qpc = t2 >= t1 ? (t2 - t1) : 0u;
    g_last_window_qpc = qpc_end;
    g_window_open = true;
}

} /* namespace */

extern "C" void gt6_perf190_init(void)
{
    AcquireSRWLockExclusive(&g_io_lock);
    if (g_csv_file) {
        ReleaseSRWLockExclusive(&g_io_lock);
        return;
    }
    char out_path[1024]{};
    const DWORD len = GetEnvironmentVariableA(
        "GT6_PERF_0190_OUT", out_path, static_cast<DWORD>(sizeof(out_path)));
    if (len == 0u || len >= sizeof(out_path) || out_path[0] == '\0') {
        ReleaseSRWLockExclusive(&g_io_lock);
        return;
    }

    FILE* fp = nullptr;
    if (fopen_s(&fp, out_path, "wb") != 0 || !fp) {
        std::fprintf(stderr, "[perf-0190] failed to open '%s'\n", out_path);
        ReleaseSRWLockExclusive(&g_io_lock);
        return;
    }
    std::setvbuf(fp, nullptr, _IOFBF, 65536u);
    write_csv_header(fp);
    std::fflush(fp);

    g_csv_file = fp;
    g_qpc_hz = query_qpc_hz();
    g_last_window_qpc = query_qpc();
    g_prev_write_qpc = 0u;
    g_window_idx = 0u;
    g_window_open = true;
    rsx_live_draw_perf190_snapshot(&g_prev_rsx);

    __atomic_store_n(&g_gt6_perf190_6688_cb, on_img249_6688, __ATOMIC_RELEASE);
    __atomic_store_n(&g_gt6_perf190_25a00_cb, on_img236_25a00, __ATOMIC_RELEASE);
    g_active.store(1, std::memory_order_release);

    if (!g_atexit_registered) {
        g_atexit_registered = true;
        std::atexit(gt6_perf190_shutdown);
    }
    ReleaseSRWLockExclusive(&g_io_lock);
}

extern "C" void gt6_perf190_window(
    uint64_t qpc_start,
    uint64_t qpc_end,
    uint64_t qpc_hz,
    uint32_t flips,
    uint64_t busy_us,
    uint64_t halt_us,
    uint64_t halt_k1_n,
    uint64_t halt_k1_us,
    uint64_t halt_k2_n,
    uint64_t halt_k2_us,
    uint64_t halt_k2_to,
    uint64_t halt_k2_put_ovl)
{
    if (!g_active.load(std::memory_order_acquire)) return;
    AcquireSRWLockExclusive(&g_io_lock);
    flush_window_locked(
        qpc_start, qpc_end, qpc_hz, flips, busy_us, halt_us,
        halt_k1_n, halt_k1_us, halt_k2_n, halt_k2_us,
        halt_k2_to, halt_k2_put_ovl);
    ReleaseSRWLockExclusive(&g_io_lock);
}

extern "C" void gt6_perf190_note_spu_job_put(
    uint32_t image_id,
    uint32_t overlay_id,
    uint32_t pc,
    uint64_t job_start_qpc,
    uint64_t put_qpc,
    int matched)
{
    if (!g_active.load(std::memory_order_relaxed)) return;

    PerfShard& sh = current_shard();
    OwnerPutStats& os = sh.put[owner_bucket_index(image_id, overlay_id)];
    SpuPutBucket* b = find_or_claim_put_bucket(image_id, overlay_id, pc);

    if (matched < 0 || put_qpc == 0u ||
        (matched > 0 && (job_start_qpc == 0u || put_qpc < job_start_qpc)) ||
        (matched == 0 && job_start_qpc != 0u && put_qpc < job_start_qpc)) {
        add64(os.invalid, 1u);
        if (b) add64(b->invalid, 1u);
        return;
    }

    if (matched > 0) {
        const uint64_t delta = put_qpc - job_start_qpc;
        add64(os.matched, 1u);
        add64(os.matched_qpc_sum, delta);
        update_max64(os.matched_qpc_max, delta);
        if (b) {
            add64(b->matched, 1u);
            add64(b->matched_qpc_sum, delta);
            update_max64(b->matched_qpc_max, delta);
        }
        return;
    }

    const uint64_t delta = job_start_qpc ? (put_qpc - job_start_qpc) : 0u;
    add64(os.unmatched, 1u);
    if (delta) add64(os.unmatched_qpc_sum, delta);
    if (b) {
        add64(b->unmatched, 1u);
        if (delta) add64(b->unmatched_qpc_sum, delta);
    }
}

extern "C" void gt6_perf190_note_halt_phase(
    uint64_t paired,
    uint64_t unpaired,
    uint64_t put_before_wait,
    uint64_t prepark_skips,
    uint64_t wait_to_put_n,
    uint64_t wait_to_put_qpc,
    uint64_t put_to_ret_n,
    uint64_t put_to_ret_qpc,
    uint64_t ret_to_read_n,
    uint64_t ret_to_read_qpc,
    uint64_t unchanged)
{
    if (!g_active.load(std::memory_order_relaxed)) return;
    if (paired) add64(g_halt_phase.paired, paired);
    if (unpaired) add64(g_halt_phase.unpaired, unpaired);
    if (put_before_wait) add64(g_halt_phase.put_before_wait, put_before_wait);
    if (prepark_skips) add64(g_halt_phase.prepark_skips, prepark_skips);
    if (wait_to_put_n) add64(g_halt_phase.wait_to_put_n, wait_to_put_n);
    if (wait_to_put_qpc) add64(g_halt_phase.wait_to_put_qpc, wait_to_put_qpc);
    if (put_to_ret_n) add64(g_halt_phase.put_to_ret_n, put_to_ret_n);
    if (put_to_ret_qpc) add64(g_halt_phase.put_to_ret_qpc, put_to_ret_qpc);
    if (ret_to_read_n) add64(g_halt_phase.ret_to_read_n, ret_to_read_n);
    if (ret_to_read_qpc) add64(g_halt_phase.ret_to_read_qpc, ret_to_read_qpc);
    if (unchanged) add64(g_halt_phase.unchanged, unchanged);
}

extern "C" void gt6_perf190_shutdown(void)
{
    g_active.store(0, std::memory_order_release);
    __atomic_store_n(&g_gt6_perf190_6688_cb, nullptr, __ATOMIC_RELEASE);
    __atomic_store_n(&g_gt6_perf190_25a00_cb, nullptr, __ATOMIC_RELEASE);

    AcquireSRWLockExclusive(&g_io_lock);
    if (g_csv_file) {
        if (g_window_open) {
            const uint64_t end_qpc = query_qpc();
            const uint64_t start_qpc =
                (g_last_window_qpc && end_qpc >= g_last_window_qpc)
                    ? g_last_window_qpc
                    : end_qpc;
            flush_window_locked(
                start_qpc, end_qpc, g_qpc_hz,
                0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
            g_window_open = false;
        }
        std::fflush(g_csv_file);
        std::fclose(g_csv_file);
        g_csv_file = nullptr;
    }
    ReleaseSRWLockExclusive(&g_io_lock);
}
