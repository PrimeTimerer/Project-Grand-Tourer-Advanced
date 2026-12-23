/* Test-only control of the real compiled bridge. Switch between arms only
 * when the prior owner's tickets are retired. */
#include "gt6_wave2_0186.cpp"
#include <thread>

extern "C" void test_early_arm203(unsigned arm)
{
    const auto enable = arm == 2u ? 0u : 1u;
    job_state.store(enable,std::memory_order_relaxed);
    upper_state.store(enable,std::memory_order_relaxed);
    batch_state.store(enable,std::memory_order_relaxed);
    dispatch203=arm==1u;
    prewake203=dispatch203;
}

extern "C" int test_early_stats203(uint64_t* wakes,uint64_t* claims,uint64_t* alerts,uint64_t* joined)
{
    return gt6_v86_dispatch203_stats(pool,wakes,claims) && gt6_v86_alert203_stats(pool,alerts,joined);
}

extern "C" int test_early_idle203(void)
{
    const auto until=gt6_v86_now_us()+1000000u;
    do {
        gt6_v86_counters counters{};
        if (gt6_v86_stats(pool,&counters) && !counters.running) {
            if (!counters.pending) return 1;
            // A refused final booking may have deferred retirement. A book
            // reaps it without launching a worker. Do this between arms only.
            gt6_v86_ticket probe{};
            if (gt6_v86_book189(pool,1u,gt6_v86_now_us()+2000u,&probe))
                gt6_v86_release187(pool,probe);
        }
        std::this_thread::yield();
    } while (gt6_v86_now_us()<until);
    return 0;
}
