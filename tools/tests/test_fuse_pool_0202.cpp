/* The test-only switch uses the real bridge, and never reaches a worker. */
#include "gt6_wave2_0186.cpp"
#include <thread>
#include <xmmintrin.h>

extern "C" void test_fuse_arm202(int arm) { fuse202 = arm != 0; }

namespace {
std::atomic<bool> entered202{false}, resume202{false};

template<class F> bool wait202(F check)
{
    const uint64_t stop = gt6_v86_now_us() + 1000000u;
    do {
        if (check()) return true;
        std::this_thread::yield();
    } while (gt6_v86_now_us() < stop);
    return false;
}

uint32_t leaf202(const void* input, uint32_t bytes, void* out, uint32_t capacity)
{
    if (bytes != sizeof(uint32_t) || capacity < sizeof(uint32_t)) return 0;
    entered202.store(true, std::memory_order_release);
    if (!wait202([] { return resume202.load(std::memory_order_acquire); })) return 0;
    std::memcpy(out, input, bytes);
    _mm_setcsr(_mm_getcsr() | 0x3fu);
    return bytes;
}

struct Fixture202 {
    gt6_v86_pool* executor;
    ~Fixture202() {
        resume202.store(true, std::memory_order_release);
        gt6_v86_destroy(executor);
    }
};

bool launch202(gt6_v86_pool* executor, uint64_t epoch, gt6_v86_ticket& ticket, uint32_t& value)
{
    entered202.store(false, std::memory_order_relaxed);
    resume202.store(false, std::memory_order_relaxed);
    const uint64_t deadline = gt6_v86_now_us() + 3000000u;
    return wait202([&] { return gt6_v86_book189(executor, epoch, deadline, &ticket); }) &&
        wait202([&] { return gt6_v86_activate202(executor, ticket, leaf202, {&value, sizeof(value)}, 1u, 0u); }) &&
        wait202([] { return entered202.load(std::memory_order_acquire); });
}

bool idle202(gt6_v86_pool* executor)
{
    return wait202([&] {
        gt6_v86_counters stats{};
        return gt6_v86_stats(executor, &stats) && !stats.pending && !stats.running;
    });
}
}

extern "C" int test_fuse_idle202(void) { return pool && idle202(pool); }

extern "C" int test_fuse_pool202(void)
{
    gt6_v86_config config{};
    config.workers = config.vspu = 1;
    const Fixture202 test{gt6_v86_create(&config, 1u)};
    auto* const p = test.executor;
    if (!p) return 1;
    gt6_v86_ticket copied{}, busy{}, cancelled{}, epoch_old{}, epoch_new{};
    uint32_t input = 0xcafef00du, out = 0;
    const unsigned owner_fp = _mm_getcsr();
    if (!launch202(p, 1u, copied, input)) return 2;
    input = 0u;
    if (!wait202([&] { return gt6_v86_book189(p, 1u, gt6_v86_now_us() + 3000000u, &busy); })) return 3;
    if (gt6_v86_activate202(p, busy, leaf202, {&input, sizeof(input)}, 1u, 0u)) return 4;
    gt6_v86_release187(p, busy);
    resume202.store(true, std::memory_order_release);
    if (!wait202([&] { return gt6_v86_status(p, copied, 0) == 1; })) return 5;
    gt6_v86_ticket wrong = copied;
    wrong.generation ^= UINT64_C(1) << 63;
    if (gt6_v86_take_leaf(p, wrong, &out, sizeof(out)) || out ||
        gt6_v86_take_leaf(p, copied, &out, sizeof(out)) != sizeof(out) ||
        out != 0xcafef00du || gt6_v86_take_leaf(p, copied, &out, sizeof(out)) || _mm_getcsr() != owner_fp)
        return 6;

    if (!launch202(p, 1u, cancelled, input)) return 7;
    // A result may be taken once. A running callback has no result yet.
    if (gt6_v86_take_leaf(p, cancelled, &out, sizeof(out)) || out != 0xcafef00du) return 8;
    resume202.store(true, std::memory_order_release);
    if (!idle202(p) || gt6_v86_status(p, cancelled, 0) != -1) return 9;

    if (!launch202(p, 1u, epoch_old, input) || !gt6_v86_advance(p, 2u)) return 10;
    if (gt6_v86_take_leaf(p, epoch_old, &out, sizeof(out)) || out != 0xcafef00du) return 11;
    resume202.store(true, std::memory_order_release);
    if (!idle202(p) || !launch202(p, 2u, epoch_new, input) || epoch_new.generation == epoch_old.generation)
        return 12;
    resume202.store(true, std::memory_order_release);
    if (!wait202([&] { return gt6_v86_status(p, epoch_new, 0) == 1; }) ||
        gt6_v86_take_leaf(p, epoch_new, &out, sizeof(out)) != sizeof(out) || out || _mm_getcsr() != owner_fp)
        return 13;
    gt6_v86_counters stats{};
    if (!gt6_v86_stats(p, &stats) || stats.pending || stats.running || stats.accepted != 4u ||
        stats.taken != 2u || !stats.refused) return 14;
    return 0;
}
