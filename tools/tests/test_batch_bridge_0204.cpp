/* Real Wave 2 bridge with a test-only owner/worker arm switch. */
#include "gt6_wave2_0186.cpp"
#include <thread>

extern "C" int test_burst_idle204(void)
{
    const auto until=gt6_v86_now_us()+1000000u;
    do {
        uint64_t intervals,arrivals;
        uint32_t active;
        if (!gt6_v86_burst_stats204(pool,&intervals,&arrivals,&active)) return 0;
        if (!active) {
            std::fprintf(stderr,"STANDBY204 INTERVALS=%llu ARRIVALS=%llu ACTIVE=%u\n",
                         intervals,arrivals,active);
            return arrivals<=intervals;
        }
        std::this_thread::yield();
    } while (gt6_v86_now_us()<until);
    return 0;
}

extern "C" int test_batch_arm204(unsigned arm)
{
    const uint64_t deadline=gt6_v86_now_us()+1000000u;
    do {
        gt6_v86_counters counters{};
        if (gt6_v86_stats(pool,&counters) && !counters.running) {
            if (!counters.pending) {
                job_state.store(arm,std::memory_order_relaxed);
                upper_state.store(arm,std::memory_order_relaxed);
                batch_state.store(arm,std::memory_order_relaxed);
                return 1;
            }
            // Reap any deferred owner cancellations outside the measured arm.
            gt6_v86_ticket probe{};
            if (gt6_v86_book189(pool,1u,gt6_v86_now_us()+2000u,&probe)) gt6_v86_release187(pool,probe);
        }
        std::this_thread::yield();
    } while (gt6_v86_now_us()<deadline);
    return 0;
}
