// Real owner/worker bridge. Only identity tuples are replayed from the
// retained trace. Register, LS, focus and phase timings are synthetic.
#define main inputs206_compat_main
#include "test_inputs_0206.cpp"
#undef main

extern "C" void test_boundary210(int open) {
    if (graph210) gt6_vehicle_production210.signal(open!=0);
}

namespace {
using Hub=Gt6VehicleHub210;
using Packet210=Gt6VehicleHub210::Packet;
uint64_t waiting210(uint32_t ea) { return ea==0x80000u ? 101u : 0u; }
Hub::Root root210(const Identity206& k) {
    return {k.run,k.submit,k.plan,k.race,k.view,k.present,k.owner,k.generation,
            k.owner+0x10000u,1u,0u};
}
void replay210() {
    load_keys206(true);
    Gt6InputPlan206 plan;
    uint64_t first=0;
    std::array<unsigned,16> indices{};
    for (unsigned i=0;i<16;++i) indices[i]=i;
    std::sort(indices.begin(),indices.end(),[](unsigned a,unsigned b){
        return retained206[a].submit<retained206[b].submit;
    });
    for (auto i:indices) {
        auto& k=retained206[i];
        k.plan=plan.announce(k.run,k.race,k.view,k.present,k.owner,k.generation,k.submit,true,true);
        if (!first) first=k.plan;
        REQUIRE206(first && first==k.plan);
        REQUIRE206(gt6_vehicle_production210.publish(root210(k)));
    }
    REQUIRE206(plan.size==16);
    const auto& k=retained206[0];
    REQUIRE206(!plan.announce(k.run,k.race,k.view,k.present,k.owner,k.generation+1u,
                             k.submit+1u,true,true));
    REQUIRE206(!plan.announce(k.run,k.race,k.view,k.present,0xeffffu,1,k.submit+1u,true,true));
}
void contracts210() {
    Hub h;
    Hub::Lease a,b;
    cohort_index206=0;
    bind206(0);
    const auto p=Packet210::current();
    const auto r=root210(retained206[0]);
    REQUIRE206(!h.acquire(a,p) && h.publish(r) && !h.publish(r));
    REQUIRE206(h.acquire(a,p) && h.current(a) && !h.acquire(b,p));
    auto changed=p;
    ++changed.address;
    REQUIRE206(!h.acquire(b,changed));
    bind206(1);
    auto q=Packet210::current();
    REQUIRE206(h.publish(root210(retained206[1])));
    const auto ea=q.address;
    q.address=p.address;
    REQUIRE206(!h.acquire(b,q));
    q.address=ea;
    REQUIRE206(h.acquire(b,q) && h.current(b) && !h.current(a));
    h.release(b);
    bind206(0);
    REQUIRE206(h.current(a));
    ++gcm_tls192.dma; REQUIRE206(!h.current(a)); --gcm_tls192.dma;
    ++gcm_tls206.owner_gen; REQUIRE206(!h.current(a)); --gcm_tls206.owner_gen;
    ++gcm_tls199.submit; REQUIRE206(!h.current(a)); --gcm_tls199.submit;
    ++gcm_tls192.tick[4]; REQUIRE206(!h.current(a)); --gcm_tls192.tick[4];
    ++gcm_tls206.race; REQUIRE206(!h.current(a)); --gcm_tls206.race;
    ++gcm_tls206.view; REQUIRE206(!h.current(a)); --gcm_tls206.view;
    ++gcm_tls206.input_plan; REQUIRE206(!h.current(a)); --gcm_tls206.input_plan;
    auto next=r;
    next.submit+=512u;
    REQUIRE206(h.publish(next) && !h.current(a));
    h.release(a);
    REQUIRE206(!h.acquire(a,p));
    bind206(1);
    REQUIRE206(h.acquire(b,q));
    h.rebind(q.owner);
    REQUIRE206(!h.current(b));
    h.release(b);
    REQUIRE206(!h.acquire(b,q));
    bind206(2);
    const auto other=Packet210::current();
    REQUIRE206(h.publish(root210(retained206[2])) && h.acquire(a,other));
    h.reset();
    REQUIRE206(!h.current(a));
    h.release(a);
    REQUIRE206(!h.acquire(a,other));
    bind206(0);
    if (gt6_vehicle_production210.boundary.load()) {
        test_boundary210(1);
        const auto original=reserved210;
        REQUIRE206(original && gt6_job189_book(0)==original && !reserved210);
        gt6_batch187_finish(original,0);
        test_boundary210(1);
        REQUIRE206(reserved210);
        test_boundary210(0);
        REQUIRE206(!reserved210);
        // Force an expired lease without sleeping or tuning a deadline.
        test_boundary210(1);
        const auto expired=reserved210;
        auto* pending=lookup187(expired);
        REQUIRE206(expired && pending);
        pending->posted=gt6_v86_now_us()-2000u;
        const auto replacement=gt6_job189_book(0);
        REQUIRE206(!reserved210 && !lookup187(expired) && replacement!=expired);
        if (replacement) gt6_batch187_finish(replacement,0);
        test_boundary210(1);
        REQUIRE206(reserved210);
        ++gcm_tls192.scope;
        REQUIRE206(!gt6_job189_book(0) && !reserved210);
        --gcm_tls192.scope;
        std::puts("PREBOOK_GUARDS_0210 EXPIRED=DENY SCOPE=DENY");
    }
    // Selection refuses missing evidence before reserving capacity or
    // copying any bytes. Loss after selection is checked again at seal.
    REQUIRE206(!gt6_job189_book(1));
    ++gcm_tls192.scope;
    REQUIRE206(!gt6_job189_book(0));
    --gcm_tls192.scope;
    const auto ticket=gt6_job189_book(0);
    REQUIRE206(ticket);
    ++gcm_tls206.owner_gen;
    const auto abort_fn=[](const void*,uint32_t,void*,uint32_t)->uint32_t { std::abort(); };
    const auto abort_seal=[](const void*,void*,uint32_t)->uint32_t { std::abort(); };
    REQUIRE206(!gt6_job204_activate(ticket,abort_fn,abort_seal,&p,2u));
    gt6_batch187_finish(ticket,0);
    --gcm_tls206.owner_gen;
    settle206();
    std::puts("GRAPH_GUARDS_0210 SAME_OWNER=DENY SAME_DEST=DENY DISTINCT=ALLOW WRAP=DENY CHANGED=DENY SEAL_CALLS=0");
}
void stress210() {
    Hub h;
    std::atomic<uint32_t> acquired{},wrong{},busy{};
    for (const auto& k:retained206) REQUIRE206(h.publish(root210(k)));
    std::thread ts[8];
    for (unsigned i=0;i<8;++i)
        ts[i]=std::thread([&,i] {
            bind206(i%4u);
            const auto p=Packet210::current();
            const uint32_t mask=1u<<(i%4u);
            for (unsigned j=0;j<6144;++j) {
                Hub::Lease l;
                if (!h.acquire(l,p)) continue;
                if ((busy.fetch_or(mask)&mask) || !h.current(l)) ++wrong;
                ++acquired;
                busy.fetch_and(~mask);
                h.release(l);
            }
        });
    for (auto& t:ts) t.join();
    REQUIRE206(acquired && !wrong && !busy && h.accepted==acquired &&
        h.conflicts+h.unmatched+h.accepted==49152u);
    std::printf("GRAPH_STRESS_0210 ATTEMPTS=49152 LEASES=%u REJECTS=%llu DUPLICATE=0 STALE=0\n",
        acquired.load(),h.conflicts.load()+h.unmatched.load());
}

void cancellation212() {
    Hub h;
    cohort_index206=0;
    bind206(0);
    const auto p=Packet210::current();
    Hub::Lease first,other;
    REQUIRE206(h.publish(root210(retained206[0])) && h.acquire(first,p));
    bind206(1);
    const auto q=Packet210::current();
    REQUIRE206(h.publish(root210(retained206[1])) && h.acquire(other,q) && h.current(other));
    h.rebind(p.owner);
    REQUIRE206(h.current(other));
    bind206(0);
    REQUIRE206(!h.current(first));
    h.release(first);
    REQUIRE206(!h.acquire(first,p));
    bind206(1);
    REQUIRE206(h.current(other));
    h.reset();
    REQUIRE206(!h.current(other));
    h.release(other);
    REQUIRE206(!h.acquire(other,q));
    std::puts("GRAPH_CANCEL_0212 REBOUND=DENY OTHER=LIVE SCENE_RESET=DENY");
}

void admission212() {
    gt6_v86_config cfg{};
    cfg.workers=cfg.vspu=1;
    auto* local=gt6_v86_create(&cfg,1);
    REQUIRE206(local);
    const auto expiry=gt6_v86_now_us()+10000000u;
    const auto book=[&](uint64_t key,gt6_v86_ticket* ticket) {
        for (unsigned attempt=0;attempt<64;++attempt) {
            if (gt6_v86_book210(local,1,expiry,key,ticket)) return true;
            SwitchToThread();
        }
        return false;
    };
    gt6_v86_ticket tickets[GT6_V86_MAX_BATCH]{},empty{},replacement{};
    for (unsigned i=0;i<GT6_V86_MAX_BATCH;++i)
        REQUIRE206(book(i+1u,tickets+i) && tickets[i].slot==i);
    REQUIRE206(!gt6_v86_book210(local,1,expiry,99,&empty) && !empty.generation);
    gt6_v86_counters counts{};
    REQUIRE206(gt6_v86_stats(local,&counts) && counts.pending==GT6_V86_MAX_BATCH && !counts.running);
    REQUIRE206(gt6_v86_retire(local,tickets[1]) && gt6_v86_retire(local,tickets[3]));
    REQUIRE206(book(99,&replacement) && replacement.slot==1u && replacement.generation!=tickets[1].generation);
    REQUIRE206(!gt6_v86_retire(local,tickets[1]));
    // The retired slot still has a private snapshot in flight. First free
    // moves to slot 3 until that old producer releases its seal lease.
    struct Seal212 { HANDLE entered, resume; } seal{
        CreateEventW(nullptr,TRUE,FALSE,nullptr), CreateEventW(nullptr,TRUE,FALSE,nullptr)};
    REQUIRE206(seal.entered && seal.resume);
    const auto snapshot=[](const void* owner,void* packet,uint32_t cap)->uint32_t {
        const auto& events=*static_cast<const Seal212*>(owner);
        REQUIRE206(cap && SetEvent(events.entered));
        REQUIRE206(WaitForSingleObject(events.resume,5000u)==WAIT_OBJECT_0);
        *static_cast<uint8_t*>(packet)=1;
        return 1;
    };
    const auto forbidden=[](const void*,uint32_t,void*,uint32_t)->uint32_t { std::abort(); };
    const gt6_v86_car206 car{1,1,1,1,1,1};
    std::thread producer([&] {
        REQUIRE206(!gt6_v86_activate_car206(local,replacement,forbidden,snapshot,&seal,1,0,99,&car));
    });
    REQUIRE206(WaitForSingleObject(seal.entered,5000u)==WAIT_OBJECT_0);
    REQUIRE206(gt6_v86_retire(local,replacement));
    gt6_v86_ticket peer{};
    REQUIRE206(book(100,&peer) && peer.slot==3u);
    REQUIRE206(SetEvent(seal.resume));
    producer.join();
    REQUIRE206(CloseHandle(seal.entered) && CloseHandle(seal.resume));
    REQUIRE206(gt6_v86_retire(local,peer));
    REQUIRE206(book(101,&peer) && peer.slot==1u && gt6_v86_retire(local,peer));
    REQUIRE206(gt6_v86_stats(local,&counts) && counts.pending==GT6_V86_MAX_BATCH-2u);
    REQUIRE206(gt6_v86_advance(local,2) && !gt6_v86_retire(local,tickets[0]));
    REQUIRE206(gt6_v86_stats(local,&counts) && !counts.pending && !counts.running);
    gt6_v86_destroy(local);
    const char* setting=std::getenv("GT6_VH_BOOK_SCAN_0212");
    std::printf("BOOK_SCAN_0212 ACTIVE=%d CAPACITY=%u FIRST_FREE=1 STALE_RETIRE=DENY EPOCH=PASS SEAL_HELD=PASS\n",
                int(!setting || std::strcmp(setting,"0")), unsigned(GT6_V86_MAX_BATCH));
}
}

int main(int argc,char** argv) {
    if (argc!=2) return 2;
    if (!std::strcmp(argv[1],"--nopool")) {
        REQUIRE206(!_putenv_s("GT6_VH_WORKERS","0"));
        REQUIRE206(gt6_plan_enabled206() && gt6_cohort_enabled207() && !gt6_vehicle_graph210_enabled());
        std::puts("GRAPH_0210 NO_POOL=1 PROVENANCE=0");
        return 0;
    }
    const bool measure=!std::strcmp(argv[1],"--bench210");
    const bool wake=!std::strcmp(argv[1],"--wake");
    const bool off=!std::strcmp(argv[1],"--off");
    const unsigned mode=!std::strcmp(argv[1],"--shadow") ? 2u : 1u;
    if (!off && !measure && !wake && mode==1u && std::strcmp(argv[1],"--graph")) return 2;
    for (const char* s:{"GT6_JOB_INPUT_0206","GT6_JOB_COHORT_0207","GT6_JOB_BOOK_0201",
                         "GT6_BODY_LOCAL_0204","GT6_INPUT_PLAN_0206","GT6_VH_WORKERS"})
        REQUIRE206(!_putenv_s(s,"1"));
    for (const char* s:{"GT6_VH_TRACE","GT6_VH_VERIFY","GT6_JOB_PREWAKE_0203",
                         "GT6_JOB_STANDBY_0204","GT6_UPPER_BACKOFF_0188"})
        REQUIRE206(!_putenv_s(s,"0"));
    REQUIRE206(!_putenv_s("GT6_VH_SCHED","2") && !_putenv_s("GT6_JOB_PIPE_0204",mode==2u?"2":"1"));
    REQUIRE206(!_putenv_s("GT6_VH_GRAPH_0210",off?"0":"1"));
    test_pipe_init206();
    gt6_wave2_start();
    REQUIRE206(pool && cohort207 && batch204 && graph210==!off);
    fixture207=fixture208=true;
    owner_count=measure ? 5u : 8u;
    test_pipe_owners207(owner_count);
    __atomic_store_n(&gcm_wait_query210,waiting210,__ATOMIC_RELEASE);
    replay210();
    if (!off && !measure && !wake) { contracts210(); stress210(); cancellation212(); admission212(); }
    if (wake) prewake203=true;
    const unsigned order[][3]={{0,1,2},{1,2,0},{2,0,1},{2,1,0},{1,0,2},{0,2,1}};
    LARGE_INTEGER hz{};
    if (measure) REQUIRE206(QueryPerformanceFrequency(&hz));
    const unsigned count=measure ? 51u : 34u;
    const auto until=GetTickCount64()+24000u;
    for (unsigned trial=0;trial<(measure ? 6u:2u);++trial) {
        cohort_index206=(trial&1u) ? 2 : 0;
        for (unsigned arm:order[trial]) {
            graph210=arm==2 && !off;
            gcm_trace192=!graph210;
            REQUIRE206(!_putenv_s("GT6_JOB_WIDE_0210", graph210 ? "1" : "0"));
            test_pipe_prepare208(arm,count);
        }
        Arm206 arms[3]{};
        for (unsigned arm:order[trial]) {
            graph210=arm==2 && !off;
            gcm_trace192=!graph210;
            REQUIRE206(!_putenv_s("GT6_JOB_WIDE_0210",graph210?"1":"0"));
            arms[arm]=run206(arm,mode,count,measure,arm==1u);
        }
        uint64_t n=0;
        for (unsigned arm=1;arm<=2;++arm) REQUIRE206(!test_pipe_compare206(count,&n,arm));
        for (unsigned arm=0;arm<3;++arm) {
            const auto& a=arms[arm];
            std::printf("GRAPH_TRIAL_0210 TRIAL=%u ARM=%u CASES=%u VERTICES=%llu CYCLES=%llu WALL=%llu HZ=%llu ADMITTED=%llu TAKEN=%llu LATE=%llu SCANS=%llu BAD=%llu DIFF=0\n",
                trial,arm,count*owner_count,n,a.cycles,a.wall,static_cast<uint64_t>(hz.QuadPart),
                a.input.admitted,a.pipe[3],a.pipe[5],a.wide.slot_scans,a.pipe[6]);
        }
        if (measure) REQUIRE206(GetTickCount64()<until);
    }
    graph210=!off;
    gt6_v86_graph210 g{};
    REQUIRE206(gt6_v86_graph_stats210(pool,&g));
    REQUIRE206(off ? !g.booked && !g.solo_hints && !g.targeted :
        g.booked && g.targeted && g.solo_hints && g.solo_claims<=g.solo_hints);
    if (wake) {
        uint64_t alerts=0,joined=0;
        REQUIRE206(gt6_v86_alert203_stats(pool,&alerts,&joined) && alerts && alerts<=g.booked);
        std::printf("WAKE_0210 ALERTS=%llu BOOKED=%llu\n",alerts,g.booked);
    }
    const auto prepared=graph_stats210.prepared.load();
    REQUIRE206(prepared==graph_stats210.transferred.load()+graph_stats210.abandoned.load());
    REQUIRE206(gt6_vehicle_production210.boundary.load() ? prepared && graph_stats210.transferred : !prepared);
    std::printf("BOOK_0210 PREPARED=%llu TRANSFER=%llu ABANDON=%llu\n",
        prepared,graph_stats210.transferred.load(),graph_stats210.abandoned.load());
    gt6_wave2_stop();
    std::printf("GRAPH_0210 ENABLED=%d OWNERS=16 PLANS=1 TIMING=%d MODE=%u BOOKED=%llu TARGETED=%llu SOLO=%llu DIFF=0 SYNTHETIC_LS=1\n",
        int(!off),int(measure),mode,g.booked,g.targeted,g.solo_claims);
    return 0;
}
