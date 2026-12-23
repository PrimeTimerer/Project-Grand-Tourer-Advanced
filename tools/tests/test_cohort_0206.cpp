/* Exercise the real 0206 executor with bounded, worker-side latches. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "gt6_vspu_executor.h"
#include "gt6_input_plan_0206.h"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <xmmintrin.h>

namespace {
#define CHECK206(ok) do { if (!(ok)) { std::fprintf(stderr,"COHORT206 line=%d %s\n",__LINE__,#ok); std::abort(); } } while (0)

template<class F> bool await206(F ready)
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
constexpr unsigned fixture_lanes=8u;
std::atomic<bool> arrived[fixture_lanes]{}, go[fixture_lanes]{};
std::atomic<unsigned> sequence{0}, order[fixture_lanes]{};
std::atomic<unsigned> fp_at_entry[fixture_lanes]{};

void reset206()
{
    sequence.store(0,std::memory_order_relaxed);
    for (unsigned i=0;i<fixture_lanes;++i) {
        arrived[i].store(false,std::memory_order_relaxed);
        go[i].store(false,std::memory_order_relaxed);
        order[i].store(0,std::memory_order_relaxed);
        fp_at_entry[i].store(0,std::memory_order_relaxed);
    }
}

uint32_t seal206(const void* owner,void* packet,uint32_t cap)
{
    if (cap<sizeof(Packet)) return 0;
    std::memcpy(packet,owner,sizeof(Packet));
    return sizeof(Packet);
}

int match206(const void* owner,const void* packet,uint32_t bytes)
{
    return bytes==sizeof(Packet) && !std::memcmp(owner,packet,bytes);
}

Result transform206(const Packet& p)
{
    Result r{};
    for (uint32_t i=0;i<64u;++i)
        r.words[i]=(p.words[i]*UINT32_C(0x9e3779b9)) ^ (p.words[i+64u]+p.seed+i);
    return r;
}

uint32_t leaf206(const void* input,uint32_t bytes,void* output,uint32_t cap)
{
    if (bytes!=sizeof(Packet) || cap<sizeof(Result)) return 0;
    Packet p{};
    std::memcpy(&p,input,sizeof p);
    if (p.trace) {
        CHECK206(p.lane<fixture_lanes);
        fp_at_entry[p.lane].store(_mm_getcsr(),std::memory_order_relaxed);
        order[p.lane].store(sequence.fetch_add(1,std::memory_order_relaxed)+1u,std::memory_order_relaxed);
        arrived[p.lane].store(true,std::memory_order_release);
        if (p.latch) CHECK206(await206([&] { return go[p.lane].load(std::memory_order_acquire); }));
        // Prove the executor isolates FP state between logical leaves.
        _mm_setcsr(_mm_getcsr()|0x3fu);
    }
    const Result r=transform206(p);
    std::memcpy(output,&r,sizeof r);
    return sizeof r;
}

Packet packet206(unsigned lane,unsigned seed,bool trace=false,bool latch=false)
{
    Packet p{};
    p.lane=lane; p.seed=seed; p.latch=latch; p.trace=trace;
    for (unsigned i=0;i<128u;++i) p.words[i]=seed*701u+13u*i;
    return p;
}

struct Pool206 {
    gt6_v86_pool* pool;
    explicit Pool206(unsigned mode=GT6_W86_FIFO) : pool(nullptr)
    {
        gt6_v86_config config{};
        config.workers=1; config.vspu=1; config.sched=mode;
        pool=gt6_v86_create(&config,1u);
        CHECK206(pool);
    }
    ~Pool206() { for (auto& x:go) x.store(true,std::memory_order_release); gt6_v86_destroy(pool); }
};

constexpr uint64_t lease206 = 2000000u;
constexpr uint32_t untouched206 = 0xface206u;

gt6_v86_ticket book206(gt6_v86_pool* pool, uint64_t owner, uint64_t deadline, uint64_t epoch=1u,
                       bool wide=false)
{
    gt6_v86_ticket t{};
    const auto book=wide ? gt6_v86_book207 : gt6_v86_book206;
    CHECK206(await206([&] { return book(pool,epoch,deadline,owner,&t); }));
    return t;
}

void activate206(gt6_v86_pool* pool, gt6_v86_ticket t, const Packet& p, uint64_t owner)
{
    CHECK206(await206([&] { return gt6_v86_activate206(pool,t,leaf206,seal206,&p,10u,0u,owner); }));
}

gt6_v86_ticket ordinary206(gt6_v86_pool* pool, const Packet& p, uint32_t urgent=0u)
{
    gt6_v86_ticket t{};
    const auto deadline=gt6_v86_now_us()+lease206;
    CHECK206(await206([&] {
        return gt6_v86_submit_leaf(pool,1u,GT6_V86_SPU,leaf206,{&p,sizeof p},
                                   10u,deadline,urgent,&t);
    }));
    return t;
}

void wait_lane206(unsigned lane)
{
    CHECK206(await206([&] { return arrived[lane].load(std::memory_order_acquire); }));
}

void release_lane206(unsigned lane)
{
    go[lane].store(true,std::memory_order_release);
}

unsigned cohort_lane206(unsigned rank, unsigned size)
{
    unsigned member=0;
    CHECK206(await206([&] {
        for (unsigned lane=1u;lane<=size;++lane) {
            if (arrived[lane].load(std::memory_order_acquire) && order[lane].load()==rank) {
                member=lane;
                return true;
            }
        }
        return false;
    }));
    return member;
}

void idle206(gt6_v86_pool* pool)
{
    CHECK206(await206([&] {
        gt6_v86_counters c{};
        return gt6_v86_stats(pool,&c) && !c.pending && !c.running;
    }));
}

void result206(gt6_v86_pool* pool, gt6_v86_ticket t, const Packet& p, uint64_t owner, int expected)
{
    Result result{};
    result.words[0]=untouched206;
    const Result sentinel=result;
    const unsigned fp=_mm_getcsr();
    CHECK206(gt6_v86_take205(pool,t,&result,sizeof result,match206,&p,owner)==expected);
    CHECK206(_mm_getcsr()==fp);
    const auto correct=transform206(p);
    const auto& reference=expected==1 ? correct : sentinel;
    CHECK206(!std::memcmp(&result,&reference,sizeof result));
}

void cohort206()
{
    reset206();
    Pool206 fixture;
    auto* const pool=fixture.pool;
    const auto blocker=ordinary206(pool,packet206(0u,11u,true,true));
    wait_lane206(0u);

    Gt6InputPlan206 input_plan;
    uint64_t batch[17]{};
    for (unsigned i=1;i<=16u;++i) {
        batch[i]=input_plan.announce(77,1,3,25,100u+i,9,100000u+i);
        CHECK206(batch[i]==100001u+((i-1u)&~3u));
        CHECK206(batch[i]==input_plan.announce(77,1,3,25,100u+i,9,200000u+i));
    }
    CHECK206(!input_plan.announce(77,1,3,25,117,9,101));
    CHECK206(!input_plan.announce(77,1,3,25,101,10,102));
    CHECK206(input_plan.announce(77,1,3,26,101,10,103)==103);
    CHECK206(input_plan.announce(77,1,4,26,102,10,104)==104);
    CHECK206(input_plan.announce(77,2,4,26,103,10,105)==105);
    CHECK206(input_plan.announce(78,2,4,26,104,10,106)==106);
    input_plan.busy.test_and_set(std::memory_order_acquire);
    CHECK206(!input_plan.announce(78,2,4,26,105,10,107));
    input_plan.busy.clear(std::memory_order_release);
    Packet packets[5]{}, live[5]{};
    gt6_v86_ticket tickets[5]{};
    const auto deadline=gt6_v86_now_us()+lease206;
    for (unsigned lane=1u;lane<=4u;++lane)
        tickets[lane]=book206(pool,lane,deadline);
    for (unsigned lane=1u;lane<=4u;++lane) {
        packets[lane]=packet206(lane,11u+lane,true,true);
        live[lane]=packets[lane];
        const uint64_t wrong_owner=lane==4u ? 1u : lane+1u;
        CHECK206(!gt6_v86_activate206(pool,tickets[lane],leaf206,seal206,&live[lane],
                                      10u,0u,wrong_owner));
        const gt6_v86_car206 car{77,1,3,100u+lane,9,batch[lane]};
        CHECK206(await206([&] { return gt6_v86_activate_car206(pool,tickets[lane],leaf206,
            seal206,&live[lane],10u,0u,lane,&car); }));
        live[lane].words[0]^=1u;
    }
    release_lane206(0u);
    unsigned execution[4]{};
    for (unsigned i=0;i<4u;++i) {
        execution[i]=cohort_lane206(i+2u,4u);
        if (i<3u) release_lane206(execution[i]);
    }

    gt6_v86_input206 claimed{};
    CHECK206(gt6_v86_input_stats206(pool,&claimed));
    CHECK206(claimed.admitted==4u && claimed.batches==1u &&
             claimed.members==4u && claimed.largest==4u && claimed.certified==4u &&
             claimed.car_batches==1u && claimed.car_members==4u &&
             claimed.preplanned==4u && claimed.plan_batches==1u && claimed.plan_members==4u);
    const unsigned first=execution[0], second=execution[1], third=execution[2], last=execution[3];
    for (const unsigned lane:execution)
        CHECK206(fp_at_entry[lane].load()==fp_at_entry[first].load());
    result206(pool,tickets[first],packets[first],second,-2);
    result206(pool,tickets[first],packets[first],first,1);
    result206(pool,tickets[first],packets[first],first,-2);
    result206(pool,tickets[second],live[second],second,-1);
    result206(pool,tickets[third],packets[third],third,1);

    // The last producer may disappear with its leaf still in flight.
    gt6_v86_release187(pool,tickets[last]);
    result206(pool,tickets[last],packets[last],last,-2);
    release_lane206(last);
    idle206(pool);
    result206(pool,tickets[last],packets[last],last,-2);
    Result ignored{};
    CHECK206(gt6_v86_take_leaf(pool,blocker,&ignored,sizeof ignored)==sizeof ignored);

    gt6_v86_input206 stats{};
    CHECK206(gt6_v86_input_stats206(pool,&stats) && stats.early>=2u);
    std::printf("COHORT206 ADMITTED=%llu BATCHES=%llu MEMBERS=%llu LARGEST=%llu EARLY=%llu\n",
                static_cast<unsigned long long>(stats.admitted),static_cast<unsigned long long>(stats.batches),
                static_cast<unsigned long long>(stats.members),static_cast<unsigned long long>(stats.largest),
                static_cast<unsigned long long>(stats.early));
}

void priority206(bool wide=false)
{
    reset206();
    Pool206 fixture(GT6_W86_DEADLINE);
    auto* const pool=fixture.pool;
    ordinary206(pool,packet206(0u,21u,true,true));
    wait_lane206(0u);
    const Packet packets[]={Packet{},packet206(1u,22u,true,true),packet206(2u,23u,true,true)};
    const auto deadline=gt6_v86_now_us()+lease206;
    const gt6_v86_ticket tickets[]={gt6_v86_ticket{},book206(pool,1u,deadline,1u,wide),
                                   book206(pool,2u,deadline,1u,wide)};
    for (unsigned lane=1u;lane<=2u;++lane) {
        const gt6_v86_car206 car{77,1,3,100u+lane,9,401};
        CHECK206(await206([&] {
            return gt6_v86_activate_car206(pool,tickets[lane],leaf206,seal206,
                &packets[lane],10u,0u,lane,wide ? &car : nullptr);
        }));
    }
    release_lane206(0u);
    const unsigned first=cohort_lane206(2u,2u);
    const unsigned second=3u-first;
    const auto urgent=ordinary206(pool,packet206(5u,24u,true,false),1u);
    release_lane206(first);
    wait_lane206(5u);
    wait_lane206(second);
    CHECK206(order[first].load()<order[5].load() && order[5].load()<order[second].load());
    release_lane206(second);
    idle206(pool);
    result206(pool,tickets[first],packets[first],first,1);
    result206(pool,tickets[second],packets[second],second,1);
    Result result{};
    CHECK206(gt6_v86_take_leaf(pool,urgent,&result,sizeof result)==sizeof result);
    const auto expected=transform206(packet206(5u,24u,true,false));
    CHECK206(!std::memcmp(&result,&expected,sizeof result));
    if (wide) {
        gt6_v86_cohort207 stats{};
        CHECK206(gt6_v86_cohort_stats207(pool,&stats) && stats.yielded==1u);
    }
}

void wide207()
{
    reset206();
    Pool206 fixture;
    auto* const pool=fixture.pool;
    ordinary206(pool,packet206(0u,11u,true,true));
    wait_lane206(0u);
    Gt6InputPlan206 plan;
    gt6_v86_ticket tickets[fixture_lanes]{};
    Packet packets[fixture_lanes]{};
    const auto expiry=gt6_v86_now_us()+lease206;
    const auto short_expiry=gt6_v86_now_us()+400000u;
    for (unsigned i=1;i<fixture_lanes;++i) {
        const auto batch=plan.announce(77,1,3,25,100u+i,9,200000u+i,true);
        CHECK206(batch==200001u);
        const gt6_v86_car206 car{77,1,3,100u+i,9,batch};
        tickets[i]=book206(pool,i,i==7u ? short_expiry : expiry,1u,true);
        packets[i]=packet206(i,20u+i,true,i<3u);
        CHECK206(await206([&] { return gt6_v86_activate_car206(pool,tickets[i],leaf206,
            seal206,&packets[i],10u,0u,i,&car); }));
    }
    CHECK206(plan.announce(77,1,3,25,108,9,200008u,true)==200001u);
    CHECK206(plan.announce(77,1,3,25,109,9,200009u,true)==200009u);
    release_lane206(0u);
    wait_lane206(1u);
    gt6_v86_cohort207 stats{};
    CHECK206(gt6_v86_cohort_stats207(pool,&stats) && stats.dispatches==1u &&
             stats.claimed==7u && stats.largest==7u && stats.slot_scans==8u);
    release_lane206(1u);
    wait_lane206(2u);
    result206(pool,tickets[1],packets[1],1u,1);
    // Retiring an unstarted peer leaves the rest of the claimed prefix live.
    gt6_v86_release187(pool,tickets[5]);
    CHECK206(await206([&] { return gt6_v86_now_us()>short_expiry; }));
    release_lane206(2u);
    idle206(pool);
    CHECK206(gt6_v86_cohort_stats207(pool,&stats) && stats.started==5u);
    for (unsigned i=2;i<7u;++i) {
        if (i==4u) continue;
        result206(pool,tickets[i],packets[i],i,i==5u ? -2 : 1);
    }
    Result short_output{};
    short_output.words[0]=untouched206;
    const Result sentinel=short_output;
    CHECK206(!gt6_v86_take205(pool,tickets[4],&short_output,sizeof short_output-4u,
                              match206,&packets[4],4u));
    CHECK206(!std::memcmp(&short_output,&sentinel,sizeof sentinel));
    result206(pool,tickets[7],packets[7],7u,0);
    CHECK206(!arrived[5].load() && !arrived[7].load());
    std::puts("COHORT207 CLAIMED=7 STARTED=5 SCANNED=8 EARLY=1 CANCEL=1 EXPIRED=1 SHORT=1");
}

// A wide ticket is never a license to copy unproven local-store data,
// even when a caller bypasses the higher-level producer checks.
unsigned missing_car207()
{
    Pool206 fixture;
    auto* const pool=fixture.pool;
    unsigned copies=0;
    const auto count=[](const void* owner,void*,uint32_t)->uint32_t {
        ++*static_cast<unsigned*>(const_cast<void*>(owner));
        return 0;
    };
    const gt6_v86_car206 no_plan{77,1,3,7,9,0};
    for (unsigned i=0;i<2u;++i) {
        const auto t=book206(pool,1u,gt6_v86_now_us()+lease206,1u,true);
        CHECK206(!gt6_v86_activate_car206(pool,t,leaf206,count,&copies,10u,0u,1u,i ? &no_plan : nullptr));
        gt6_v86_release187(pool,t);
    }
    std::printf("COHORT207 REJECTED=2 UNVERIFIED_SEAL_CALLS=%u\n",copies);
    return copies;
}

void car_guards206(bool wide=false)
{
    for (unsigned k=0;k<8u;++k) {
        if (wide && (k==5u || k==7u)) continue; // Rejected before sealing.
        reset206();
        Pool206 fixture;
        auto* const pool=fixture.pool;
        const auto blocker=ordinary206(pool,packet206(0u,11u,true,true));
        wait_lane206(0u);
        const auto deadline=gt6_v86_now_us()+lease206;
        gt6_v86_ticket t[2]={book206(pool,1u,deadline,1u,wide), book206(pool,2u,deadline,1u,wide)};
        Packet p[2]={packet206(1u,44u),packet206(2u,55u)};
        gt6_v86_car206 cars[2]={{100,3,2,8,4,999},{100,3,2,9,4,999}};
        if (k==6) cars[1].input_plan=1000;
        if (k==7) cars[1].input_plan=0;
        if (k==0) cars[1].owner=8;
        if (k==1) ++cars[1].race;
        if (k==2) ++cars[1].view;
        if (k==3) ++cars[1].run;
        if (k==4) { cars[1].owner=8; ++cars[1].generation; }
        for (unsigned j=0;j<2u;++j) {
            const auto* id=(j && k==5) ? nullptr : &cars[j];
            CHECK206(await206([&]{return gt6_v86_activate_car206(pool,t[j],leaf206,seal206,
                &p[j],10u,0u,j+1u,id);}));
        }
        release_lane206(0u);
        idle206(pool);
        gt6_v86_input206 stats{};
        CHECK206(gt6_v86_input_stats206(pool,&stats) && !stats.batches && !stats.car_batches);
        for (unsigned j=0;j<2u;++j) result206(pool,t[j],p[j],j+1u,1);
        gt6_v86_release187(pool,blocker);
    }
    std::puts(wide ? "CAR207 CROSS_OWNER_GUARDS=6" :
              "CAR206 ENROLLED=16 PLANS=4 CERTIFIED_FIXTURE=4 CROSS_OWNER_GUARDS=8");
}

struct Delayed206 {
    Packet packet;
    std::atomic<bool> inside{false}, release{false};
};

uint32_t delayed206(const void* raw,void* dst,uint32_t capacity)
{
    auto& p=*static_cast<Delayed206*>(const_cast<void*>(raw));
    p.inside.store(true,std::memory_order_release);
    CHECK206(await206([&]{return p.release.load(std::memory_order_acquire);}));
    return seal206(&p.packet,dst,capacity);
}

void seal_race206()
{
    // A cancelled, half-copied input must remain leased. Exercise slot
    // selection in both ordinary and input-aware paths, including ABA.
    Pool206 fixture;
    auto* pool=fixture.pool;
    uint64_t epoch=1;
    for (unsigned i=0;i<64;++i) {
        Delayed206 d{};
        d.packet=packet206(1u,700u+i);
        const auto deadline=gt6_v86_now_us()+lease206;
        const auto old=book206(pool,1u,deadline,epoch);
        int completed=-1;
        std::thread producer([&]{
            completed=gt6_v86_activate206(pool,old,leaf206,delayed206,&d,10u,0u,1u);
        });
        CHECK206(await206([&]{return d.inside.load(std::memory_order_acquire);}));
        CHECK206(!gt6_v86_activate206(pool,old,leaf206,seal206,&d.packet,10u,0u,1u));
        if (i&1u) CHECK206(gt6_v86_advance(pool,++epoch));
        else CHECK206(gt6_v86_retire(pool,old));
        const auto replacement=book206(pool,2u,deadline,epoch);
        CHECK206(replacement.slot!=old.slot);
        gt6_v86_ticket ordinary{};
        CHECK206(await206([&]{return gt6_v86_book189(pool,epoch,deadline,&ordinary);}));
        CHECK206(ordinary.slot!=old.slot);
        CHECK206(gt6_v86_retire(pool,ordinary));
        const auto p=packet206(2u,900u+i);
        activate206(pool,replacement,p,2u);
        idle206(pool);
        d.release.store(true,std::memory_order_release);
        producer.join();
        CHECK206(!completed);
        result206(pool,replacement,p,2u,1);
        result206(pool,old,d.packet,1u,-2);
        const auto fresh=book206(pool,1u,deadline,epoch);
        CHECK206(fresh.slot==old.slot && fresh.generation!=old.generation);
        CHECK206(gt6_v86_retire(pool,fresh));
    }
    std::puts("SEAL206 CANCEL=32 EPOCH=32 REUSE=64 DOUBLE_SEAL=0 STALE=0 TORN=0");
}

void guards206()
{
    reset206();
    Pool206 fixture;
    auto* const pool=fixture.pool;
    const auto p=packet206(1u,31u);
    const auto old=book206(pool,1u,gt6_v86_now_us()+lease206);
    activate206(pool,old,p,1u);
    idle206(pool);
    CHECK206(gt6_v86_advance(pool,2u));
    result206(pool,old,p,1u,-2);

    const auto deadline=gt6_v86_now_us()+1000000u;
    const auto exp=book206(pool,1u,deadline,2u);
    activate206(pool,exp,p,1u);
    idle206(pool);
    CHECK206(await206([&] { return gt6_v86_now_us()>deadline; }));
    result206(pool,exp,p,1u,0);

    const auto replaced=book206(pool,1u,gt6_v86_now_us()+lease206,2u);
    gt6_v86_release187(pool,replaced);
    const auto next=book206(pool,1u,gt6_v86_now_us()+lease206,2u);
    CHECK206(next.generation!=replaced.generation);
    CHECK206(!gt6_v86_activate206(pool,replaced,leaf206,seal206,&p,10u,0u,1u));
    activate206(pool,next,p,1u);
    idle206(pool);
    result206(pool,next,p,1u,1);
    std::puts("COHORT_GUARDS206 OWNER=PASS BYTES=PASS CANCEL=PASS EXPIRE=PASS EPOCH=PASS URGENT=PASS");
}
}

int main()
{
    if (missing_car207()) return 7;
    cohort206();
    priority206();
    car_guards206();
    seal_race206();
    guards206();
    car_guards206(true);
    wide207();
    priority206(true);
    return 0;
}
