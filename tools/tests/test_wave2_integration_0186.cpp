/* Standalone capture replay. No host, game inputs or driver required. */
#include "gt6_wave2_0186.h"
#include "gt6_vehicle_hub.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"check %u: %s\n",__LINE__,#x); std::abort(); } } while (0)
static rsx_w2_host draw;
static w2_wait_fn wait_fn;
static w2_put_fn put_fn;
static w2_image_fn sample;
void rsx_w2_register(const rsx_w2_host* h) { draw=*h; }
void gcm_wave2_put_register(w2_put_fn f) { put_fn=f; }
void gcm_wave2_register(w2_wait_fn h) { wait_fn=h; }
void spu_wave2_register(w2_image_fn h) { sample=h; }
static uint32_t fn(const void* in,uint32_t size,void* out,uint32_t cap) {
    if (cap<size) return 0;
    std::memcpy(out,in,size);
    return size;
}
static std::atomic<unsigned> active{},ok{},posted{},fallback{};
static void producer(unsigned thread) {
    for (unsigned n=0;n<512;++n) {
        const uint32_t tags[]={0x11b30,0x14480,0xc250,W2_VPLAN,W2_TEX,W2_PSO};
        const unsigned pc=tags[(n+thread)%6];
        uint32_t x[3]={thread,n,pc}, out[3]{};
        if (pc<W2_VPLAN) {
            gt6_wave2_count(pc,96);
            (void)gt6_wave2_sample(pc);
            (void)gt6_wave2_observe(pc,x,sizeof x);
        }
        sample(n%2 ? 249 : n%4 ? 236 : 260,pc,1);
        auto id=draw.issue(pc,fn,x,sizeof x,1);
        if (!id) { ++fallback; continue; }
        ++posted;
        x[1]=0xffffffff;
        if ((n&7)==0) std::this_thread::yield();
        const auto bytes=draw.take(id,out,sizeof out);
        if (!bytes) { ++fallback; continue; }
        CHECK(bytes==sizeof out && out[1]==n && out[0]==thread && out[2]==pc);
        draw.compare(pc,1);
        ++ok;
    }
    ++active;
}
int main(int argc,char**) {
    gt6_wave2_start();
    if (argc==2) {
        CHECK(!gt6_wave2_flags() && !draw.issue && !wait_fn && !sample);
        gt6_wave2_stop();
        std::puts("W2 OFF callbacks=0");
        return 0;
    }
    CHECK((draw.flags&W2_PREP) && (gt6_wave2_flags()&W2_VSPU));
    CHECK(draw.issue && draw.take && draw.compare && draw.draw && wait_fn && sample);
    const bool shadow=(gt6_wave2_flags() & W2_VERIFY)!=0;
    CHECK(!gt6_wave2_eligible(0x11b30,shadow ? 47u : 1537u));
    CHECK(gt6_wave2_eligible(0x11b30,shadow ? 48u : 2048u));
    CHECK(!gt6_wave2_eligible(0x14480,shadow ? 63u : 511u));
    CHECK(gt6_wave2_eligible(0x14480,shadow ? 64u : 512u));
    uint64_t old,repeat;
    unsigned a=42,b=43,result=0,cap=sizeof result;
    CHECK(!gt6_vehicle_hub_block(0x11b30,&a,4,1,&old,nullptr,nullptr));
    CHECK(gt6_vehicle_hub_complete_block(old,&b,4));
    CHECK(gt6_vehicle_hub_block(0x11b30,&a,4,2,&repeat,&result,&cap)==2 && result==43);
    CHECK(!gt6_vehicle_hub_block(0x11b30,&a,4,4,&repeat,nullptr,nullptr));
    CHECK(!gt6_vehicle_hub_complete_block(old,&b,4));
    CHECK(gt6_vehicle_hub_block(0x00000,&a,4,4,&repeat,nullptr,nullptr)<0);
    CHECK(gt6_vehicle_hub_block(0x11b30,&a,4097,4,&repeat,nullptr,nullptr)<0);
    CHECK(!gt6_wave2_observe(0x14480,&a,4));
    CHECK(gt6_wave2_observe(0x14480,&a,4));
    CHECK(!gt6_wave2_observe(0x14480,&b,4));
    CHECK(!draw.issue(W2_TEX,fn,&a,16385,2));
    std::thread t[8];
    for (unsigned i=0;i<8;++i) t[i]=std::thread(producer,i);
    for (unsigned i=0;i<64;++i) {
        put_fn(3,2,249,0x1020,2,i%3);
        wait_fn(i%2+1,i,23,0,i&1,i%3);
        draw.draw(i,6000,i%16 ? 0 : 2000,0,0,0,!(i%16));
    }
    for (auto& w:t) w.join();
    CHECK(active==8 && posted>0 && ok+fallback==4096);
    gt6_wave2_report(64,4000,3900);
    gt6_wave2_report(64,4000,100);
    CHECK(draw.eligible(W2_PSO,1));
    draw.compare(W2_PSO,0);
    CHECK(!draw.eligible(W2_PSO,1));
    gt6_wave2_stop();
    CHECK(!gt6_wave2_flags() && !draw.issue(W2_TEX,fn,&a,4,1));
    gt6_wave2_stop();
    std::printf("W2 attempts=4096 accepted=%u exact=%u fallback=%u stale=0 torn=0 injected_mismatch=1 disabled=1\n",
        posted.load(),ok.load(),fallback.load());
}
