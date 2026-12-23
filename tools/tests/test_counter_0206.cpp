// The exact pinned callee and its 0206 equivalent, with a bounded counter.
// Each SC and read is an observation boundary, including the retry edge.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <atomic>
#include <array>
#include <thread>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ppu_recomp.h"
#undef vm_read32
#define MUST206(v) do { if (!(v)) { std::fprintf(stderr,"counter failed at %d\n",__LINE__); std::abort(); } } while (0)

namespace {
struct Trace {
    uint64_t hash;
    unsigned reads,sc,snap,retries;
};
thread_local Trace log206{};
thread_local ppu_context* observed;
thread_local uint32_t active206;
std::atomic<uint32_t> word206{0};
constexpr uint32_t ea206=0x40000u;
void event206(uint64_t address)
{
    if (!observed) return;
    auto& h=log206.hash;
    h=(h^address)*16777619u;
    const auto* p=reinterpret_cast<const uint8_t*>(observed);
    for (unsigned i=0;i<sizeof(ppu_context);++i) h=(h^p[i])*16777619u;
}
uint32_t read206(uint64_t ea)
{
    ++log206.reads;
    event206(ea);
    if (ea==0x017c1604u) return active206;
    if (ea==0x017c15fcu) return ea206;
    MUST206(ea==ea206);
    return word206.load(std::memory_order_relaxed);
}
}
int ppu_stwcx32(uint64_t ea,uint32_t old,uint32_t value)
{
    MUST206(ea==ea206 && value==old+1u);
    ++log206.sc;
    event206((uint64_t(old)<<32)|value);
    if (log206.retries) {
        --log206.retries;
        word206.store(old+97u);
        return 0;
    }
    return word206.compare_exchange_strong(old,value);
}
#define PPU_MM_SNAP ++log206.snap;
#define vm_read32(a) read206(a)
#include "counter206.inc"
#include "gt6_counter_0206.h"

static void run_case(bool fast,unsigned n,gt6_request206::Model& trace)
{
    ppu_context ctx{};
    ctx.cr=0xfa2febd7u;
    ctx.xer=0x80000000u;
    active206=1;
    log206={};
    if (fast) {
        for (unsigned i=0;i<n;++i) gt6_request206::increment(&ctx,trace);
    } else {
        for (unsigned i=0;i<n;++i) func_00C2E574(&ctx);
    }
    MUST206(log206.snap==n && log206.sc>=n && log206.reads==2u*n+log206.sc);
}
int main(int argc,char** argv)
{
    const bool bench=argc==2 && !std::strcmp(argv[1],"--bench");
    const bool use=gt6_request206::use_counter();
    gt6_request206::Model model;
    if (bench) {
        MUST206(!model.active);
        constexpr unsigned n=524288;
        for (unsigned pair=0;pair<4;++pair) {
            ULONG64 cycles[2]{};
            for (unsigned i=0;i<2;++i) {
                const unsigned b=i^(pair&1u);
                word206.store(0);
                ULONG64 t0{},t1{};
                MUST206(QueryThreadCycleTime(GetCurrentThread(),&t0));
                run_case(b!=0,n,model);
                MUST206(QueryThreadCycleTime(GetCurrentThread(),&t1));
                MUST206(word206.load()==n && log206.sc==n);
                cycles[b]=t1-t0;
            }
            std::printf("PAIR=%u ORDER=%s N=%u A=%llu B=%llu LOST=0\n",pair,pair&1u?"BA":"AB",n,cycles[0],cycles[1]);
        }
        return 0;
    }
    MUST206(argc==2 && use==(argv[1][0]=='1'));
    unsigned sc=0;
    for (unsigned i=0;i<512u;++i) {
        active206=i%4u==0u?0u:i%4u==1u?1u:0xffffffffu;
        const unsigned attempts=(i>>2)&7u;
        const uint32_t seed=i&64u?0xffffffffu:0x6e1728c0u+i;
        ppu_context ctx[2]{};
        Trace saved[2]{};
        uint32_t after[2]{};
        for (unsigned j=0;j<2u;++j) {
            auto& c=ctx[j];
            c.gpr[9]=c.gpr[11]=0x1234567890ULL;
            c.xer=i&32u?0x80000000u:0;
            c.lr=0x008eb3f4u;
            c.cr=0x988dba73u+(i*337u);
            c.reserve_addr=0x30000u;
            c.reserve_value=0xf1234u;
            log206={0,0,0,0,attempts};
            observed=&c;
            word206.store(seed);
            if (j && use) gt6_request206::increment(&c,model);
            else func_00C2E574(&c);
            saved[j]=log206;
            after[j]=word206.load();
            observed=nullptr;
        }
        MUST206(!std::memcmp(&ctx[0],&ctx[1],sizeof ctx[0]));
        MUST206(saved[0].hash==saved[1].hash && saved[0].sc==saved[1].sc &&
            saved[0].reads==saved[1].reads && saved[1].snap==1u);
        MUST206(after[0]==after[1] && after[1]==seed+(active206?attempts*97u+1u:0u));
        sc+=saved[1].sc;
    }
    if (model.active && use) {
        MUST206(gt6_request206::totals[gt6_request206::counter_disabled].count==128u);
        MUST206(gt6_request206::totals[gt6_request206::counter_applied].count==384u);
        MUST206(gt6_request206::totals[gt6_request206::counter_applied].retries==sc-384u);
    }
    word206.store(0);
    std::array<std::thread,8> group;
    for (auto& t:group) t=std::thread([&]{
        gt6_request206::Model trace;
        run_case(use,6144,trace);
    });
    for (auto& t:group) t.join();
    MUST206(word206.load()==49152u);
    std::printf("COUNTER206 ON=%d CASES=512 SC=%u RETRIES=%u THREADS=8 WRITES=49152 LOST=0 REG_DIFF=0 VM_DIFF=0\n",
        int(use),sc,sc-384u);
}
