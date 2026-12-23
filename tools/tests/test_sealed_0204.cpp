/* Completion, stale input and retirement are forced by condition, not sleeps. */
#include "gt6_vspu_executor.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <thread>
#define CHECK204(x) do { if (!(x)) { std::fprintf(stderr,"FAIL %d %s\n",__LINE__,#x); std::abort(); } } while (0)

namespace {
struct Packet { uint32_t id, words[1599]; };
std::atomic<bool> started{false},allow{false};
template<class F> void until(F done)
{
    auto end=gt6_v86_now_us()+2000000u;
    while (!done()) { CHECK204(gt6_v86_now_us()<end); std::this_thread::yield(); }
}
uint32_t seal(const void* src,void* dst,uint32_t cap)
{
    if (cap<sizeof(Packet)) return 0;
    std::memcpy(dst,src,sizeof(Packet));
    return sizeof(Packet);
}
uint32_t work(const void* src,uint32_t size,void* dst,uint32_t cap)
{
    CHECK204(size==sizeof(Packet) && cap>=size);
    started.store(true);
    until([]{return allow.load();});
    std::memcpy(dst,src,size);
    return size;
}
int check(const void* original,const void* src,uint32_t size)
{
    return size==sizeof(Packet) && !std::memcmp(original,src,size);
}
}
int main()
{
    gt6_v86_config cfg{};
    cfg.vspu=cfg.workers=cfg.sched=1;
    uint64_t epoch=1;
    auto* pool=gt6_v86_create(&cfg,epoch);
    CHECK204(pool);
    gt6_v86_burst204(pool,32u);
    unsigned modes[4]={}, refused=0;
    for (unsigned n=0;n<512u;++n) {
        gt6_v86_ticket ticket{};
        const auto end=gt6_v86_now_us()+2000000u;
        until([&]{return gt6_v86_book189(pool,epoch,end,&ticket);});
        started=false;
        allow=false;
        Packet in{},out{};
        in.id=n+1;
        in.words[1598]=~n;
        (void)gt6_v86_alert203(pool,ticket);
        until([&]{return gt6_v86_activate204(pool,ticket,work,seal,&in,8u,0u,1u);});
        until([]{return started.load();});
        if ((n&3u)==3u) CHECK204(gt6_v86_advance(pool,++epoch));
        if ((n&3u)==2u) gt6_v86_release187(pool,ticket);
        if ((n&3u)==1u) in.words[1598]^=1u;
        allow=true;
        until([&] {
            gt6_v86_counters s{};
            return gt6_v86_stats(pool,&s) && !s.running && !s.pending;
        });
        uint64_t a=0,b=0;
        uint32_t active=0;
        until([&]{return gt6_v86_burst_stats204(pool,&a,&b,&active) && !active;});
        CHECK204(!gt6_v86_take_leaf(pool,ticket,&out,sizeof out));
        CHECK204(!gt6_v86_take(pool,ticket,0,&out,sizeof out));
        const int r=gt6_v86_take204(pool,ticket,&out,sizeof out,check,&in);
        if (!(n&3u)) {
            if (!r) ++refused; // a try-lock may decline on a scheduling race
            else CHECK204(r==1 && !std::memcmp(&in,&out,sizeof out));
        } else {
            if ((n&3u)==1u) CHECK204(r==-1 || !r);
            else CHECK204(!r);
            CHECK204(!out.id && !out.words[1598]);
        }
        CHECK204(!gt6_v86_take204(pool,ticket,&out,sizeof out,check,&in));
        ++modes[n&3u];
    }
    CHECK204(refused<modes[0]);
    gt6_v86_queue204 q{};
    uint64_t alerts=0, joined=0, solo=0, direct=0;
    CHECK204(gt6_v86_alert203_stats(pool,&alerts,&joined));
    CHECK204(gt6_v86_dispatch203_stats(pool,&solo,&direct));
    CHECK204(gt6_v86_queue_stats204(pool,&q) && q.posted==512 && q.claimed==q.posted);
    CHECK204(q.max_us<=q.wait_us && q.wait_us<=q.max_us*q.claimed);
    CHECK204(joined<=alerts && joined<=solo && direct<=solo && q.suppressed<=alerts+solo-joined);
    gt6_v86_destroy(pool);
    std::printf("SEALED204 TAKEN=%u REFUSED=%u STALE=%u RETIRED=%u EPOCH=%u DUP=0 TORN=0\n",
                modes[0]-refused,refused,modes[1],modes[2],modes[3]);
}
