#include "gt6_spu_producer_0187.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"check %d: %s\n",__LINE__,#x); std::abort(); } } while (0)

void rsx_w2_register(const rsx_w2_host*) {}
void gcm_wave2_put_register(w2_put_fn) {}
void gcm_wave2_register(w2_wait_fn) {}
void spu_wave2_register(w2_image_fn) {}

namespace {
constexpr uint32_t pc=0x14480;
struct Payload { uint32_t run, tile, guard; };
struct Event {
    HANDLE handle=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    Event() { CHECK(handle); }
    ~Event() { CHECK(CloseHandle(handle)); }
    void set() { CHECK(SetEvent(handle)); }
    void reset() { CHECK(ResetEvent(handle)); }
    void wait() { CHECK(WaitForSingleObject(handle,5000)==WAIT_OBJECT_0); }
};
Event entered, release_worker, completed;
std::atomic<unsigned> callbacks{}, arrivals{}, adopted{}, fallback{};

uint32_t copy_tile(const void* in,uint32_t size,void* out,uint32_t cap) {
    CHECK(size==sizeof(Payload) && cap>=size);
    std::memcpy(out,in,size);
    return size;
}

uint32_t gated_tile(const void* in,uint32_t size,void* out,uint32_t cap) {
    entered.set();
    release_worker.wait();
    const auto bytes=copy_tile(in,size,out,cap);
    if (callbacks.fetch_add(1,std::memory_order_acq_rel)==1) completed.set();
    return bytes;
}

uint64_t issue(uint32_t run,uint32_t count,w2_compute compute=copy_tile) {
    std::array<Payload,4> input{};
    std::array<const void*,4> inputs{};
    std::array<uint32_t,4> sizes{};
    for (uint32_t i=0;i<count;++i) {
        input[i]={run,i,0x9b081e3cu^run^i};
        inputs[i]=&input[i];
        sizes[i]=sizeof(Payload);
    }
    const auto id=gt6_batch187_issue(pc,compute,inputs.data(),sizes.data(),count,32);
    volatile unsigned char* bytes=reinterpret_cast<volatile unsigned char*>(input.data());
    for (std::size_t i=0;i<sizeof(input);++i) bytes[i]=0xff;
    return id;
}

bool take(uint64_t id,uint32_t run,uint32_t tile) {
    Payload out{};
    const auto bytes=gt6_batch187_take(id,tile,&out,sizeof(out));
    if (!bytes) return false;
    CHECK(bytes==sizeof(out) && out.run==run && out.tile==tile &&
          out.guard==(0x9b081e3cu^run^tile));
    CHECK(!gt6_batch187_take(id,tile,&out,sizeof(out)));
    return true;
}

void producer(unsigned worker) {
    arrivals.fetch_add(1,std::memory_order_release);
    while (arrivals.load(std::memory_order_acquire)!=8) std::this_thread::yield();
    for (unsigned i=0;i<512;++i) {
        const uint32_t count=2+i%3;
        const uint32_t run=worker*512+i;
        const auto id=issue(run,count);
        bool all=id!=0;
        if (id) {
            for (uint32_t tile=0;tile<count && all;++tile) all=take(id,run,tile);
            gt6_batch187_finish(id,all ? 1 : 3);
        }
        (all ? adopted : fallback).fetch_add(1,std::memory_order_relaxed);
    }
}
}

int main(int argc,char**) {
    const bool off=argc>1;
    CHECK(!_putenv_s("GT6_SPU_BATCH_0187",off ? "0" : "2"));
    CHECK(!_putenv_s("GT6_VH_WORKERS","2"));
    CHECK(!_putenv_s("GT6_VH_TRACE","1"));
    CHECK(!_putenv_s("GT6_VH_VSPU","0"));
    gt6_wave2_start();
    CHECK(!(gt6_wave2_flags()&W2_VSPU));
    CHECK(gt6_batch187_mode()==(off ? 0 : 2));
    if (off) {
        CHECK(!issue(1,2));
        CHECK(!take(1,1,0));
        gt6_batch187_finish(1,0);
        gt6_wave2_stop();
        std::puts("batch bridge OFF issue=0 take=0");
        return 0;
    }

    bool exact=false;
    for (unsigned attempt=0;attempt<32 && !exact;++attempt) {
        callbacks.store(0,std::memory_order_relaxed);
        entered.reset();
        completed.reset();
        release_worker.reset();
        const auto id=issue(21,2,gated_tile);
        CHECK(id);
        entered.wait();
        CHECK(!take(id^0x8000000000000000ull,21,0));
        CHECK(!take(id,21,2));
        release_worker.set();
        completed.wait();
        exact=true;
        for (uint32_t tile=0;tile<2 && exact;++tile) {
            bool ready=false;
            for (unsigned retry=0;retry<128 && !ready;++retry) {
                ready=take(id,21,tile);
                if (!ready) std::this_thread::yield();
            }
            exact=ready;
        }
        gt6_batch187_finish(id,exact ? 1 : 3);
        CHECK(!take(id,21,0));
    }
    CHECK(exact);

    auto id=issue(22,2);
    CHECK(id);
    gt6_batch187_finish(id,0);
    CHECK(!take(id,22,0));
    const auto stale=id;
    callbacks.store(0,std::memory_order_relaxed);
    entered.reset();
    completed.reset();
    release_worker.reset();
    id=issue(23,2,gated_tile);
    CHECK(id && id!=stale && !take(stale,22,1));
    gt6_batch187_finish(stale,2);
    entered.wait();
    CHECK(WaitForSingleObject(completed.handle,25)==WAIT_TIMEOUT);
    CHECK(!take(id,23,0));
    gt6_batch187_finish(id,3);
    release_worker.set();
    CHECK(!take(id,23,0));

    std::array<std::thread,8> workers;
    for (unsigned i=0;i<workers.size();++i) workers[i]=std::thread(producer,i);
    for (auto& worker : workers) worker.join();
    CHECK(adopted+fallback==4096);

    id=0;
    for (unsigned attempt=0;attempt<512 && !id;++attempt) {
        id=issue(24,2);
        if (!id) std::this_thread::yield();
    }
    CHECK(id);
    gt6_batch187_finish(id,4);
    CHECK(gt6_batch187_mode()==0 && !issue(25,2) && !take(id,24,0));
    gt6_wave2_stop();
    gt6_wave2_stop();
    CHECK(!gt6_wave2_flags() && !issue(26,2) && !take(id,24,1));
    std::printf("batch bridge attempts=4096 exact=%u fallback=%u copied=1 stale=0 double_take=0 disabled=1\n",
                adopted.load(),fallback.load());
}
