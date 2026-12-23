#include "gt6_put_0187.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"check %d: %s\n",__LINE__,#x); std::abort(); } } while (0)

int main() {
    constexpr gt6_put_key keys[]={
        {1,3,249,236,0x15b0c,2},
        {1,3,249,236,0x04afc,2},
        {1,3,249,236,0x1a434,2},
        {2,3,249,236,0x15b0c,2},
        {1,4,249,236,0x15b0c,2},
        {1,3,260,236,0x15b0c,2},
        {1,3,249,260,0x15b0c,2},
        {1,3,249,236,0x15b0c,1}
    };
    constexpr std::size_t key_count=sizeof(keys)/sizeof(keys[0]);
    gt6_put_histogram<> hist;
    for (const auto& key : keys) hist.record(key);
    std::array<uint64_t,key_count> counts{};
    const auto drain=[&] {
        std::array<bool,key_count> seen{};
        uint64_t emitted=0;
        const auto totals=hist.drain([&](const gt6_put_key& key,uint64_t count) {
            std::size_t i=0;
            while (i<key_count && !(keys[i]==key)) ++i;
            CHECK(i<key_count && !seen[i]);
            seen[i]=true;
            counts[i]+=count;
            emitted+=count;
        });
        CHECK(totals.recorded==emitted && !totals.overflow && !totals.initializing);
        return emitted;
    };
    CHECK(drain()==key_count);
    CHECK(drain()==0);

    constexpr unsigned iterations=4096;
    std::array<std::thread,4> threads;
    std::atomic<unsigned> done{};
    for (auto& thread : threads) thread=std::thread([&] {
        for (unsigned i=0;i<iterations;++i)
            for (const auto& key : keys) hist.record(key);
        done.fetch_add(1,std::memory_order_release);
    });
    while (done.load(std::memory_order_acquire)<threads.size()) {
        drain();
        std::this_thread::yield();
    }
    for (auto& thread : threads) thread.join();
    drain();
    for (auto count : counts) CHECK(count==1+threads.size()*iterations);
    CHECK(drain()==0);

    gt6_put_histogram<1> bounded;
    bounded.record(keys[0]);
    for (auto& thread : threads) thread=std::thread([&] {
        for (unsigned i=0;i<iterations;++i) {
            bounded.record(keys[0]);
            bounded.record(keys[1]);
        }
    });
    for (auto& thread : threads) thread.join();
    const auto full=bounded.drain([&](const gt6_put_key& key,uint64_t count) {
        CHECK(key==keys[0] && count==1+threads.size()*iterations);
    });
    CHECK(full.recorded==1+threads.size()*iterations &&
          full.overflow==threads.size()*iterations && !full.initializing);
    const auto empty=bounded.drain([](const gt6_put_key&,uint64_t) { CHECK(false); });
    CHECK(!empty.recorded && !empty.overflow && !empty.initializing);
}
