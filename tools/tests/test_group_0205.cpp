/* Standalone real executor checks. Only the correctness latches can block a
 * worker. --bench-205 uses independent producers and never waits on a leaf. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "gt6_vspu_executor.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <xmmintrin.h>

namespace {
#define CHECK205(ok) do { if (!(ok)) { std::fprintf(stderr,"GROUP205 line=%d %s\n",__LINE__,#ok); std::abort(); } } while (0)

template<class F> bool await205(F ready)
{
    const auto end=gt6_v86_now_us()+2500000u;
    do {
        if (ready()) return true;
        std::this_thread::yield();
    } while (gt6_v86_now_us()<end);
    return false;
}

struct Packet {
    uint32_t lane=0, seed=0, words[128]{};
    uint32_t latch=0, trace=0;
};
static_assert(sizeof(Packet)==132u*sizeof(uint32_t));
struct Result { uint32_t words[64]; };
std::atomic<bool> arrived[4]{}, go[4]{};
std::atomic<unsigned> sequence{0}, order[4]{};
std::atomic<unsigned> fp_at_entry[4]{};

void reset205()
{
    sequence.store(0,std::memory_order_relaxed);
    for (unsigned i=0;i<4u;++i) {
        arrived[i].store(false,std::memory_order_relaxed);
        go[i].store(false,std::memory_order_relaxed);
        order[i].store(0,std::memory_order_relaxed);
        fp_at_entry[i].store(0,std::memory_order_relaxed);
    }
}

uint32_t seal205(const void* owner,void* packet,uint32_t cap)
{
    if (cap<sizeof(Packet)) return 0;
    std::memcpy(packet,owner,sizeof(Packet));
    return sizeof(Packet);
}

int match205(const void* owner,const void* packet,uint32_t bytes)
{
    return bytes==sizeof(Packet) && !std::memcmp(owner,packet,bytes);
}

Result transform205(const Packet& p)
{
    Result r{};
    for (uint32_t i=0;i<64u;++i)
        r.words[i]=(p.words[i]*UINT32_C(0x9e3779b9)) ^ (p.words[i+64u]+p.seed+i);
    return r;
}

uint32_t leaf205(const void* input,uint32_t bytes,void* output,uint32_t cap)
{
    if (bytes!=sizeof(Packet) || cap<sizeof(Result)) return 0;
    Packet p{};
    std::memcpy(&p,input,sizeof p);
    if (p.trace) {
        CHECK205(p.lane<4u);
        fp_at_entry[p.lane].store(_mm_getcsr(),std::memory_order_relaxed);
        order[p.lane].store(sequence.fetch_add(1,std::memory_order_relaxed)+1u,std::memory_order_relaxed);
        arrived[p.lane].store(true,std::memory_order_release);
        if (p.latch) CHECK205(await205([&] { return go[p.lane].load(std::memory_order_acquire); }));
        // Prove the executor isolates FP state between logical leaves.
        _mm_setcsr(_mm_getcsr()|0x3fu);
    }
    const Result r=transform205(p);
    std::memcpy(output,&r,sizeof r);
    return sizeof r;
}

Packet packet205(unsigned lane,unsigned seed,bool trace=false,bool latch=false)
{
    Packet p{};
    p.lane=lane; p.seed=seed; p.latch=latch; p.trace=trace;
    for (unsigned i=0;i<128u;++i) p.words[i]=seed*701u+13u*i;
    return p;
}

struct Pool205 {
    gt6_v86_pool* pool;
    explicit Pool205(unsigned mode=GT6_W86_FIFO) : pool(nullptr)
    {
        gt6_v86_config config{};
        config.workers=1; config.vspu=1; config.sched=mode;
        pool=gt6_v86_create(&config,1u);
        CHECK205(pool);
    }
    ~Pool205() { for (auto& x:go) x.store(true,std::memory_order_release); gt6_v86_destroy(pool); }
};

gt6_v86_ticket post205(gt6_v86_pool* pool,const Packet& p,uint64_t producer,uint64_t lease=2000000u,
                       uint32_t urgent=0u,uint64_t epoch=1u)
{
    gt6_v86_ticket ticket{};
    const auto deadline=gt6_v86_now_us()+lease;
    CHECK205(await205([&] { return gt6_v86_book189(pool,epoch,deadline,&ticket); }));
    CHECK205(await205([&] { return gt6_v86_activate205(pool,ticket,leaf205,seal205,&p,10u,urgent,0u,producer); }));
    return ticket;
}

gt6_v86_ticket ordinary205(gt6_v86_pool* pool,const Packet& p,uint32_t urgent=0u)
{
    gt6_v86_ticket ticket{};
    CHECK205(await205([&] { return gt6_v86_submit_leaf(pool,1u,GT6_V86_SPU,leaf205,{&p,sizeof p},
                                      10u,gt6_v86_now_us()+2000000u,urgent,&ticket); }));
    return ticket;
}

void idle205(gt6_v86_pool* pool)
{
    CHECK205(await205([&] {
        gt6_v86_counters c{};
        return gt6_v86_stats(pool,&c) && !c.pending && !c.running;
    }));
}

void equals205(const Result& got,const Packet& p)
{
    const auto expected=transform205(p);
    CHECK205(!std::memcmp(&got,&expected,sizeof got));
}

void two_owners205(unsigned repetitions)
{
    Pool205 fixture;
    auto* const pool=fixture.pool;
    for (unsigned i=0;i<repetitions;++i) {
        reset205();
        const auto blocker=packet205(0u,i,true,true);
        const auto first=packet205(1u,100u+i,true,false);
        const auto second=packet205(2u,200u+i,true,true);
        const auto block_ticket=ordinary205(pool,blocker);
        CHECK205(await205([] { return arrived[0].load(std::memory_order_acquire); }));
        std::atomic<bool> first_post{false}, second_post{false}, first_taken{false};
        std::thread one([&] {
            auto mutable_input=first;
            const auto t=post205(pool,mutable_input,11u);
            mutable_input.words[0]^=1u;
            first_post.store(true,std::memory_order_release);
            CHECK205(await205([] { return arrived[2].load(std::memory_order_acquire); }));
            const unsigned fp=_mm_getcsr();
            Result r{};
            r.words[0]=0xcafeu;
            CHECK205(gt6_v86_take205(pool,t,&r,sizeof r,match205,&first,22u)==-2 && r.words[0]==0xcafeu);
            CHECK205(!gt6_v86_take204(pool,t,&r,sizeof r,match205,&first) && r.words[0]==0xcafeu);
            int taken=-2;
            CHECK205(await205([&] { taken=gt6_v86_take205(pool,t,&r,sizeof r,match205,&first,11u); return taken!=-2; }));
            CHECK205(taken==1 && _mm_getcsr()==fp);
            equals205(r,first);
            CHECK205(gt6_v86_take205(pool,t,&r,sizeof r,match205,&first,11u)==-2);
            first_taken.store(true,std::memory_order_release);
        });
        std::thread two([&] {
            CHECK205(await205([&] { return first_post.load(std::memory_order_acquire); }));
            const auto t=post205(pool,second,22u);
            second_post.store(true,std::memory_order_release);
            CHECK205(await205([&] { return first_taken.load(std::memory_order_acquire); }));
            Result r{};
            r.words[0]=123u;
            int canceled=-2;
            CHECK205(await205([&] { canceled=gt6_v86_take205(pool,t,&r,sizeof r,match205,&second,22u);
                                   return canceled!=-2; }));
            CHECK205(canceled==0 && r.words[0]==123u);
            go[2].store(true,std::memory_order_release);
        });
        CHECK205(await205([&] { return second_post.load(std::memory_order_acquire); }));
        go[0].store(true,std::memory_order_release);
        one.join();
        two.join();
        idle205(pool);
        CHECK205(fp_at_entry[1].load()==fp_at_entry[2].load());
        Result r{};
        CHECK205(gt6_v86_take_leaf(pool,block_ticket,&r,sizeof r)==sizeof r);
        equals205(r,blocker);
    }
    gt6_v86_group205 stats{};
    CHECK205(gt6_v86_group_stats205(pool,&stats) && stats.pairs==repetitions &&
             stats.combined==repetitions && stats.early_taken==repetitions);
    std::printf("GROUP_OWNERS205 OWNERS=2 PAIRS=%llu COMBINED=%llu EARLY=%llu CANCEL=%u\n",
                (unsigned long long)stats.pairs,(unsigned long long)stats.combined,
                (unsigned long long)stats.early_taken,repetitions);
}

void priority205()
{
    reset205();
    Pool205 fixture(GT6_W86_DEADLINE);
    auto* const pool=fixture.pool;
    const auto blocker=packet205(0u,7u,true,true);
    const auto first=packet205(1u,8u,true,true);
    const auto second=packet205(2u,9u,true,false);
    const auto urgent=packet205(3u,10u,true,false);
    ordinary205(pool,blocker);
    CHECK205(await205([] { return arrived[0].load(std::memory_order_acquire); }));
    const auto a=post205(pool,first,1u,1500000u), b=post205(pool,second,2u);
    go[0].store(true,std::memory_order_release);
    CHECK205(await205([] { return arrived[1].load(std::memory_order_acquire); }));
    const auto c=ordinary205(pool,urgent,1u);
    go[1].store(true,std::memory_order_release);
    idle205(pool);
    CHECK205(order[1].load()<order[3].load() && order[3].load()<order[2].load());
    Result x{}, y{}, z{};
    CHECK205(gt6_v86_take205(pool,a,&x,sizeof x,match205,&first,1u)==1);
    CHECK205(gt6_v86_take205(pool,b,&y,sizeof y,match205,&second,2u)==1);
    CHECK205(gt6_v86_take_leaf(pool,c,&z,sizeof z)==sizeof z);
    equals205(x,first); equals205(y,second); equals205(z,urgent);
    gt6_v86_group205 stats{};
    CHECK205(gt6_v86_group_stats205(pool,&stats) && stats.pairs==1u && stats.yielded==1u && !stats.combined);
}

void guards205()
{
    reset205();
    Pool205 fixture;
    auto* const pool=fixture.pool;
    const auto input=packet205(1u,23u);
    const auto stale=post205(pool,input,1u);
    idle205(pool);
    Result r{};
    r.words[0]=417u;
    const auto other=packet205(1u,24u);
    CHECK205(gt6_v86_take205(pool,stale,&r,sizeof r,match205,&other,1u)==-1 && r.words[0]==417u);

    const auto old=post205(pool,input,1u);
    CHECK205(gt6_v86_advance(pool,2u));
    CHECK205(gt6_v86_take205(pool,old,&r,sizeof r,match205,&input,1u)==-2 && r.words[0]==417u);
    idle205(pool);
    const uint64_t end=gt6_v86_now_us()+200000u;
    gt6_v86_ticket exp{};
    CHECK205(await205([&] { return gt6_v86_book189(pool,2u,end,&exp); }));
    CHECK205(gt6_v86_activate205(pool,exp,leaf205,seal205,&input,10u,0u,0u,1u));
    idle205(pool);
    CHECK205(await205([&] { return gt6_v86_now_us()>end; }));
    CHECK205(gt6_v86_take205(pool,exp,&r,sizeof r,match205,&input,1u)==0 && r.words[0]==417u);
    std::puts("GROUP_GUARDS205 WRONG_OWNER=PASS PRIORITY=PASS STALE=PASS EPOCH=PASS EXPIRED=PASS");
}

struct Arm205 { uint64_t cycles=0, posted=0, received=0, local=0, sum=0; };

void arm205(bool grouped,Arm205& totals,gt6_v86_group205& stats,gt6_v86_counters& work)
{
    constexpr unsigned owners=3u, rounds=2400u;
    Pool205 fixture;
    auto* const pool=fixture.pool;
    std::atomic<unsigned> ready{0};
    std::atomic<bool> start{false};
    Arm205 sides[owners];
    std::thread threads[owners];
    for (unsigned id=0;id<owners;++id) threads[id]=std::thread([&,id] {
        auto& s=sides[id];
        const uint64_t producer=id+1u;
        ready.fetch_add(1,std::memory_order_release);
        CHECK205(await205([&] { return start.load(std::memory_order_acquire); }));
        ULONG64 first,last;
        CHECK205(QueryThreadCycleTime(GetCurrentThread(),&first));
        for (unsigned i=0;i<rounds;++i) {
            const auto input=packet205(id,id*rounds+i);
            gt6_v86_ticket ticket{};
            const bool booked=gt6_v86_book189(pool,1u,gt6_v86_now_us()+2000u,&ticket)!=0;
            const bool posted=booked && (grouped
                ? gt6_v86_activate205(pool,ticket,leaf205,seal205,&input,8u,0u,0u,producer)
                : gt6_v86_activate204(pool,ticket,leaf205,seal205,&input,8u,0u,0u));
            s.posted+=posted;
            const Result independent=transform205(packet205(id,input.seed^0x12345u));
            Result r{};
            const int taken=posted ? (grouped
                ? gt6_v86_take205(pool,ticket,&r,sizeof r,match205,&input,producer)
                : gt6_v86_take204(pool,ticket,&r,sizeof r,match205,&input)) : 0;
            if (booked && (!posted || taken==-2)) gt6_v86_release187(pool,ticket);
            CHECK205(taken!=-1);
            if (taken==1) ++s.received;
            else { ++s.local; r=transform205(input); }
            for (unsigned j=0;j<64u;++j) s.sum+=r.words[j]+uint64_t(independent.words[j]);
        }
        CHECK205(QueryThreadCycleTime(GetCurrentThread(),&last) && last>first);
        s.cycles=last-first;
    });
    CHECK205(await205([&] { return ready.load(std::memory_order_acquire)==owners; }));
    start.store(true,std::memory_order_release);
    for (auto& t:threads) t.join();
    // Reap deferred retirements with a dormant booking, outside the sample.
    CHECK205(await205([&] {
        gt6_v86_ticket ticket{};
        if (gt6_v86_book189(pool,1u,gt6_v86_now_us()+3000u,&ticket)) gt6_v86_release187(pool,ticket);
        return gt6_v86_stats(pool,&work) && !work.pending && !work.running;
    }));
    CHECK205(gt6_v86_group_stats205(pool,&stats));
    for (const auto& s:sides) {
        totals.cycles+=s.cycles; totals.posted+=s.posted; totals.received+=s.received;
        totals.local+=s.local; totals.sum+=s.sum;
    }
}

void bench205()
{
    const ULONGLONG deadline=GetTickCount64()+25000u;
    for (unsigned pair=0;pair<4u;++pair) {
        Arm205 a[2]{};
        gt6_v86_group205 group[2]{};
        gt6_v86_counters work[2]{};
        const unsigned first=pair&1u;
        arm205(first!=0,a[first],group[first],work[first]);
        arm205(first==0,a[first^1u],group[first^1u],work[first^1u]);
        CHECK205(GetTickCount64()<deadline && a[0].sum==a[1].sum &&
                 a[0].received+a[0].local==a[1].received+a[1].local);
        std::printf("PAIR=%u ORDER=%s A_CYCLES=%llu B_CYCLES=%llu A_POST=%llu B_POST=%llu "
                    "A_TAKE=%llu B_TAKE=%llu A_LOCAL=%llu B_LOCAL=%llu A_WORKER=%llu B_WORKER=%llu "
                    "B_PAIRS=%llu B_COMBINED=%llu B_EARLY=%llu B_YIELDED=%llu B_REFUSED=%llu EXACT=1\n",
                    pair,first?"BA":"AB",(unsigned long long)a[0].cycles,(unsigned long long)a[1].cycles,
                    (unsigned long long)a[0].posted,(unsigned long long)a[1].posted,
                    (unsigned long long)a[0].received,(unsigned long long)a[1].received,
                    (unsigned long long)a[0].local,(unsigned long long)a[1].local,
                    (unsigned long long)work[0].executed_spu,(unsigned long long)work[1].executed_spu,
                    (unsigned long long)group[1].pairs,(unsigned long long)group[1].combined,
                    (unsigned long long)group[1].early_taken,(unsigned long long)group[1].yielded,
                    (unsigned long long)group[1].refused);
    }
}
}

int main(int argc,char** argv)
{
    if (argc==2 && !std::strcmp(argv[1],"--bench-205")) { bench205(); return 0; }
    if (argc!=1) return 2;
    two_owners205(32u);
    priority205();
    guards205();
    return 0;
}
