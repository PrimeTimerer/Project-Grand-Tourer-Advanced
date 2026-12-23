/* Run the production bridge with private owner LS and the real executor. */
#include "gt6_wave2_0186.cpp"
#include <algorithm>
#include <cinttypes>
#include <thread>

extern "C" {
void test_pipe_init205(void);
void test_pipe_prepare205(unsigned, unsigned);
int test_pipe_owner205(unsigned, unsigned, unsigned);
unsigned test_pipe_compare205(unsigned, uint64_t*);
void test_pipe_stats205(uint64_t[8]);
}

namespace {
#define REQUIRE205(cond) do { if (!(cond)) { \
    std::fprintf(stderr, "PIPE205 failure %d: %s\n", __LINE__, #cond); std::abort(); \
} } while (0)

struct Arm205 {
    uint64_t cycles{}, wall{}, pipe[8]{};
    gt6_v86_group205 group{};
    gt6_v86_queue204 queue{};
};

void settle205()
{
    const uint64_t deadline = gt6_v86_now_us() + 250000u;
    do {
        gt6_v86_counters state205{};
        REQUIRE205(gt6_v86_stats(pool, &state205));
        if (!state205.running) {
            if (!state205.pending) return;
            gt6_v86_ticket reap{};
            if (gt6_v86_book189(pool, 1u, gt6_v86_now_us() + 2000u, &reap))
                gt6_v86_release187(pool, reap);
        }
        std::this_thread::yield();
    } while (gt6_v86_now_us() < deadline);
    REQUIRE205(false);
}

Arm205 run205(unsigned arm, unsigned mode, unsigned count, bool measure)
{
    const unsigned selected = arm ? mode : 0u;
    job_state.store(selected, std::memory_order_relaxed);
    upper_state.store(selected, std::memory_order_relaxed);
    batch_state.store(selected, std::memory_order_relaxed);
    gt6_v86_group205 group_before{};
    gt6_v86_queue204 queue_before{};
    uint64_t before[8]{};
    REQUIRE205(gt6_v86_group_stats205(pool, &group_before));
    REQUIRE205(gt6_v86_queue_stats204(pool, &queue_before));
    test_pipe_stats205(before);

    std::atomic<unsigned> ready{0};
    std::atomic<bool> go{false};
    struct Owner205 { ULONG64 cycles; LONGLONG first, last; } owners[2]{};
    auto run_owner = [&](unsigned owner) {
        ready.fetch_add(1u, std::memory_order_release);
        while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
        const HANDLE thread = GetCurrentThread();
        ULONG64 c0{}, c1{};
        LARGE_INTEGER q0{}, q1{};
        if (measure) REQUIRE205(QueryPerformanceCounter(&q0) && QueryThreadCycleTime(thread, &c0));
        REQUIRE205(test_pipe_owner205(arm, owner, count));
        if (measure) {
            REQUIRE205(QueryThreadCycleTime(thread, &c1) && QueryPerformanceCounter(&q1));
            owners[owner] = {c1-c0, q0.QuadPart, q1.QuadPart};
        }
    };
    std::thread first(run_owner, 0u), second(run_owner, 1u);
    while (ready.load(std::memory_order_acquire) != 2u) std::this_thread::yield();
    go.store(true, std::memory_order_release);
    first.join();
    second.join();
    settle205();

    Arm205 result{};
    result.cycles = owners[0].cycles + owners[1].cycles;
    result.wall = static_cast<uint64_t>(std::max(owners[0].last, owners[1].last) -
                                        std::min(owners[0].first, owners[1].first));
    test_pipe_stats205(result.pipe);
    for (unsigned i = 0; i < 8; ++i) result.pipe[i] -= before[i];
    REQUIRE205(gt6_v86_group_stats205(pool, &result.group));
    result.group.pairs -= group_before.pairs;
    result.group.combined -= group_before.combined;
    result.group.early_taken -= group_before.early_taken;
    result.group.yielded -= group_before.yielded;
    result.group.skipped -= group_before.skipped;
    result.group.refused -= group_before.refused;
    REQUIRE205(gt6_v86_queue_stats204(pool, &result.queue));
    result.queue.posted -= queue_before.posted;
    result.queue.claimed -= queue_before.claimed;

    const auto* p = result.pipe;
    REQUIRE205(p[0]+p[1] == p[2]+p[3]+p[4]+p[5]+p[6]);
    REQUIRE205(!p[4] && !p[6]);
    REQUIRE205(arm ? (p[0] && p[1]) : !(p[0]+p[1]+result.queue.posted+result.group.pairs));
    REQUIRE205(result.queue.posted == p[0]+p[1]-p[2] && (!arm || result.queue.posted));
    REQUIRE205(p[3] <= result.queue.claimed && result.queue.claimed <= result.queue.posted);
    return result;
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const bool measure = !std::strcmp(argv[1], "--bench-pipe205");
    const unsigned mode = !std::strcmp(argv[1], "--shadow") ? 2u : 1u;
    if (!measure && mode != 2u && std::strcmp(argv[1], "--check")) return 2;
    REQUIRE205(!_putenv_s("GT6_JOB_PIPE_0204", mode == 2u ? "2" : "1") &&
               !_putenv_s("GT6_JOB_GROUP_0205", "1") &&
               !_putenv_s("GT6_BODY_LOCAL_0204", "1") &&
               !_putenv_s("GT6_JOB_BOOK_0201", "1") &&
               !_putenv_s("GT6_JOB_STANDBY_0204", "0") &&
               !_putenv_s("GT6_JOB_PREWAKE_0203", "0") &&
               !_putenv_s("GT6_UPPER_BACKOFF_0188", "0") &&
               !_putenv_s("GT6_VH_WORKERS", "1") &&
               !_putenv_s("GT6_VH_SCHED", "1") &&
               !_putenv_s("GT6_VH_VERIFY", "0") &&
               !_putenv_s("GT6_VH_TRACE", "0"));
    test_pipe_init205();
    gt6_wave2_start();
    REQUIRE205(pool && group205 && batch204);
    LARGE_INTEGER hz{};
    if (measure) REQUIRE205(QueryPerformanceFrequency(&hz));
    const ULONGLONG deadline = GetTickCount64() + 9000u;
    const unsigned count = measure ? 51u : 34u;
    for (unsigned pair = 0; pair < (measure ? 4u : 1u); ++pair) {
        const unsigned first = pair & 1u;
        test_pipe_prepare205(0, count);
        test_pipe_prepare205(1, count);
        Arm205 s[2];
        s[first] = run205(first, mode, count, measure);
        s[first^1u] = run205(first^1u, mode, count, measure);
        uint64_t vertices{};
        REQUIRE205(test_pipe_compare205(count, &vertices) == 0);
        if (measure) REQUIRE205(GetTickCount64() < deadline);
        const auto& b = s[1];
        std::printf("PAIR=%u ORDER=%s MODE=%u OWNERS=2 CASES=%u VERTICES=%" PRIu64
                    " A_CYCLES=%" PRIu64 " B_CYCLES=%" PRIu64 " A_WALL=%" PRIu64
                    " B_WALL=%" PRIu64 " HZ=%" PRIu64 " ATTEMPT_13220=%" PRIu64
                    " ATTEMPT_13790=%" PRIu64 " POSTED=%" PRIu64 " CLAIMED=%" PRIu64
                    " TAKEN=%" PRIu64 " CANCEL=%" PRIu64 " LATE=%" PRIu64
                    " STALE=%" PRIu64 " BAD=%" PRIu64 " PAIRS=%" PRIu64
                    " COMBINED=%" PRIu64 " EARLY_TAKEN=%" PRIu64 " YIELDED=%" PRIu64
                    " SKIPPED=%" PRIu64 " REFUSED=%" PRIu64 " DIFF=0\n",
                    pair, first ? "BA" : "AB", mode, 2u*count, vertices,
                    s[0].cycles, b.cycles, s[0].wall, b.wall, static_cast<uint64_t>(hz.QuadPart),
                    b.pipe[0], b.pipe[1], b.queue.posted, b.queue.claimed, b.pipe[3],
                    b.pipe[2], b.pipe[5], b.pipe[4], b.pipe[6], b.group.pairs,
                    b.group.combined, b.group.early_taken, b.group.yielded, b.group.skipped,
                    b.group.refused);
    }
    gt6_wave2_stop();
    return 0;
}
