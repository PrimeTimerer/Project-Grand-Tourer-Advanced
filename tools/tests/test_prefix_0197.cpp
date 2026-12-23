/* Deterministic real-pool tests. Only synthetic leaves may block. */
#include "gt6_vspu_executor.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace {
constexpr uint32_t tiles197 = 4, words197 = 2, pitch197 = 16;
constexpr uint32_t bytes197 = words197 * sizeof(uint32_t);
constexpr uint8_t sentinel197 = 0xa5;
constexpr uint32_t no_tile197 = UINT32_MAX;

struct Input197 { uint32_t index, value, short_tile; };
struct Proof197 { uint32_t value, verify; };
struct Scratch197 { uint8_t data[tiles197 * pitch197]; };

std::atomic<uint32_t> block197{no_tile197}, entered197{no_tile197};
std::atomic<bool> unblock197{true};
std::atomic<unsigned> worker_calls197[tiles197]{}, owner_calls197[tiles197]{};
thread_local bool on_owner197 = false;

void check197(bool okay, const char* message)
{
    if (okay) return;
    std::fprintf(stderr, "PREFIX197: %s\n", message);
    std::abort();
}

template<class F> bool poll197(F attempt)
{
    const auto until = gt6_v86_now_us() + 2000000u;
    do {
        if (attempt()) return true;
        std::this_thread::yield();
    } while (gt6_v86_now_us() < until);
    return false;
}

Proof197 proof197(uint32_t index, uint32_t value)
{
    return {value ^ (index * 0x9e3779b9u), (value * 16777619u) ^ index};
}

uint32_t leaf197(const void* input, uint32_t n, void* out, uint32_t capacity)
{
    Input197 value{};
    if (n != sizeof value || capacity < bytes197) return 0;
    std::memcpy(&value, input, sizeof value);
    if (value.index >= tiles197) return 0;
    auto& calls = on_owner197 ? owner_calls197 : worker_calls197;
    calls[value.index].fetch_add(1, std::memory_order_relaxed);
    if (!on_owner197 && value.index == block197.load(std::memory_order_relaxed)) {
        entered197.store(value.index, std::memory_order_release);
        check197(poll197([] { return unblock197.load(std::memory_order_acquire); }), "synthetic worker watchdog");
    }
    const Proof197 result = proof197(value.index, value.value);
    std::memcpy(out, &result, sizeof result);
    return value.index == value.short_tile ? bytes197 - 1u : bytes197;
}

uint64_t future197() { return gt6_v86_now_us() + 5000000u; }

gt6_v86_ticket book197(gt6_v86_pool* pool)
{
    gt6_v86_ticket ticket{};
    check197(poll197([&] { return gt6_v86_book189(pool, 1u, future197(), &ticket); }), "book");
    return ticket;
}

void reset197(uint32_t block)
{
    entered197.store(no_tile197, std::memory_order_relaxed);
    block197.store(block, std::memory_order_relaxed);
    unblock197.store(block == no_tile197, std::memory_order_relaxed);
    for (unsigned i = 0; i < tiles197; ++i) {
        owner_calls197[i].store(0, std::memory_order_relaxed);
        worker_calls197[i].store(0, std::memory_order_relaxed);
    }
}

void submit197(gt6_v86_pool* pool, gt6_v86_ticket ticket, uint32_t salt, uint32_t short_tile)
{
    Input197 input[tiles197]{};
    gt6_v86_span spans[tiles197]{};
    for (uint32_t i = 0; i < tiles197; ++i) {
        input[i] = {i, salt + i * 73u, short_tile};
        spans[i] = {&input[i], sizeof input[i]};
    }
    check197(poll197([&] { return gt6_v86_activate197(pool, ticket, leaf197, spans, tiles197, 1u, 0u); }),
             "activate copied group");
    /* Inputs cease to exist when this function returns. */
    for (auto& value : input) value.value = 0;
}

void blocked197(uint32_t tile)
{
    check197(poll197([&] { return entered197.load(std::memory_order_acquire) == tile; }), "worker entered requested tile");
}

void idle197(gt6_v86_pool* pool)
{
    check197(poll197([&] {
        gt6_v86_counters state{};
        return gt6_v86_stats(pool, &state) && !state.pending && !state.running;
    }), "worker or booking did not drain");
}

uint32_t collect197(gt6_v86_pool* pool, gt6_v86_ticket ticket, Scratch197& scratch,
                    const uint32_t (&expected)[tiles197])
{
    uint32_t result = 0;
    std::atomic<bool> returned{false};
    std::thread owner([&] {
        on_owner197 = true;
        result = gt6_v86_collect197(pool, ticket, scratch.data, pitch197, expected, tiles197);
        returned.store(true, std::memory_order_release);
    });
    const bool completed_before_unblock = poll197([&] { return returned.load(std::memory_order_acquire); });
    if (!completed_before_unblock) unblock197.store(true, std::memory_order_release);
    owner.join();
    check197(completed_before_unblock, "collect waited for the stalled worker");
    return result;
}

void compare197(const Scratch197& scratch, uint32_t salt)
{
    for (unsigned tile = 0; tile < tiles197; ++tile) {
        const Proof197 expected = proof197(tile, salt + tile * 73u);
        const uint8_t* bytes = scratch.data + tile * pitch197;
        check197(!std::memcmp(bytes, &expected, sizeof expected), "output did not match immutable tile");
        for (unsigned i = bytes197; i < pitch197; ++i)
            check197(bytes[i] == sentinel197, "collection clobbered scratch padding");
    }
}

constexpr uint32_t lengths197[tiles197] = {bytes197, bytes197, bytes197, bytes197};

gt6_v86_ticket partial197(gt6_v86_pool* pool, uint32_t stop_tile, uint32_t salt, bool inspect)
{
    reset197(stop_tile);
    const gt6_v86_ticket ticket = book197(pool);
    submit197(pool, ticket, salt, no_tile197);
    blocked197(stop_tile);
    Scratch197 scratch;
    std::memset(&scratch, sentinel197, sizeof scratch);
    if (inspect) {
        gt6_v86_ticket wrong = ticket;
        wrong.generation ^= UINT64_C(1) << 63;
        check197(collect197(pool, wrong, scratch, lengths197) == 0u, "wrong generation returned a prefix");
        const uint32_t bad_expected[tiles197] = {bytes197 - 1u, bytes197, bytes197, bytes197};
        check197(collect197(pool, ticket, scratch, bad_expected) == 0u, "wrong expected length consumed a prefix");
        for (const auto byte : scratch.data) check197(byte == sentinel197, "rejected prefix touched scratch");
        check197(!gt6_v86_collect188(pool, ticket, scratch.data, pitch197, lengths197, tiles197),
                 "legacy full collector accepted a prefix ticket");
    }
    check197(collect197(pool, ticket, scratch, lengths197) == stop_tile,
             "wrong worker prefix count at stalled tile");
    compare197(scratch, salt);
    for (unsigned i = 0; i < tiles197; ++i)
        check197(owner_calls197[i].load(std::memory_order_relaxed) == (i >= stop_tile),
                 "owner computed a ready tile or skipped a missing tile");
    check197(collect197(pool, ticket, scratch, lengths197) == 0u, "duplicate collect returned output");

    if (inspect) {
        const auto another = book197(pool);
        check197(another.slot != ticket.slot, "reused live worker storage");
        gt6_v86_release187(pool, another);
    }
    unblock197.store(true, std::memory_order_release);
    idle197(pool);
    for (unsigned i = 0; i < tiles197; ++i)
        check197(worker_calls197[i].load(std::memory_order_relaxed) == (i <= stop_tile),
                 "worker ran another sibling after the owner closed the ticket");
    compare197(scratch, salt);
    return ticket;
}

void missed197(gt6_v86_pool* pool, uint32_t stop_tile, uint32_t short_tile, bool cancel)
{
    reset197(stop_tile);
    const gt6_v86_ticket ticket = book197(pool);
    submit197(pool, ticket, 0x2468u, short_tile);
    blocked197(stop_tile);
    Scratch197 scratch;
    std::memset(&scratch, sentinel197, sizeof scratch);
    if (cancel) gt6_v86_release187(pool, ticket);
    check197(collect197(pool, ticket, scratch, lengths197) == 0u,
             cancel ? "cancelled ticket returned output" :
             stop_tile ? "short tile returned output" : "zero-ready ticket returned output");
    if (cancel || !stop_tile) {
        for (const auto byte : scratch.data) check197(byte == sentinel197, "miss touched scratch");
        for (auto& calls : owner_calls197)
            check197(!calls.load(std::memory_order_relaxed), "miss computed owner work");
    }
    gt6_v86_release187(pool, ticket);
    unblock197.store(true, std::memory_order_release);
    idle197(pool);
}
}

int main()
{
    gt6_v86_config cfg{};
    cfg.workers = 1;
    cfg.vspu = 1;
    auto* const pool = gt6_v86_create(&cfg, 1u);
    check197(pool != nullptr, "create");
    for (uint32_t tile = 1; tile < tiles197; ++tile)
        (void)partial197(pool, tile, 0x100u * tile, true);
    missed197(pool, 0u, no_tile197, false);
    missed197(pool, 1u, no_tile197, true);
    missed197(pool, 1u, 0u, false);
    missed197(pool, 1u, 2u, false);

    reset197(no_tile197);
    const auto full = book197(pool);
    submit197(pool, full, 0x1234u, no_tile197);
    check197(poll197([&] { return gt6_v86_status(pool, full, 0) == 1; }), "full worker completion");
    Scratch197 scratch;
    std::memset(&scratch, sentinel197, sizeof scratch);
    check197(collect197(pool, full, scratch, lengths197) == tiles197, "full worker count");
    compare197(scratch, 0x1234u);
    for (auto& calls : owner_calls197)
        check197(!calls.load(std::memory_order_relaxed), "full result computed an owner tile");
    check197(collect197(pool, full, scratch, lengths197) == 0u, "full duplicate collect");
    idle197(pool);

    unsigned reused = 0;
    auto prior = full;
    for (unsigned i = 0; i < 96u; ++i) {
        const auto latest = partial197(pool, i % 3u + 1u, i * 1009u + 5u, false);
        if (latest.slot == prior.slot) {
            check197(latest.generation != prior.generation, "reused an old generation");
            ++reused;
        }
        check197(collect197(pool, prior, scratch, lengths197) == 0u, "retired generation returned data");
        prior = latest;
    }
    check197(reused != 0, "stress did not reuse a slot");
    gt6_v86_destroy(pool);
    std::printf("PREFIX197 BLOCKED_TILES=1/2/3 ZERO_BAD_CANCEL_FULL=PASS CLOSE_REUSE=96 REUSED=%u DIFFS=0\n", reused);
    return 0;
}
