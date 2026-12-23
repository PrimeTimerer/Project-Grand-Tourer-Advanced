#include "gt6_vspu_executor.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "check %d: %s\n", __LINE__, #x); std::abort(); } } while (0)

namespace {
constexpr uint32_t pitch = 16;
constexpr unsigned char sentinel = 0xa5;
struct Tile { uint32_t tag, bytes, gate; };
using Output = std::array<unsigned char, 4 * pitch>;
using Sizes = std::array<uint32_t, 4>;

class Event {
    HANDLE handle_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
public:
    Event() { CHECK(handle_); }
    ~Event() { CHECK(CloseHandle(handle_)); }
    void set() { CHECK(SetEvent(handle_)); }
    void reset() { CHECK(ResetEvent(handle_)); }
    void wait() { CHECK(WaitForSingleObject(handle_, 5000) == WAIT_OBJECT_0); }
};

Event entered, proceed;

uint32_t compute(const void* input, uint32_t size, void* out, uint32_t capacity) {
    CHECK(size == sizeof(Tile));
    Tile tile;
    std::memcpy(&tile, input, sizeof tile);
    if (tile.gate) {
        entered.set();
        proceed.wait();
    }
    CHECK(tile.bytes <= capacity);
    std::memset(out, static_cast<int>(tile.tag), tile.bytes);
    return tile.bytes;
}

template<class Predicate>
void poll(Predicate done) {
    const auto limit = GetTickCount64() + 5000u;
    while (!done()) {
        CHECK(GetTickCount64() < limit);
        std::this_thread::yield();
    }
}

gt6_v86_ticket reserve(gt6_v86_pool* pool, uint64_t epoch, uint32_t count,
                       const Sizes& sizes, bool delayed = false, uint64_t duration = 60000000u) {
    std::array<Tile, 4> input{};
    std::array<gt6_v86_span, 4> spans{};
    for (uint32_t i = 0; i < count; ++i) {
        input[i] = {i + 1u, sizes[i], delayed && i == count - 1u ? 1u : 0u};
        spans[i] = {&input[i], sizeof(Tile)};
    }
    const uint64_t deadline = gt6_v86_now_us() + duration;
    gt6_v86_ticket ticket{};
    poll([&] { return gt6_v86_reserve187(pool, epoch, compute, spans.data(), count,
                                       1, deadline, 1, &ticket) != 0; });
    /* Reservation owns its input snapshot even when the last callback is gated. */
    volatile unsigned char* overwrite = reinterpret_cast<volatile unsigned char*>(input.data());
    for (std::size_t i = 0; i < sizeof input; ++i) overwrite[i] = 0;
    return ticket;
}

void ready(gt6_v86_pool* pool, gt6_v86_ticket ticket, uint32_t count) {
    poll([&] {
        bool complete = true;
        for (uint32_t i = 0; i < count; ++i) {
            const int status = gt6_v86_status(pool, ticket, i);
            CHECK(status >= 0);
            complete = complete && status == 1;
        }
        return complete;
    });
}

void reject(gt6_v86_pool* pool, gt6_v86_ticket ticket, uint32_t count, const Sizes& sizes) {
    Output out;
    out.fill(sentinel);
    const Output unchanged = out;
    CHECK(!gt6_v86_collect188(pool, ticket, out.data(), pitch, sizes.data(), count));
    CHECK(out == unchanged);
}

void finish(gt6_v86_pool* pool, gt6_v86_ticket ticket, uint32_t count, const Sizes& sizes) {
    ready(pool, ticket, count);
    Output out;
    out.fill(sentinel);
    CHECK(gt6_v86_collect188(pool, ticket, out.data(), pitch, sizes.data(), count) == 1);
    for (uint32_t i = 0; i < sizes.size(); ++i)
        for (uint32_t j = 0; j < pitch; ++j)
            CHECK(out[i * pitch + j] == (i < count && j < sizes[i] ? i + 1u : sentinel));
    CHECK(gt6_v86_status(pool, ticket, 0) == -1);
    reject(pool, ticket, count, sizes);
}
}

int main() {
    gt6_v86_config cfg{};
    cfg.workers = 1;
    cfg.vspu = 1;
    auto* pool = gt6_v86_create(&cfg, 1);
    CHECK(pool);
    const Sizes sizes{3, 7, 12, 16};
    const auto spent = reserve(pool, 1, 2, sizes);
    finish(pool, spent, 2, sizes);

    const auto valid = reserve(pool, 1, 3, sizes, true);
    entered.wait();
    CHECK(gt6_v86_status(pool, valid, 0) == 1);
    CHECK(gt6_v86_status(pool, valid, 2) == 0);
    proceed.set();
    ready(pool, valid, 3);
    reject(pool, spent, 2, sizes);
    auto invalid = valid;
    invalid.generation = 0;
    reject(pool, invalid, 3, sizes);
    invalid.generation = spent.generation;
    reject(pool, invalid, 3, sizes);
    invalid = valid;
    invalid.slot = UINT32_MAX;
    reject(pool, invalid, 3, sizes);
    reject(pool, valid, 2, sizes);
    finish(pool, valid, 3, sizes);

    const auto wrong = reserve(pool, 1, 4, sizes);
    ready(pool, wrong, 4);
    Sizes wrong_sizes = sizes;
    --wrong_sizes[3];
    reject(pool, wrong, 4, wrong_sizes);
    gt6_v86_release187(pool, wrong);
    finish(pool, reserve(pool, 1, 4, sizes), 4, sizes);

    entered.reset();
    proceed.reset();
    const auto late = reserve(pool, 1, 2, sizes, true);
    entered.wait();
    CHECK(gt6_v86_status(pool, late, 0) == 1);
    CHECK(gt6_v86_status(pool, late, 1) == 0);
    reject(pool, late, 2, sizes);
    CHECK(gt6_v86_advance(pool, 2));
    reject(pool, late, 2, sizes);
    proceed.set();
    finish(pool, reserve(pool, 2, 2, sizes), 2, sizes);
    reject(pool, late, 2, sizes);

    const auto expired = reserve(pool, 2, 2, sizes, false, 1000000u);
    ready(pool, expired, 2);
    poll([&] { return gt6_v86_status(pool, expired, 0) == -1; });
    reject(pool, expired, 2, sizes);

    gt6_v86_destroy(pool);
    std::puts("COLLECT188 TILES=2,3,4 READY=PASS NO_PARTIAL=PASS LIFETIME=PASS");
}
