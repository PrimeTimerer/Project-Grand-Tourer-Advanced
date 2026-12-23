#include "gt6_vspu_executor.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace {
enum : uint32_t { tile_count=4, hold_tile=1, fail_tile=2, marker=0xc5c5c5c5 };
struct Input { uint32_t value, action; };
using Output=uint32_t[tile_count];
constexpr Output expected={4,4,4,4};
constexpr Output wrong_size={4,4,4,3};
std::atomic<unsigned> callbacks{0};
std::atomic<bool> held{false}, resume{false};

void check(bool okay, const char* message) {
    if (okay) return;
    std::fprintf(stderr,"0191: %s\n",message);
    std::abort();
}

template<class Attempt> bool poll(Attempt attempt) {
    const auto deadline=gt6_v86_now_us()+5000000;
    do {
        if (attempt()) return true;
        std::this_thread::yield();
    } while (gt6_v86_now_us()<deadline);
    return false;
}

uint32_t compute(const void* input,uint32_t bytes,void* out,uint32_t capacity) {
    if (bytes!=sizeof(Input) || capacity<sizeof(uint32_t)) return 0;
    Input packet{};
    std::memcpy(&packet,input,sizeof(packet));
    ++callbacks;
    if (packet.action==hold_tile) {
        held.store(true,std::memory_order_release);
        check(poll([] { return resume.load(std::memory_order_acquire); }),"tile barrier timeout");
    }
    if (packet.action==fail_tile) return 0;
    std::memcpy(out,&packet.value,sizeof(packet.value));
    return sizeof(packet.value);
}

gt6_v86_counters stats(gt6_v86_pool* pool) {
    gt6_v86_counters result{};
    check(gt6_v86_stats(pool,&result)!=0,"stats");
    return result;
}

gt6_v86_ticket book(gt6_v86_pool* pool,uint64_t epoch,uint64_t expiry) {
    gt6_v86_ticket ticket{};
    check(poll([&] { return gt6_v86_book189(pool,epoch,expiry,&ticket); }),"book");
    return ticket;
}

void activate(gt6_v86_pool* pool,gt6_v86_ticket ticket,const Input (&input)[tile_count]) {
    gt6_v86_span tiles[tile_count];
    for (unsigned i=0;i<tile_count;++i) tiles[i]={&input[i],sizeof(Input)};
    check(poll([&] { return gt6_v86_activate191(pool,ticket,compute,tiles,tile_count,1,0); }),"activate four tiles");
}

void no_output(gt6_v86_pool* pool,gt6_v86_ticket ticket) {
    Output out={marker,marker,marker,marker};
    check(!gt6_v86_take(pool,ticket,0,out,sizeof(out)),"group rejected by take");
    check(!gt6_v86_read187(pool,ticket,0,out,sizeof(out)),"group rejected by read187");
    check(!gt6_v86_take_leaf(pool,ticket,out,sizeof(out)),"group rejected by take_leaf");
    check(!gt6_v86_collect188(pool,ticket,out,sizeof(uint32_t),expected,tile_count),"group rejected by collect188");
    for (const auto value:out) check(value==marker,"rejected read changed output");
}

uint64_t future() { return gt6_v86_now_us()+10000000; }
void begin_hold() {
    held.store(false,std::memory_order_relaxed);
    resume.store(false,std::memory_order_relaxed);
}
void wait_held() {
    check(poll([] { return held.load(std::memory_order_acquire); }),"worker reached second tile");
}
void end_hold() { resume.store(true,std::memory_order_release); }
}

int main() {
    gt6_v86_config cfg{};
    cfg.workers=1;
    cfg.vspu=1;
    auto* pool=gt6_v86_create(&cfg,1);
    check(pool!=nullptr,"create");

    Input input[tile_count]={{0x01020304,0},{0x58000a95,hold_tile},{0x70df32ab,0},{0xff00f100,0}};
    const Output original={input[0].value,input[1].value,input[2].value,input[3].value};
    const auto first=book(pool,1,future());
    const auto spare=book(pool,1,future());
    begin_hold();
    activate(pool,first,input);
    wait_held();
    input[2].value=0;
    input[3].value=0;
    auto state=stats(pool);
    check(state.executed_spu==1 && state.running==1 && state.pending==1 && !state.published &&
          callbacks==2,"one grouped running unit, one dormant credit, first tile completed");
    no_output(pool,first);
    gt6_v86_release187(pool,spare);
    end_hold();
    check(poll([&] { return gt6_v86_status(pool,first,0)==1; }),"group ready");
    Output result={marker,marker,marker,marker};
    check(!gt6_v86_take(pool,first,0,result,sizeof(result)) &&
          !gt6_v86_read187(pool,first,0,result,sizeof(result)) &&
          !gt6_v86_take_leaf(pool,first,result,sizeof(result)),"ready group requires collect188");
    check(!gt6_v86_collect188(pool,first,result,sizeof(uint32_t),wrong_size,tile_count),"wrong last size");
    for (const auto value:result) check(value==marker,"size mismatch wrote partial output");
    check(poll([&] { return gt6_v86_collect188(pool,first,result,sizeof(uint32_t),expected,tile_count); }),
          "collect group");
    check(std::memcmp(result,original,sizeof(result))==0,"immutable input, all four outputs exact");
    no_output(pool,first);
    state=stats(pool);
    check(state.executed_spu==1 && state.published==1 && state.taken==4 && callbacks==4,"one launch, four tiles");

    input[1].action=fail_tile;
    const auto failed=book(pool,1,future());
    activate(pool,failed,input);
    check(poll([&] { return stats(pool).discarded==1; }),"failed second tile discarded");
    no_output(pool,failed);
    check(callbacks==6,"failure stopped before trailing tiles");
    gt6_v86_release187(pool,failed);

    input[1].action=hold_tile;
    begin_hold();
    const auto expiry=gt6_v86_now_us()+500000;
    const auto late=book(pool,1,expiry);
    activate(pool,late,input);
    wait_held();
    check(poll([&] { return gt6_v86_now_us()>expiry; }),"deadline reached");
    end_hold();
    check(poll([&] { return stats(pool).discarded==2; }),"late group discarded");
    check(callbacks==8,"expiry stopped before trailing tiles");
    no_output(pool,late);
    gt6_v86_release187(pool,late);

    begin_hold();
    const auto canceled=book(pool,1,future());
    activate(pool,canceled,input);
    wait_held();
    gt6_v86_release187(pool,canceled);
    no_output(pool,canceled);
    end_hold();
    check(poll([&] { return stats(pool).discarded==3; }),"running cancellation discarded");
    check(callbacks==10,"cancellation stopped before trailing tiles");

    begin_hold();
    const auto old=book(pool,1,future());
    activate(pool,old,input);
    wait_held();
    check(gt6_v86_advance(pool,2)!=0,"advance epoch during callback");
    no_output(pool,old);
    end_hold();
    check(poll([&] { return stats(pool).discarded==4; }),"old epoch discarded");
    check(callbacks==12,"epoch advance stopped before trailing tiles");
    state=stats(pool);
    check(state.executed_spu==5 && state.published==1 && state.taken==4,"all rejected cases published nothing");

    const unsigned before=callbacks.load();
    const auto stress=[&](uint32_t origin) {
        for (unsigned i=0;i<48;++i) {
            const uint32_t key=origin+i*16u;
            Input tiles[tile_count]={{key,0},{key+1,0},{key+2,0},{key+3,0}};
            const auto ticket=book(pool,2,future());
            activate(pool,ticket,tiles);
            Output out{};
            check(poll([&] { return gt6_v86_collect188(pool,ticket,out,sizeof(uint32_t),expected,tile_count); }),
                  "concurrent collect");
            for (unsigned j=0;j<tile_count;++j) check(out[j]==key+j,"concurrent group mixed bytes");
        }
    };
    std::thread one(stress,0x24000u),two(stress,0x86000u);
    one.join();
    two.join();
    state=stats(pool);
    check(state.executed_spu==101 && state.published==97 && state.taken==388 &&
          state.discarded==4 && !state.pending && !state.running && callbacks==before+384,
          "96 concurrent groups executed once each and drained");
    gt6_v86_destroy(pool);
    std::puts("0191 grouped reserve checks passed groups=101 published=97 discarded=4 tiles_taken=388");
}
