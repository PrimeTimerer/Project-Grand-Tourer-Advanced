/* Run the production bridge with private owner LS and the real executor. */
#include "gt6_wave2_0186.cpp"
#include "gt6_input_plan_0206.h"
#include <algorithm>
#include <array>
#include <cinttypes>
#include <thread>

extern "C" {
void test_pipe_init206(void);
void test_pipe_prepare206(unsigned, unsigned);
int test_pipe_owner206(unsigned, unsigned, unsigned);
unsigned test_pipe_compare206(unsigned, uint64_t*, unsigned);
void test_pipe_stats206(uint64_t[8]);
void test_pipe_owners207(unsigned);
void test_pipe_prepare208(unsigned, unsigned);
int test_pipe_owner208(unsigned, unsigned, unsigned);
unsigned test_pipe_startup208(void);
void test_pipe_stats208(uint64_t[5]);
}

namespace {
#define REQUIRE206(cond) do { if (!(cond)) { \
    std::fprintf(stderr, "PIPE206 failure %d: %s\n", __LINE__, #cond); std::abort(); \
} } while (0)

constexpr unsigned owner_capacity = 8;
unsigned owner_count=4;

// Reuse identity tuples only. Context timestamps, destination, LS and
// simultaneous scheduling are synthetic and confer no runtime speed claim.
struct Identity206 {
    uint64_t run,submit,jgen,dma,plan;
    uint32_t race,view,present,owner,generation,link;
};
Identity206 retained206[16]{};
int cohort_index206=-1;
bool rollback206=false;
bool fixture207=false;
bool fixture208=false;
bool rollback208=false;

void load_keys206(bool wide=false)
{
    Gt6InputPlan206 planner;
    FILE* f=std::fopen("keys206.txt","rb");
    REQUIRE206(f);
    for (unsigned i=0;i<16u;++i) {
        auto& t=retained206[i];
        REQUIRE206(std::fscanf(f,"%" SCNu64 " %" SCNu64 " %" SCNu64 " %" SCNu64
            " %u %u %u %u %u %u",&t.run,&t.submit,&t.jgen,&t.dma,&t.race,&t.view,
            &t.present,&t.owner,&t.generation,&t.link)==10);
        t.plan=planner.announce(t.run,t.race,t.view,t.present,t.owner,t.generation,t.submit,wide);
        REQUIRE206(t.plan && t.plan==retained206[i&~(wide ? 7u : 3u)].submit);
    }
    REQUIRE206(!std::fclose(f));
}
void bind206(unsigned owner)
{
    const auto& t=retained206[4u*static_cast<unsigned>(cohort_index206)+owner];
    const uint32_t address=0x80000u+4u*owner;
    const uint64_t scope=1000u+owner;
    gcm_tls192.module=249; gcm_tls192.tick[3]=40;
    gcm_tls192.run=t.run; gcm_tls192.scope=scope; gcm_tls192.generation=t.jgen; gcm_tls192.dma=t.dma;
    gcm_tls192.link=t.link; gcm_tls192.address=address;
    gcm_tls199={t.submit,10,20,t.run,scope,t.jgen,t.dma,t.link,address};
    gcm_tls206={t.run,scope,t.jgen,t.dma,20,0,0,0,t.link,address,t.owner,t.generation,t.race,t.view,t.plan};
    gt6_v86_car206 car{};
    REQUIRE206(car_identity206(car) && car.input_plan==t.plan && car.owner==t.owner);
}

struct Arm206 {
    uint64_t cycles{}, wall{}, pipe[8]{};
    uint64_t lead[5]{};
    gt6_v86_input206 input{};
    gt6_v86_queue204 queue{};
    gt6_v86_cohort207 wide{};
};

void settle206()
{
    const uint64_t deadline = gt6_v86_now_us() + 250000u;
    do {
        gt6_v86_counters state206{};
        REQUIRE206(gt6_v86_stats(pool, &state206));
        if (!state206.running) {
            if (!state206.pending) return;
            gt6_v86_ticket reap{};
            if (gt6_v86_book189(pool, 1u, gt6_v86_now_us() + 2000u, &reap))
                gt6_v86_release187(pool, reap);
        }
        std::this_thread::yield();
    } while (gt6_v86_now_us() < deadline);
    REQUIRE206(false);
}

Arm206 run206(unsigned arm, unsigned mode, unsigned count, bool measure, bool prior_lead=false)
{
    if (fixture207) cohort207=fixture208 ? arm!=0u : arm==2u;
    const bool use_lead=(arm==2u || prior_lead) && !rollback208;
    if (fixture208) REQUIRE206(!_putenv_s("GT6_JOB_LEAD_0208",use_lead ? "1" : "0"));
    const unsigned selected = arm ? mode : 0u;
    job_state.store(selected, std::memory_order_relaxed);
    upper_state.store(selected, std::memory_order_relaxed);
    batch_state.store(selected, std::memory_order_relaxed);
    gt6_v86_input206 input_before{};
    gt6_v86_queue204 queue_before{};
    gt6_v86_cohort207 wide_before{};
    uint64_t before[8]{};
    uint64_t lead_before[5]{};
    REQUIRE206(gt6_v86_input_stats206(pool, &input_before));
    REQUIRE206(gt6_v86_queue_stats204(pool, &queue_before));
    REQUIRE206(gt6_v86_cohort_stats207(pool,&wide_before));
    test_pipe_stats206(before);
    test_pipe_stats208(lead_before);

    std::atomic<unsigned> ready{0};
    std::atomic<bool> go{false};
    struct Owner206 { ULONG64 cycles; LONGLONG first, last; } owners[owner_capacity]{};
    auto run_owner = [&](unsigned owner) {
        if (cohort_index206>=0) bind206(owner);
        ready.fetch_add(1u, std::memory_order_release);
        while (!go.load(std::memory_order_acquire)) std::this_thread::yield();
        const HANDLE thread = GetCurrentThread();
        ULONG64 c0{}, c1{};
        LARGE_INTEGER q0{}, q1{};
        if (measure) REQUIRE206(QueryPerformanceCounter(&q0) && QueryThreadCycleTime(thread, &c0));
        REQUIRE206((fixture208 ? test_pipe_owner208 : test_pipe_owner206)(arm, owner, count));
        if (measure) {
            REQUIRE206(QueryThreadCycleTime(thread, &c1) && QueryPerformanceCounter(&q1));
            owners[owner] = {c1-c0, q0.QuadPart, q1.QuadPart};
        }
    };
    std::array<std::thread, owner_capacity> threads;
    for (unsigned owner = 0; owner < owner_count; ++owner)
        threads[owner] = std::thread(run_owner, owner);
    while (ready.load(std::memory_order_acquire) != owner_count) std::this_thread::yield();
    go.store(true, std::memory_order_release);
    for (unsigned owner=0;owner<owner_count;++owner) threads[owner].join();
    settle206();

    Arm206 result{};
    LONGLONG first = owners[0].first, last = owners[0].last;
    for (unsigned i=0;i<owner_count;++i) {
        const auto& owner=owners[i];
        result.cycles += owner.cycles;
        first = std::min(first, owner.first);
        last = std::max(last, owner.last);
    }
    result.wall = static_cast<uint64_t>(last - first);
    test_pipe_stats206(result.pipe);
    test_pipe_stats208(result.lead);
    for (unsigned i = 0; i < 8; ++i) result.pipe[i] -= before[i];
    for (unsigned i = 0; i < 5; ++i) result.lead[i] -= lead_before[i];
    REQUIRE206(gt6_v86_input_stats206(pool, &result.input));
    result.input.offered -= input_before.offered;
    result.input.admitted -= input_before.admitted;
    result.input.batches -= input_before.batches;
    result.input.members -= input_before.members;
    result.input.early -= input_before.early;
    result.input.refused -= input_before.refused;
    result.input.certified -= input_before.certified;
    result.input.car_batches -= input_before.car_batches;
    result.input.car_members -= input_before.car_members;
    result.input.preplanned -= input_before.preplanned;
    result.input.plan_batches -= input_before.plan_batches;
    result.input.plan_members -= input_before.plan_members;
    result.input.started_members -= input_before.started_members;
    result.input.started_batches -= input_before.started_batches;
    result.input.wakes -= input_before.wakes;
    REQUIRE206(gt6_v86_queue_stats204(pool, &result.queue));
    result.queue.posted -= queue_before.posted;
    result.queue.claimed -= queue_before.claimed;
    REQUIRE206(gt6_v86_cohort_stats207(pool,&result.wide));
    result.wide.dispatches-=wide_before.dispatches;
    result.wide.claimed-=wide_before.claimed;
    result.wide.started-=wide_before.started;
    result.wide.slot_scans-=wide_before.slot_scans;
    result.wide.yielded-=wide_before.yielded;

    const auto* p = result.pipe;
    REQUIRE206(p[0]+p[1] == p[2]+p[3]+p[4]+p[5]+p[6]);
    REQUIRE206(!p[4] && !p[6]);
    REQUIRE206(arm ? (p[0] && p[1]) : !(p[0]+p[1]+result.queue.posted+result.input.offered));
    REQUIRE206(result.queue.posted == p[0]+p[1]-p[2]+result.lead[4] && (!arm || result.queue.posted));
    REQUIRE206(p[3] <= result.queue.claimed && result.queue.claimed <= result.queue.posted);
    const auto& input = result.input;
    REQUIRE206(!arm || rollback206 || input.admitted);
    REQUIRE206(!rollback206 || !input.offered);
    if (cohort_index206>=0) {
        REQUIRE206(input.certified==input.admitted && input.preplanned==input.admitted &&
                   input.car_batches==input.batches && input.plan_batches==input.batches &&
                   input.plan_members==input.members);
    } else REQUIRE206(!input.certified && !input.car_batches && !input.car_members);
    // A yielded ticket may join another packet without a second admission.
    REQUIRE206(input.admitted <= input.offered && input.members <= input.admitted+result.wide.yielded);
    REQUIRE206((input.batches == 0u) == (input.members == 0u));
    REQUIRE206(2u * input.batches <= input.members &&
               input.members <= (cohort207 ? owner_capacity : 4u) * input.batches);
    REQUIRE206(input.started_members<=input.members && input.started_batches<=input.batches &&
               2u*input.started_batches<=input.started_members && input.wakes<=input.admitted);
    REQUIRE206(!input.batches || input.largest >= 2u);
    REQUIRE206(cohort207 ? (result.wide.dispatches && result.wide.started<=result.wide.claimed &&
                         result.wide.started==result.queue.claimed &&
                         result.wide.claimed<=input.admitted+result.wide.yielded) :
                        !result.wide.dispatches);
    if (fixture208) {
        const auto* early=result.lead;
        REQUIRE206(early[1]==early[2]+early[4] && early[0]>=early[1]);
        REQUIRE206(use_lead ? early[2]>0u : !early[0]);
    }
    return result;
}

void seed207(bool wide)
{
    Gt6InputPlan206 planner;
    for (unsigned i=0;i<owner_count;++i) {
        auto& t=retained206[i];
        t={77u,100u+i,200u+i,300u+i,0u,1u,3u,25u,101u+i,9u,1000u+i};
        t.plan=planner.announce(t.run,t.race,t.view,t.present,t.owner,t.generation,t.submit,wide);
        REQUIRE206(t.plan==retained206[i&~(wide ? 7u : 3u)].submit);
    }
}

void arms207(unsigned mode,bool measure,bool keys)
{
    constexpr unsigned order[][3]={{0,1,2},{1,2,0},{2,0,1},{2,1,0},{1,0,2},{0,2,1}};
    const unsigned count=measure ? 51u : 34u;
    LARGE_INTEGER hz{};
    if (measure) REQUIRE206(QueryPerformanceFrequency(&hz));
    const ULONGLONG deadline=GetTickCount64()+20000u;
    cohort_index206=0;
    gcm_trace192=1;
    for (unsigned pair=0;pair<(measure ? 6u : keys ? 2u : 1u);++pair) {
        Arm206 s[3];
        for (unsigned arm:order[pair]) {
            if (keys) {
                load_keys206(fixture208 || arm==2u);
                // Two disjoint groups of eight from a single retained present.
                // Cost runs expose only five guest producers at a time.
                cohort_index206=int((pair&1u)*2u);
            } else seed207(fixture208 || arm==2u);
            (fixture208 ? test_pipe_prepare208 : test_pipe_prepare206)(arm,count);
            s[arm]=run206(arm,mode,count,measure);
        }
        uint64_t vertices{};
        for (unsigned arm=1;arm<3u;++arm)
            REQUIRE206(!test_pipe_compare206(count,&vertices,arm));
        if (measure) REQUIRE206(GetTickCount64()<deadline);
        for (unsigned arm:order[pair]) {
            const auto& a=s[arm];
            std::printf("%s PAIR=%u ARM=%u MODE=%u OWNERS=%u CASES=%u VERTICES=%" PRIu64
                        " OWNER_CYCLES=%" PRIu64 " WALL=%" PRIu64 " HZ=%" PRIu64
                        " OFFERED=%" PRIu64 " ADMITTED=%" PRIu64 " CLAIMED=%" PRIu64
                        " TAKEN=%" PRIu64 " CANCEL=%" PRIu64 " STALE=%" PRIu64
                        " LATE=%" PRIu64 " BAD=%" PRIu64 " BATCHES=%" PRIu64
                        " MEMBERS=%" PRIu64 " MULTI_STARTED=%" PRIu64
                        " WIDE_DISPATCHES=%" PRIu64 " WIDE_CLAIMED=%" PRIu64
                        " WIDE_STARTED=%" PRIu64 " SCANS=%" PRIu64 " YIELDED=%" PRIu64
                        " EARLY_OFFER=%" PRIu64 " EARLY_ADMIT=%" PRIu64 " EARLY_ENTER=%" PRIu64
                        " STARTUP_US=%" PRIu64 " EARLY_ABANDON=%" PRIu64 " DIFF=0\n",
                        fixture208 ? "ARMS208" : "ARMS207",pair,arm,mode,owner_count,count*owner_count,vertices,
                        a.cycles,a.wall,static_cast<uint64_t>(hz.QuadPart),
                        a.input.offered,a.input.admitted,a.queue.claimed,a.pipe[3],a.pipe[2],
                        a.pipe[4],a.pipe[5],a.pipe[6],a.input.batches,a.input.members,
                        a.input.started_batches,a.wide.dispatches,a.wide.claimed,a.wide.started,
                        a.wide.slot_scans,a.wide.yielded,
                        a.lead[0],a.lead[1],a.lead[2],a.lead[3],a.lead[4]);
        }
    }
}
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const bool measured_keys208=!std::strcmp(argv[1],"--bench-keys208");
    const bool keys208=measured_keys208 || !std::strcmp(argv[1],"--keys208");
    const bool benchkeys=measured_keys208 || !std::strcmp(argv[1],"--bench-keys207");
    const bool keys207=benchkeys || !std::strcmp(argv[1],"--keys207");
    const bool bench207=benchkeys || !std::strcmp(argv[1],"--bench-input207");
    const bool bench208=!std::strcmp(argv[1],"--bench-input208");
    const bool shadow208=!std::strcmp(argv[1],"--shadow208");
    rollback208=!std::strcmp(argv[1],"--rollback208");
    fixture208=keys208 || bench208 || shadow208 || rollback208 || !std::strcmp(argv[1],"--check208");
    fixture207=fixture208 || keys207 || bench207 || !std::strcmp(argv[1],"--check207") || !std::strcmp(argv[1],"--shadow207");
    const bool measure = bench207 || bench208 || !std::strcmp(argv[1], "--bench-input206");
    const unsigned mode = shadow208 || !std::strcmp(argv[1], "--shadow") || !std::strcmp(argv[1],"--shadow207") ? 2u : 1u;
    const bool replay=!std::strcmp(argv[1],"--keys");
    rollback206=!std::strcmp(argv[1],"--rollback");
    if (!fixture207 && !measure && !rollback206 && !replay && mode != 2u && std::strcmp(argv[1], "--check")) return 2;
    REQUIRE206(!_putenv_s("GT6_JOB_PIPE_0204", mode == 2u ? "2" : "1") &&
               !_putenv_s("GT6_JOB_GROUP_0205", "0") &&
               !_putenv_s("GT6_JOB_INPUT_0206", rollback206 ? "0" : "1") &&
               !_putenv_s("GT6_JOB_COHORT_0207", fixture207 ? "1" : "0") &&
               !_putenv_s("GT6_BODY_LOCAL_0204", "1") &&
               !_putenv_s("GT6_JOB_BOOK_0201", "1") &&
               !_putenv_s("GT6_JOB_STANDBY_0204", "0") &&
               !_putenv_s("GT6_JOB_PREWAKE_0203", "0") &&
               !_putenv_s("GT6_UPPER_BACKOFF_0188", "0") &&
               !_putenv_s("GT6_VH_WORKERS", "1") &&
               !_putenv_s("GT6_VH_SCHED", "1") &&
               !_putenv_s("GT6_VH_VERIFY", "0") &&
               !_putenv_s("GT6_VH_TRACE", "0"));
    // Synthetic identity proofs are tested separately from the real
    // lifted loop workload. Never label a CPU thread as a verified car.
    gcm_trace192=1;
    gcm_tls192.module=249; gcm_tls192.tick[3]=40;
    gcm_tls192.run=1; gcm_tls192.scope=2; gcm_tls192.generation=3; gcm_tls192.dma=4;
    gcm_tls192.link=0x10000; gcm_tls192.address=0x20000;
    gcm_tls199={8,10,20,1,2,3,4,0x10000,0x20000};
    gcm_tls206={1,2,3,4,20,0,0,0,0x10000,0x20000,5,6,7,8,100};
    gt6_v86_car206 key{};
    REQUIRE206(car_identity206(key) && key.owner==5 && key.generation==6 && key.input_plan==100);
    ++gcm_tls192.dma; REQUIRE206(!car_identity206(key)); --gcm_tls192.dma;
    ++gcm_tls199.generation; REQUIRE206(!car_identity206(key)); --gcm_tls199.generation;
    gcm_tls192.tick[4]=50; REQUIRE206(!car_identity206(key));
    gcm_tls192={}; gcm_tls199={}; gcm_tls206={}; gcm_trace192=0;
    test_pipe_init206();
    if (fixture208 && !measure) {
        const unsigned verified=test_pipe_startup208();
        REQUIRE206(verified==34u);
        std::printf("STARTUP208 PACKETS=%u STALE_ROWS=%u STALE_STARTUP=%u MASK_REJECTED=%u TIMING=0\n",
                    verified,verified,verified,verified);
    }
    gt6_wave2_start();
    REQUIRE206(pool && !group205 && batch204 && (input206!=rollback206) && cohort207==fixture207);
    if (fixture207) {
        REQUIRE206(!gcm_trace192 && !gt6_job189_book(1));
        if (!measure) {
            // Exercise the actual bridge before the sealing callback. No
            // identity, a stale scope and a missing plan must not copy LS.
            gcm_trace192=1;
            job_state.store(mode,std::memory_order_relaxed);
            for (unsigned reject=0;reject!=3;++reject) {
                gcm_tls192={}; gcm_tls199={}; gcm_tls206={};
                if (reject) {
                    gcm_tls192.module=249; gcm_tls192.tick[3]=40;
                    gcm_tls192.run=1; gcm_tls192.scope=2; gcm_tls192.generation=3; gcm_tls192.dma=4;
                    gcm_tls192.link=0x10000; gcm_tls192.address=0x20000;
                    gcm_tls199={8,10,20,1,2,3,4,0x10000,0x20000};
                    gcm_tls206={1,2,3,4,20,0,0,0,0x10000,0x20000,5,6,7,8,100};
                    if (reject==1u) ++gcm_tls192.scope;
                    else gcm_tls206.input_plan=0;
                }
                const auto id=gt6_job189_book(1);
                REQUIRE206(id);
                const auto compute=[](const void*,uint32_t,void*,uint32_t)->uint32_t { std::abort(); };
                const auto seal=[](const void*,void*,uint32_t)->uint32_t { std::abort(); };
                REQUIRE206(!gt6_job204_activate(id,compute,seal,&key,8u));
                gt6_batch187_finish(id,0);
                REQUIRE206(!lookup187(id));
            }
            gcm_tls192={}; gcm_tls199={}; gcm_tls206={}; gcm_trace192=0;
            std::puts("REJECT207 MISSING=1 STALE_SCOPE=1 NO_PLAN=1 SEAL_CALLS=0");
        }
        owner_count=benchkeys ? 5u : owner_capacity;
        test_pipe_owners207(owner_count);
        arms207(mode,measure,keys207 || keys208);
        if (keys208) std::puts("IDENTITY208 KEYS=16 PLANS=2 SYNTHETIC_LS=1");
        else if (keys207) std::puts("IDENTITY207 KEYS=16 PLANS=2 SYNTHETIC_LS=1");
        gt6_wave2_stop();
        return 0;
    }
    if (replay) { load_keys206(); gcm_trace192=1; }
    LARGE_INTEGER hz{};
    if (measure) REQUIRE206(QueryPerformanceFrequency(&hz));
    const ULONGLONG deadline = GetTickCount64() + 9000u;
    const unsigned count = measure ? 51u : 34u;
    for (unsigned pair = 0; pair < (measure || replay ? 4u : 1u); ++pair) {
        if (replay) cohort_index206=static_cast<int>(pair);
        const unsigned first = pair & 1u;
        test_pipe_prepare206(0, count);
        test_pipe_prepare206(1, count);
        Arm206 s[2];
        s[first] = run206(first, mode, count, measure);
        s[first^1u] = run206(first^1u, mode, count, measure);
        uint64_t vertices{};
        REQUIRE206(test_pipe_compare206(count, &vertices, 1u) == 0);
        if (measure) REQUIRE206(GetTickCount64() < deadline);
        const auto& b = s[1];
        std::printf("PAIR=%u ORDER=%s MODE=%u OWNERS=%u CASES=%u VERTICES=%" PRIu64
                    " A_CYCLES=%" PRIu64 " B_CYCLES=%" PRIu64 " A_WALL=%" PRIu64
                    " B_WALL=%" PRIu64 " HZ=%" PRIu64 " ATTEMPT_13220=%" PRIu64
                    " ATTEMPT_13790=%" PRIu64 " POSTED=%" PRIu64 " CLAIMED=%" PRIu64
                    " TAKEN=%" PRIu64 " CANCEL=%" PRIu64 " LATE=%" PRIu64
                    " STALE=%" PRIu64 " BAD=%" PRIu64 " OFFERED=%" PRIu64
                    " ADMITTED=%" PRIu64 " BATCHES=%" PRIu64 " MEMBERS=%" PRIu64
                    " LARGEST=%" PRIu64 " EARLY=%" PRIu64 " REFUSED=%" PRIu64
                    " STARTED=%" PRIu64 " MULTI=%" PRIu64 " WAKES=%" PRIu64 " DIFF=0\n",
                    pair, first ? "BA" : "AB", mode, owner_count, owner_count * count, vertices,
                    s[0].cycles, b.cycles, s[0].wall, b.wall, static_cast<uint64_t>(hz.QuadPart),
                    b.pipe[0], b.pipe[1], b.queue.posted, b.queue.claimed, b.pipe[3],
                    b.pipe[2], b.pipe[5], b.pipe[4], b.pipe[6], b.input.offered,
                    b.input.admitted, b.input.batches, b.input.members, b.input.largest,
                    b.input.early, b.input.refused, b.input.started_members, b.input.started_batches,
                    b.input.wakes);
    }
    gt6_wave2_stop();
    if (replay) std::puts("IDENTITY206 KEYS=16 PLANS=4 SYNTHETIC_LS=1 TIMING=0");
    return 0;
}
