#include "gt6_vspu_executor.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace {
std::atomic<unsigned> executed{0};

void check(bool okay, const char* message) {
    if (okay) return;
    std::fprintf(stderr,"0189: %s\n",message);
    std::abort();
}

uint32_t copy(const void* input,uint32_t n,void* output,uint32_t capacity) {
    if (n>capacity) return 0;
    std::memcpy(output,input,n);
    ++executed;
    return n;
}

template<class F> bool poll(F attempt) {
    const auto deadline=gt6_v86_now_us()+2000000;
    do {
        if (attempt()) return true;
        std::this_thread::yield();
    } while (gt6_v86_now_us()<deadline);
    return false;
}

uint64_t future() { return gt6_v86_now_us()+5000000; }
}

int main() {
    gt6_v86_config cfg{};
    cfg.workers=1;
    cfg.vspu=1;
    auto* pool=gt6_v86_create(&cfg,1);
    check(pool!=nullptr,"create");

    unsigned input[4]={23,42,75,91};
    gt6_v86_span tiles[4];
    for (unsigned i=0;i<4;++i) tiles[i]={&input[i],sizeof(unsigned)};
    const uint32_t expected[4]={sizeof(unsigned),sizeof(unsigned),sizeof(unsigned),sizeof(unsigned)};
    gt6_v86_ticket a{},b{},extra{};
    check(!gt6_v86_book189(pool,2,future(),&a),"wrong epoch");
    check(!gt6_v86_book189(pool,1,gt6_v86_now_us(),&a),"past booking");
    check(poll([&]{ return gt6_v86_book189(pool,1,future(),&a); }),"first booking");
    check(poll([&]{ return gt6_v86_book189(pool,1,future(),&b); }),"second booking");
    gt6_v86_counters counters{};
    check(gt6_v86_stats(pool,&counters) && counters.pending==2 && !counters.running &&
          !counters.executed_spu && !executed,"dormant bookings use credits without execution");
    check(!gt6_v86_book189(pool,1,future(),&extra),"booking credit ceiling");
    check(!gt6_v86_activate189(pool,a,copy,tiles,4,1,1),"activation credit ceiling");
    gt6_v86_release187(pool,b);
    check(!gt6_v86_activate189(pool,b,copy,tiles,2,1,1),"cancelled ticket");
    check(!gt6_v86_activate189(pool,a,copy,tiles,1,1,1),"too few tiles");
    check(!gt6_v86_activate189(pool,a,copy,tiles,5,1,1),"too many tiles");
    const gt6_v86_span invalid[2]={tiles[0],{&input[1],GT6_V86_BYTES+1u}};
    check(!gt6_v86_activate189(pool,a,copy,invalid,2,1,1),"oversize tile");
    check(poll([&]{ return gt6_v86_activate189(pool,a,copy,tiles,4,1,1); }),"activate four tiles");
    input[0]=0;
    check(!gt6_v86_activate189(pool,a,copy,tiles,4,1,1),"duplicate activation");
    unsigned result[4]{};
    check(poll([&]{ return gt6_v86_collect188(pool,a,result,sizeof(unsigned),expected,4); }),"collect");
    check(result[0]==23 && result[1]==42 && result[2]==75 && result[3]==91,"immutable copied tiles");
    check(!gt6_v86_collect188(pool,a,result,sizeof(unsigned),expected,4),"collect once");

    uint64_t expiry=0;
    check(poll([&]{
        expiry=gt6_v86_now_us()+10000;
        return gt6_v86_book189(pool,1,expiry,&a);
    }),"book before expiry");
    check(poll([&]{ return gt6_v86_now_us()>expiry; }),"expiry reached");
    check(!gt6_v86_activate189(pool,a,copy,tiles,2,1,0),"expired activation");
    check(poll([&]{ return gt6_v86_book189(pool,1,future(),&b); }),"reuse after expiry");
    check(!gt6_v86_activate189(pool,a,copy,tiles,2,1,0),"stale slot generation");
    gt6_v86_release187(pool,a);
    check(gt6_v86_advance(pool,2),"advance epoch");
    check(!gt6_v86_activate189(pool,b,copy,tiles,2,1,0),"stale epoch");

    input[0]=23;
    const auto loop=[&] {
        for (unsigned i=0;i<64;++i) {
            gt6_v86_ticket ticket{};
            check(poll([&]{ return gt6_v86_book189(pool,2,future(),&ticket); }),"concurrent booking");
            if (i%4==0) {
                gt6_v86_release187(pool,ticket);
                check(!gt6_v86_activate189(pool,ticket,copy,tiles,2,1,0),"concurrent cancellation");
                continue;
            }
            check(poll([&]{ return gt6_v86_activate189(pool,ticket,copy,tiles,2,1,0); }),"concurrent activation");
            unsigned value=0;
            check(poll([&]{ return gt6_v86_read187(pool,ticket,0,&value,sizeof(value)); }) && value==23,
                  "first copy from concurrent batch");
            check(poll([&]{ return gt6_v86_read187(pool,ticket,1,&value,sizeof(value)); }) && value==42,
                  "second copy from concurrent batch");
            gt6_v86_release187(pool,ticket);
        }
    };
    std::thread one(loop),two(loop);
    one.join();
    two.join();
    check(executed==196,"exact number of activated tiles executed");
    gt6_v86_destroy(pool);

    cfg.workers=4;
    pool=gt6_v86_create(&cfg,1);
    check(pool!=nullptr,"create full-capacity pool");
    gt6_v86_ticket full[GT6_V86_MAX_BATCH]{};
    for (auto& ticket: full)
        check(poll([&]{ return gt6_v86_book189(pool,1,future(),&ticket); }),"fill dormant slots");
    check(!gt6_v86_book189(pool,1,future(),&extra),"physical slot ceiling");
    for (const auto ticket: full) gt6_v86_release187(pool,ticket);
    check(poll([&]{ return gt6_v86_book189(pool,1,future(),&extra); }),"reclaim dormant slots");
    gt6_v86_release187(pool,extra);
    check(executed==196,"dormant slot saturation starts no work");
    gt6_v86_destroy(pool);
    std::puts("0189 dormant-slot checks passed");
}
