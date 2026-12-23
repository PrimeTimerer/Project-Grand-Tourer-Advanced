#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include "ppu_recomp.h"

#define CHECK207(v) do { if (!(v)) { std::fprintf(stderr,"arena207 line=%d %s\n",__LINE__,#v); std::abort(); } } while (0)

namespace {
constexpr uint32_t pointer_ea=0x017e7980u;
constexpr uint32_t arena_ea=0x20000u;
constexpr uint32_t stack_ea=0x30000u;
constexpr uint32_t primary_ea=arena_ea+0x18u;
struct Memory {
    uint8_t arena[32]{};
    uint8_t stack[1024]{};
};
struct Observed {
    uint64_t hash=0;
    unsigned snapshots=0, drains=0, tails=0, writes=0, attempts=0, retries=0;
};
thread_local Memory memory;
thread_local Observed trace;
thread_local ppu_context* observed=nullptr;
thread_local unsigned failures=0;
thread_local bool concurrent=false;
thread_local void (*g_trampoline_fn)(void*);
std::atomic<uint64_t> shared{0};

void event(unsigned kind,uint64_t ea=0,uint64_t value=0)
{
    if (!observed) return;
    auto h=(trace.hash ^ kind)*UINT64_C(1099511628211);
    h=(h ^ ea)*UINT64_C(1099511628211);
    h=(h ^ value)*UINT64_C(1099511628211);
    const auto* state=reinterpret_cast<const uint8_t*>(observed);
    for (unsigned i=0;i<sizeof(ppu_context);++i)
        h=(h ^ state[i])*UINT64_C(1099511628211);
    trace.hash=h;
}

uint8_t* storage(uint64_t address,unsigned size)
{
    const auto ea=static_cast<uint32_t>(address);
    if (ea>=arena_ea && ea-arena_ea<=sizeof memory.arena-size)
        return memory.arena+(ea-arena_ea);
    CHECK207(ea>=stack_ea && ea-stack_ea<=sizeof memory.stack-size);
    return memory.stack+(ea-stack_ea);
}

uint64_t stored64(uint64_t ea)
{
    uint64_t bits;
    std::memcpy(&bits,storage(ea,8u),sizeof bits);
    return _byteswap_uint64(bits);
}

void put64(uint64_t ea,uint64_t value)
{
    const auto bits=_byteswap_uint64(value);
    std::memcpy(storage(ea,8u),&bits,sizeof bits);
}

uint64_t read64(uint64_t ea)
{
    event(2,ea);
    if (concurrent && ea==primary_ea) return shared.load(std::memory_order_relaxed);
    return stored64(ea);
}

uint32_t read32(uint64_t ea)
{
    event(3,ea);
    if (ea==pointer_ea) return arena_ea;
    uint32_t bits;
    std::memcpy(&bits,storage(ea,4u),sizeof bits);
    return _byteswap_ulong(bits);
}

void write64(uint64_t ea,uint64_t value)
{
    if (observed) ++trace.writes;
    event(4,ea,value);
    put64(ea,value);
}

void write32(uint64_t ea,uint32_t value)
{
    if (observed) ++trace.writes;
    event(5,ea,value);
    const auto bits=_byteswap_ulong(value);
    std::memcpy(storage(ea,4u),&bits,sizeof bits);
}

void snapshot()
{
    if (observed) ++trace.snapshots;
    event(1);
}

void drain(ppu_context* ctx)
{
    if (observed) ++trace.drains;
    event(6);
    while (g_trampoline_fn) {
        const auto next=g_trampoline_fn;
        g_trampoline_fn=nullptr;
        if (observed) ++trace.tails;
        event(7);
        next(ctx);
    }
}

void inherited(void* cookie)
{
    auto& c=*static_cast<ppu_context*>(cookie);
    c.gpr[10]^=UINT64_C(0x5bedea1234567890);
    c.ctr^=0x5267u;
    event(8);
}
}

int ppu_stdcx64(uint64_t ea,uint64_t expected,uint64_t value)
{
    if (observed) ++trace.attempts;
    event(9,ea,expected);
    event(10,ea,value);
    if (concurrent)
        return shared.compare_exchange_strong(expected,value,std::memory_order_seq_cst);
    if (failures) {
        --failures;
        if (observed) ++trace.retries;
        put64(ea,expected-16u);
        return 0;
    }
    CHECK207(stored64(ea)==expected);
    put64(ea,value);
    return 1;
}

#undef vm_read32
#undef vm_read64
#undef vm_write32
#undef vm_write64
#define vm_read32(a) read32(a)
#define vm_read64(a) read64(a)
#define vm_write32(a,v) write32(a,v)
#define vm_write64(a,v) write64(a,v)
#define PPU_MM_SNAP snapshot();
#define DRAIN_TRAMPOLINE(c) drain(c)
#include "fixture207.inc"

namespace {
constexpr uint64_t sites[]={0x008eb220,0x00c2e6a0,0x00c2f848,0x00c2f89c,0x00c2fb8c};
constexpr void (*staged[])(ppu_context*)={site_008EB220,site_00C2E6A0,site_00C2F848,site_00C2F89C,site_00C2FB8C};
constexpr unsigned site_count=static_cast<unsigned>(std::size(sites));

void direct(ppu_context* ctx)
{
    func_00C44AAC(ctx);
    DRAIN_TRAMPOLINE(ctx);
}

void initialize(ppu_context& c,unsigned i,unsigned route)
{
    c={};
    for (unsigned r=0;r<32;++r) c.gpr[r]=UINT64_C(0x453278fea90126bc)+r*29u+i*19u;
    c.gpr[1]=stack_ea+0x280u;
    c.gpr[3]=4u+(i%101u)*4u;
    c.gpr[4]=4u<<(i%5u);
    c.cr=0xff90a743u+i*71u;
    c.xer=i&1u ? 0x80000000u : 0u;
    c.reserve_addr=0xabcde123u;
    c.reserve_value=0x321ea98du;
    memory={};
    constexpr uint64_t free=UINT64_C(0x0000100000009000);
    constexpr uint64_t full=UINT64_C(0x0000100000001040);
    put64(primary_ea,route==0u ? free : route==1u ? 0u : full);
    put64(arena_ea,route<3u ? free : full);
    write32(arena_ea+0x14u,route==4u ? 0x1040u : 0x9400u);
    if (route>=2u) c.gpr[3]=0x100u;
}

void compare(bool use)
{
    unsigned snapshots=0, retries=0, tails=0, attempts=0;
    for (unsigned i=0;i<640u;++i) {
        const unsigned site=i%site_count;
        const unsigned route=(i/site_count)%5u;
        ppu_context ctx[2]{};
        Memory final[2];
        Observed logs[2];
        for (unsigned arm=0;arm<2u;++arm) {
            auto& c=ctx[arm];
            initialize(c,i,route);
            trace={};
            failures=(i/25u)&7u;
            observed=&c;
            g_trampoline_fn=(i&8u) && route<3u ? inherited : nullptr;
            if (!arm) {
                c.lr=sites[site];
                direct(&c);
            } else staged[site](&c);
            observed=nullptr;
            CHECK207(!g_trampoline_fn && c.lr==sites[site] && c.gpr[1]==stack_ea+0x280u);
            CHECK207((c.gpr[3]==0)==(route==4u));
            logs[arm]=trace;
            final[arm]=memory;
        }
        CHECK207(!std::memcmp(&ctx[0],&ctx[1],sizeof ctx[0]));
        CHECK207(!std::memcmp(&final[0],&final[1],sizeof final[0]));
        CHECK207(logs[0].hash==logs[1].hash && logs[0].writes==logs[1].writes);
        CHECK207(logs[0].snapshots==logs[1].snapshots && logs[0].drains==logs[1].drains);
        CHECK207(logs[0].attempts==logs[1].attempts && logs[0].retries==logs[1].retries);
        CHECK207(logs[0].tails==logs[1].tails);
        snapshots+=logs[1].snapshots;
        retries+=logs[1].retries;
        tails+=logs[1].tails;
        attempts+=logs[1].attempts;
    }
    CHECK207(retries && tails && attempts>retries);
    std::printf("ARENA207 MODE=%u CASES=640 SITES=5 SNAP=%u SC=%u RETRIES=%u TAILS=%u DIFF=0\n",
                use ? 1u : 0u,snapshots,attempts,retries,tails);
}

void stress()
{
    constexpr unsigned workers=8u, per_worker=2048u, count=workers*per_worker;
    constexpr uint32_t end=0x01000000u, align=16u;
    std::array<std::atomic<unsigned>,count> seen{};
    std::array<std::thread,workers> threads;
    shared.store(end);
    for (unsigned j=0;j<workers;++j) {
        threads[j]=std::thread([&,j] {
            ppu_context c{};
            initialize(c,j,0u);
            concurrent=true;
            for (unsigned i=0;i<per_worker;++i) {
                c.gpr[3]=c.gpr[4]=align;
                staged[(i+j)%site_count](&c);
                const auto result=static_cast<uint32_t>(c.gpr[3]);
                CHECK207(result<end && result>=end-count*align && !(result&(align-1u)));
                CHECK207(!seen[(end-result)/align-1u].fetch_add(1,std::memory_order_relaxed));
            }
            concurrent=false;
        });
    }
    for (auto& worker:threads) worker.join();
    for (auto& n:seen) CHECK207(n.load()==1u);
    CHECK207(shared.load()==end-count*align);
    std::printf("ARENA207 STRESS=%u LOST=0 DUPLICATE=0\n",count);
}

// Equal dispatch cost for each arm. Exercise all five live request sites,
// including the 128-byte aligned output reservation just before submission.
template<unsigned Site> static void stock(ppu_context* c)
{
    c->lr=sites[Site];
    direct(c);
}
void benchmark()
{
    constexpr void (*baseline[])(ppu_context*)={stock<0>,stock<1>,stock<2>,stock<3>,stock<4>};
    constexpr unsigned repeats=384u, blocks=128u, n=blocks*repeats*site_count;
    constexpr uint32_t end=0x10000000u;
    constexpr uint32_t sizes[]={80u,0x20000u,96u,144u,64u};
    constexpr uint32_t aligns[]={16u,128u,16u,16u,16u};
    uint32_t expected=end;
    for (unsigned k=0;k<blocks;++k)
        for (unsigned j=0;j<site_count;++j) expected=(expected-sizes[j])&~(aligns[j]-1u);
    CHECK207(gt6_arena207::enabled());
    for (unsigned pair=0;pair<4u;++pair) {
        ULONG64 cycles[2]{};
        for (unsigned i=0;i<2u;++i) {
            const unsigned arm=i^(pair&1u);
            const auto* calls=arm?staged:baseline;
            ppu_context c{};
            initialize(c,0u,0u);
            ULONG64 first{},last{};
            CHECK207(QueryThreadCycleTime(GetCurrentThread(),&first));
            for (unsigned r=0;r<repeats;++r) {
                put64(primary_ea,end);
                for (unsigned k=0;k<blocks;++k) {
                    for (unsigned j=0;j<site_count;++j) {
                        c.gpr[3]=sizes[j]; c.gpr[4]=aligns[j];
                        calls[j](&c);
                    }
                }
                CHECK207(stored64(primary_ea)==expected);
            }
            CHECK207(QueryThreadCycleTime(GetCurrentThread(),&last));
            cycles[arm]=last-first;
        }
        std::printf("ARENA207 PAIR=%u ORDER=%s SITES=%u N=%u A=%llu B=%llu LOST=0\n",
                    pair,pair&1u ? "BA" : "AB",site_count,n,cycles[0],cycles[1]);
    }
}
}

int main(int argc,char** argv)
{
    CHECK207(argc==2);
    if (!std::strcmp(argv[1],"--bench")) benchmark();
    else {
        const bool use=gt6_arena207::enabled();
        CHECK207(use==(argv[1][0]=='1'));
        compare(use);
        stress();
    }
}
