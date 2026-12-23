/* Exercise the real executor with latches, without timing comparisons. */
#include "gt6_vspu_executor.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <xmmintrin.h>

namespace {
std::atomic<bool> entered{false}, release_leaf{false};

template<class F> bool observe(F condition)
{
    const uint64_t watchdog = gt6_v86_now_us() + 2000000u;
    do {
        if (condition()) return true;
        std::this_thread::yield();
    } while (gt6_v86_now_us() < watchdog);
    return false;
}

uint32_t leaf(const void* input, uint32_t bytes, void* output, uint32_t capacity)
{
    if ((bytes != 32u * sizeof(uint32_t) && bytes != 64u * sizeof(uint32_t)) || bytes > capacity) return 0;
    entered.store(true, std::memory_order_release);
    if (!observe([] { return release_leaf.load(std::memory_order_acquire); })) return 0;
    std::memcpy(output, input, bytes);
    _mm_setcsr(_mm_getcsr() | 0x3fu);
    return bytes;
}

struct Fixture {
    gt6_v86_pool* pool;
    ~Fixture()
    {
        release_leaf.store(true, std::memory_order_release);
        gt6_v86_destroy(pool);
    }
};

bool book(gt6_v86_pool* pool, uint64_t epoch, gt6_v86_ticket& ticket)
{
    const auto deadline = gt6_v86_now_us() + 5000000u;
    return observe([&] { return gt6_v86_book189(pool, epoch, deadline, &ticket); });
}

bool submit(gt6_v86_pool* pool, gt6_v86_ticket ticket, gt6_v86_span input, bool enabled)
{
    entered.store(false, std::memory_order_relaxed);
    release_leaf.store(false, std::memory_order_relaxed);
    return observe([&] { return (enabled ? gt6_v86_activate203 : gt6_v86_activate202)(
        pool, ticket, leaf, input, 1u, 0u); }) &&
        observe([] { return entered.load(std::memory_order_acquire); });
}

bool idle(gt6_v86_pool* pool)
{
    return observe([&] {
        gt6_v86_counters stats{};
        return gt6_v86_stats(pool, &stats) && !stats.pending && !stats.running;
    });
}

bool stats_are(gt6_v86_pool* pool, uint64_t expected)
{
    uint64_t wakes=0, direct=0;
    return gt6_v86_dispatch203_stats(pool, &wakes, &direct) && wakes==expected && direct==expected;
}

bool immutable(gt6_v86_pool* pool, uint32_t vertices, bool enabled)
{
    gt6_v86_ticket ticket{};
    uint32_t resource[64]{}, expected[64]{}, output[64]{};
    const uint32_t bytes = vertices * static_cast<uint32_t>(sizeof(uint32_t));
    for (uint32_t i=0; i<vertices; ++i) resource[i]=expected[i]=0x14480000u+i;
    const unsigned owner_fp = _mm_getcsr();
    if (!book(pool, 1u, ticket) || !submit(pool, ticket, {resource, bytes}, enabled)) return false;
    std::memset(resource, 0, sizeof resource);
    release_leaf.store(true, std::memory_order_release);
    if (!observe([&] { return gt6_v86_status(pool, ticket, 0u)==1; })) return false;
    return gt6_v86_take_leaf(pool, ticket, output, bytes)==bytes &&
           !std::memcmp(output, expected, sizeof expected) && _mm_getcsr()==owner_fp &&
           !gt6_v86_take_leaf(pool, ticket, output, bytes);
}
}

#define CHECK203(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "EXECUTOR_0203 line=%d %s\n", __LINE__, #condition); return 1; \
} } while (0)

int main()
{
    gt6_v86_config config{};
    config.workers=config.vspu=1u;
    config.sched=GT6_W86_DEADLINE;
    const Fixture fixture{gt6_v86_create(&config, 1u)};
    auto* const pool=fixture.pool;
    CHECK203(pool);
    CHECK203(immutable(pool, 32u, false) && stats_are(pool, 0u));
    CHECK203(immutable(pool, 32u, true) && stats_are(pool, 1u));
    CHECK203(immutable(pool, 64u, true) && stats_are(pool, 2u));

    gt6_v86_ticket dormant{}, busy{}, old{}, fresh{};
    gt6_v86_counters counters{};
    uint32_t input[64]{}, output[64]{};
    const gt6_v86_span span{input, sizeof(input)};
    CHECK203(book(pool, 1u, dormant));
    CHECK203(gt6_v86_stats(pool, &counters) && !counters.running && counters.pending==1u);
    CHECK203(gt6_v86_status(pool, dormant, 0u)==-1 && stats_are(pool, 2u));
    CHECK203(!gt6_v86_activate203(pool, dormant, leaf, span, UINT32_MAX, 0u));
    CHECK203(submit(pool, dormant, span, true) && stats_are(pool, 3u));
    CHECK203(book(pool, 1u, busy));
    CHECK203(!gt6_v86_activate203(pool, busy, leaf, span, 1u, 0u) && stats_are(pool, 3u));
    gt6_v86_release187(pool, busy);
    output[0]=1234u;
    CHECK203(!gt6_v86_take_leaf(pool, dormant, output, sizeof(output)) && output[0]==1234u);
    release_leaf.store(true, std::memory_order_release);
    CHECK203(idle(pool) && gt6_v86_status(pool, dormant, 0u)==-1);

    CHECK203(book(pool, 1u, old) && submit(pool, old, span, true));
    CHECK203(gt6_v86_advance(pool, 2u) && !gt6_v86_take_leaf(pool, old, output, sizeof(output)));
    release_leaf.store(true, std::memory_order_release);
    CHECK203(idle(pool) && book(pool, 2u, fresh) && fresh.generation!=old.generation);
    CHECK203(!gt6_v86_activate203(pool, old, leaf, span, 1u, 0u));
    CHECK203(submit(pool, fresh, span, true));
    release_leaf.store(true, std::memory_order_release);
    CHECK203(observe([&] { return gt6_v86_status(pool, fresh, 0u)==1; }));
    CHECK203(gt6_v86_take_leaf(pool, fresh, output, sizeof(output))==sizeof(output));
    CHECK203(!std::memcmp(output, input, sizeof output) && stats_are(pool, 5u));
    uint64_t epoch=2u, alerts=0, joined=0;
    for (unsigned i=0; i<768; ++i) {
        gt6_v86_ticket t{};
        CHECK203(book(pool,epoch,t));
        CHECK203(observe([&] { return gt6_v86_alert203(pool,t); }));
        CHECK203(!gt6_v86_alert203(pool,t));
        if (i%3u==0u) {
            CHECK203(gt6_v86_retire(pool,t));
        } else if (i%3u==1u) {
            CHECK203(gt6_v86_advance(pool,++epoch));
        } else {
            input[0]=i+1;
            CHECK203(submit(pool,t,span,true));
            release_leaf.store(true,std::memory_order_release);
            CHECK203(observe([&] { return gt6_v86_status(pool,t,0u)==1; }));
            CHECK203(gt6_v86_take_leaf(pool,t,output,sizeof(output))==sizeof(output));
            CHECK203(!std::memcmp(output,input,sizeof output));
        }
        CHECK203(!gt6_v86_alert203(pool,t) && !gt6_v86_activate203(pool,t,leaf,span,1u,0u));
    }
    CHECK203(idle(pool) && stats_are(pool,261u));
    CHECK203(gt6_v86_alert203_stats(pool,&alerts,&joined) && alerts==768u && joined<=256u);
    std::printf("EXECUTOR_0203 solo=261 direct_claims=261 deep_copy=PASS legacy=PASS "
              "dormant=PASS deadline=PASS capacity=PASS cancel=PASS epoch=PASS fp=PASS "
              "prealerts=%llu joined=%llu retained=256 cancelled=256 expired_epoch=256\n",alerts,joined);
    return 0;
}
