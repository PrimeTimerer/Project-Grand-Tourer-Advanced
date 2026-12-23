#include "gt6_wave2_0186.h"
#include "gt6_put_0187.h"
#include "gt6_spu_producer_0187.h"
#include "gt6_upper_0188.h"
#include "gt6_job_0189.h"
#include "gt6_vspu_executor.h"
#include "gt6_input_plan_0206.h"
#include "gt6_vehicle_hub.h"
#include "gt6_vehicle_hub_0210.h"
#include "ps3recomp/include/gcm_queue_hint_0210.h"
#include "ps3recomp/include/gcm_producer_0192.h"
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>

namespace {
using A=std::atomic<uint64_t>;
constexpr uint32_t tags[]={0x11b30,0x14480,0xc250,W2_VPLAN,W2_TEX,W2_PSO};
constexpr uint32_t nk=6;
uint32_t index_of(uint32_t pc) {
    for (uint32_t i=0;i<nk;++i) if (tags[i]==pc) return i;
    return nk;
}
struct alignas(64) Mesh {
    A calls{}, vertices{}, large{}, samples{}, repeats{}, unknown{};
};
struct alignas(64) Job {
    A attempts{}, issued{}, ready{}, missed{}, refused{}, discarded{}, checks{}, bad{}, reused{};
    A submitted_bytes{}, ready_bytes{};
};
struct alignas(64) Wait {
    A count{}, usec{}, spin{}, timeout{}, overlap{}, recheck{}, peak{};
};
struct alignas(64) Draw {
    A frames{}, packets{}, sampled{}, plan{}, tex{}, pso{}, copy{};
};
struct alignas(64) Profile {
    Mesh m[3];
    A img[4]{};
};
constexpr unsigned profiles=32;
Profile shards[profiles];
Profile& shard() {
    static std::atomic<unsigned> seq{0};
    static thread_local const unsigned slot=seq.fetch_add(1,std::memory_order_relaxed)%profiles;
    return shards[slot];
}
Job work[nk];
Wait waits[2];
struct Writer { A matched{},same{},unknown{}; };
Writer writers[2][4];
gt6_put_histogram<4096> put_histogram;
bool put_attribution=false;
Draw draws;
SRWLOCK draw_gate=SRWLOCK_INIT;
A dropped_draws{};
A frame_number{}, next_id{1}, invalid{};
std::atomic<uint32_t> state{0}, preferred{0}, limit[nk]{};
SRWLOCK lifetime=SRWLOCK_INIT;
gt6_v86_pool* pool=nullptr;
uint64_t tsc_start, qpc_start, frequency;
struct Guard {
    bool entered;
    Guard():entered(TryAcquireSRWLockShared(&lifetime)!=0) {}
    ~Guard() { if (entered) ReleaseSRWLockShared(&lifetime); }
};
struct Pending {
    uint64_t id, proof;
    uint32_t index, cached;
    gt6_v86_ticket work;
    unsigned char saved[2049];
};
/* Caller-owned tickets cannot be observed from another owner or consumed twice. */
thread_local Pending local[4];
uint64_t take(A& v) { return v.exchange(0,std::memory_order_relaxed); }
void add(A& v,uint64_t n=1) { v.fetch_add(n,std::memory_order_relaxed); }
uint64_t qpc() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}
const char* read_option(void*,const char* name) { return std::getenv(name); }
void sample_image(uint32_t id,uint32_t,uint32_t n) {
    add(shard().img[id==249 ? 0 : id==236 ? 1 : id==260 ? 2 : 3],n);
}
template<bool Attribution>
void sample_put(uint32_t spu,uint32_t image,uint32_t overlay,uint32_t pc,
                uint32_t kind,uint32_t status) {
    if (kind<1 || kind>2) return;
    const uint32_t owner=overlay && overlay!=UINT32_MAX ? overlay : image;
    auto& w=writers[kind-1][owner==249 ? 0 : owner==236 ? 1 : owner>255 ? 2 : 3];
    add(status==2 ? w.matched : status==1 ? w.same : w.unknown);
    if constexpr (Attribution) put_histogram.record({kind,spu,image,overlay,pc,status});
}
void sample_wait(uint32_t kind,uint32_t,uint64_t us,uint32_t hit,uint32_t timeout,uint32_t source) {
    if (kind<1 || kind>2) return;
    auto& a=waits[kind-1];
    add(a.count); add(a.usec,us); add(a.spin,hit); add(a.timeout,timeout);
    if (source==1) add(a.overlap);
    if (source==2) add(a.recheck);
    auto before=a.peak.load(std::memory_order_relaxed);
    while (us>before && !a.peak.compare_exchange_weak(before,us,std::memory_order_relaxed)) {}
}
void sample_draw(uint32_t,uint32_t count,uint64_t plan,uint64_t tex,uint64_t pso,
                 uint64_t copy,uint64_t sampled) {
    add(frame_number);
    // Commit the denominator and all four costs to the same report interval.
    if (!TryAcquireSRWLockExclusive(&draw_gate)) { add(dropped_draws); return; }
    add(draws.frames); add(draws.packets,count);
    if (sampled) {
        add(draws.sampled); add(draws.plan,plan); add(draws.tex,tex);
        add(draws.pso,pso); add(draws.copy,copy);
    }
    ReleaseSRWLockExclusive(&draw_gate);
}
}
uint32_t gt6_wave2_flags(void) { return state.load(std::memory_order_relaxed); }
void gt6_wave2_count(uint32_t pc,uint32_t n) {
    const auto k=index_of(pc);
    if (k>=3) return;
    auto& s=shard().m[k];
    add(s.calls); add(s.vertices,n);
    if (n>=65) add(s.large);
}
int gt6_wave2_sample(uint32_t pc) {
    static thread_local uint32_t rnd;
    if (!rnd) rnd=GetCurrentThreadId() ^ pc;
    rnd=rnd*1664525u+1013904223u;
    return (rnd>>24)==0;
}
int gt6_wave2_observe(uint32_t pc,const void* input,uint32_t bytes) {
    const auto k=index_of(pc);
    if (k>=3 || !(gt6_wave2_flags() & W2_TRACE)) return 0;
    auto& s=shard().m[k];
    add(s.samples);
    if (!(gt6_wave2_flags() & W2_HUB)) { add(s.unknown); return 0; }
    uint64_t token;
    int result=gt6_vehicle_hub_block(pc,input,bytes,frame_number.load(std::memory_order_relaxed),
                                      &token,nullptr,nullptr);
    if (result<0) add(s.unknown);
    if (result==1) add(s.repeats);
    return result==1;
}
int gt6_wave2_eligible(uint32_t tag,uint32_t amount) {
    const auto k=index_of(tag);
    if (k>=nk || !amount) return 0;
    if (k<3) {
        /* Pass the full count: a capped prefix alone cannot tell how much
         * suffix work can overlap. Probe smaller spans only in shadow mode.
         * 11B30 missed all twelve 1537-vertex deadlines in the offline screen. */
        const uint32_t minimum=(gt6_wave2_flags() & W2_VERIFY) ?
            (k==0 ? 48u : 64u) : (k==0 ? 2048u : 512u);
        if (amount<minimum) return 0;
    }
    /* Never commit a queue hop to every tiny request. Ramp via the previous
     * window's on-time deliveries. The probe budget stays bounded on misses. */
    static thread_local uint32_t seen[nk];
    uint32_t mask=limit[k].load(std::memory_order_relaxed);
    return mask!=UINT32_MAX && ((seen[k]++ & mask)==0);
}
uint64_t gt6_wave2_issue(uint32_t pc,w2_compute fn,const void* input,uint32_t bytes,uint32_t cost) {
    const auto k=index_of(pc);
    const auto flags=gt6_wave2_flags();
    if (k>=nk || !fn || !input || !bytes || bytes>GT6_V86_BYTES || !cost ||
        !(flags & (k<3 ? W2_VSPU : W2_PREP))) return 0;
    auto& stats=work[k];
    add(stats.attempts);
    Guard guard;
    if (!guard.entered || !pool || limit[k].load()==UINT32_MAX) { add(stats.refused); return 0; }
    Pending* p=nullptr;
    for (auto& slot:local) if (!slot.id) { p=&slot; break; }
    if (!p) { add(stats.refused); return 0; }
    p->index=k; p->cached=0; p->proof=0;
    if (k<3 && (flags & W2_REUSE)) {
        uint32_t cap=sizeof(p->saved);
        const int hit=gt6_vehicle_hub_block(pc,input,bytes,frame_number.load(),
                                          &p->proof,p->saved,&cap);
        if (hit==2) p->cached=cap;
    }
    const uint32_t domain=k<3 ? GT6_V86_SPU : GT6_V86_RSX;
    const uint64_t need=gt6_v86_now_us()+std::max<uint64_t>(100,4ull*cost);
    if (!p->cached && !gt6_v86_submit_leaf(pool,1,domain,fn,{input,bytes},cost,need,
            preferred.load(std::memory_order_relaxed)==domain ? 1u : 0u,&p->work)) {
        add(stats.refused); return 0;
    }
    add(stats.issued); add(stats.submitted_bytes,bytes);
    p->id=next_id.fetch_add(1,std::memory_order_relaxed);
    return p->id;
}
uint32_t gt6_wave2_take(uint64_t id,void* dst,uint32_t cap) {
    if (!id) return 0;
    for (auto& p:local) if (id==p.id) {
        p.id=0;
        auto& stats=work[p.index];
        Guard guard;
        if (!guard.entered || !pool) return 0;
        uint32_t n=0;
        if (p.cached) {
            if (dst && p.cached<=cap) {
                n=p.cached;
                std::memcpy(dst,p.saved,n);
                add(stats.reused);
            }
        } else {
            n=gt6_v86_take_leaf(pool,p.work,dst,cap);
            if (p.proof && n) gt6_vehicle_hub_complete_block(p.proof,dst,n);
        }
        if (!dst) add(stats.discarded);
        else if (!n) add(stats.missed);
        else { add(stats.ready); add(stats.ready_bytes,n); }
        return n;
    }
    add(invalid);
    return 0;
}
void gt6_wave2_compare(uint32_t pc,int equal) {
    const auto k=index_of(pc);
    if (k>=nk) return;
    add(work[k].checks);
    if (!equal) {
        add(work[k].bad);
        limit[k].store(UINT32_MAX);
    }
}
namespace {
/* Each producer holds its own tickets. An entire immutable batch is admitted
 * or declined together. Consumers never wait for a worker or a sibling. */
struct Batch187 {
    uint64_t id=0, posted=0;
    gt6_v86_ticket ticket{};
    uint32_t count=0, consumed=0;
#ifdef GT6_LEAD_0201_STAGED
    bool entered201=false;
#ifdef GT6_BATCH_0204_STAGED
    uint64_t producer205=0;
    Gt6VehicleHub210::Lease vehicle210;
#endif
#endif
};
thread_local Batch187 reservations187[4];
struct alignas(64) BatchStats187 {
    A attempts{}, admitted{}, tiles{}, refused{}, finished[5]{}, lead_us{}, delivered{}, skipped{};
};
BatchStats187 batch_stats;
std::atomic<unsigned> batch_state{0};
unsigned batch_request,upper_request,job_request;
bool ahead191, lead197;
#ifdef GT6_LEAD_0201_STAGED
bool lead201;
#ifdef GT6_FUSE_0202_STAGED
bool fuse202;
bool dispatch203;
bool prewake203;
#ifdef GT6_BATCH_0204_STAGED
bool batch204;
bool group205;
bool input206;
bool cohort207;
bool graph210;
thread_local uint64_t reserved210;
struct alignas(64) GraphStats210 {
    A prepared{}, transferred{}, abandoned{}, lead_us{};
};
GraphStats210 graph_stats210;
thread_local unsigned char producer_key205;
#endif
#endif
#endif
std::atomic<unsigned> job_state{0};
struct alignas(64) JobStats189 {
    A entered{}, selected{}, booked{}, refused{}, cancelled{}, armed{}, failed{}, pre_us{}, expired{};
    A prefix{}, full{}, saved{}, local{}, empty{};
};
JobStats189 job_stats;
std::atomic<unsigned> upper_state{0};
constexpr unsigned batch_active=256u;
Batch187* lookup187(uint64_t id) {
    if (id) for (auto& item:reservations187) if (item.id==id) return &item;
    return nullptr;
}
void batch_report187() {
    if (!batch_request) return;
    if (job_request) {
        auto& j=job_stats;
        std::fprintf(stderr,"[w5-job] enter=%llu selected_book=%llu booked=%llu refused=%llu cancelled=%llu armed=%llu arm_failed=%llu pre_us=%llu expired_at_select=%llu\n",
            take(j.entered),take(j.selected),take(j.booked),take(j.refused),take(j.cancelled),
            take(j.armed),take(j.failed),take(j.pre_us),take(j.expired));
        if (lead197)
            std::fprintf(stderr,"[w6-lead197] full=%llu partial=%llu worker_tiles=%llu owner_tiles=%llu no_result=%llu\n",
                take(j.full),take(j.prefix),take(j.saved),take(j.local),take(j.empty));
    }
    auto& b=batch_stats;
    std::fprintf(stderr,"[%s] pc=14480 mode=%u attempts=%llu admitted=%llu tiles=%llu refused=%llu cancelled=%llu complete=%llu stale=%llu late=%llu bad=%llu lead_us=%llu delivered=%llu\n",
        job_request ? "w5-result" : upper_request ? "w4-upper" : "w3-batch",batch_state.load(),take(b.attempts),take(b.admitted),take(b.tiles),take(b.refused),
        take(b.finished[0]),take(b.finished[1]),take(b.finished[2]),take(b.finished[3]),
        take(b.finished[4]),take(b.lead_us),take(b.delivered));
    if (upper_request)
        std::fprintf(stderr,"[%s] skipped=%llu\n",job_request ? "w5-limit" : "w4-upper-limit",take(b.skipped));
}
}
int gt6_job189_mode(void) {
    return int(job_state.load(std::memory_order_relaxed));
}
uint64_t gt6_job189_book(int at_entry) {
    if (!gt6_job189_mode()) return 0;
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED) && defined(GT6_BATCH_0204_STAGED)
    // The wide path never guesses a car from its producer thread. With no
    // provenance bridge there can be no valid group, even after selection.
    if (cohort207 && !gcm_trace192 && !graph210) return 0;
    // 4030 has no packet proof. A verified 5BA0 may already hold one
    // dormant credit by selection; hand it over once without rebooking.
    if (graph210 && at_entry) return 0;
    if (graph210 && reserved210) {
        const auto id=reserved210;
        reserved210=0;
        auto* pending=lookup187(id);
        if (pending && !pending->count && gt6_vehicle_production210.current(pending->vehicle210)) {
            const auto age=gt6_v86_now_us()-pending->posted;
            if (age<1875u) {
                add(graph_stats210.transferred);
                add(graph_stats210.lead_us,age);
                return id;
            }
        }
        if (pending) gt6_batch187_finish(id,0);
        add(graph_stats210.abandoned);
    }
#endif
    add(at_entry ? job_stats.entered : job_stats.selected);
    Guard hold;
    if (hold.entered && pool && gt6_job189_mode()) {
        for (auto& slot:reservations187) {
            if (slot.id) continue;
            const auto now=gt6_v86_now_us();
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED) && defined(GT6_BATCH_0204_STAGED)
            if (input206) {
                if (graph210 && !gt6_vehicle_production210.acquire(slot.vehicle210,
                        Gt6VehicleHub210::Packet::current())) break;
                const auto book=graph210 ? gt6_v86_book210 : cohort207 ? gt6_v86_book207 : gt6_v86_book206;
                if (!book(pool,1,now+2000u,reinterpret_cast<uintptr_t>(&producer_key205),&slot.ticket)) {
                    if (graph210) gt6_vehicle_production210.release(slot.vehicle210);
                    break;
                }
            } else
#endif
            if (!gt6_v86_book189(pool,1,now+2000u,&slot.ticket)) break;
            slot.id=slot.ticket.generation;
            slot.count=slot.consumed=0;
            slot.posted=now;
#ifdef GT6_LEAD_0201_STAGED
            slot.entered201 = lead201 && at_entry;
#ifdef GT6_BATCH_0204_STAGED
            slot.producer205=0;
#endif
#ifdef GT6_FUSE_0202_STAGED
#ifdef GT6_BATCH_0204_STAGED
            if (!input206)
#endif
            if (prewake203 && !at_entry) gt6_v86_alert203(pool,slot.ticket);
#endif
#endif
            add(job_stats.booked);
            return slot.id;
        }
    }
    add(job_stats.refused);
    return 0;
}
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED) && defined(GT6_BATCH_0204_STAGED)
static void vehicle_boundary210(bool open)
{
    if (reserved210) {
        const auto id=reserved210;
        reserved210=0;
        gt6_batch187_finish(id,0);
        add(graph_stats210.abandoned);
    }
    if (!open || !graph210 || !gt6_job189_mode()) return;
    const auto id=gt6_job189_book(0);
    if (!id) return;
    reserved210=id;
    add(graph_stats210.prepared);
    if (prewake203 && gcm_wait_priority210(gcm_tls206.address)) {
        Guard hold;
        auto* pending=lookup187(id);
        if (hold.entered && pool && pending) gt6_v86_alert203(pool,pending->ticket);
    }
}
#endif
int gt6_job189_expired(uint64_t id) {
    auto* slot=lookup187(id);
    if (!slot || slot->count) return 1;
    uint64_t limit=2000u;
#ifdef GT6_LEAD_0201_STAGED
    // The first check is at 99D0. Only a dormant entry may be renewed
    // here. Reserve 1/16 of its lease for staging, never extend a live job.
    if (slot->entered201) {
        slot->entered201=false;
        limit -= limit/16u;
#ifdef GT6_FUSE_0202_STAGED
        if (prewake203 && gt6_v86_now_us()-slot->posted<limit) {
            // The parent has now selected a guarded batch at 99D0. No
            // worker can see LS or run a leaf until the verified back edge.
            Guard hold;
            if (hold.entered && pool && gt6_job189_mode()) gt6_v86_alert203(pool,slot->ticket);
        }
#endif
    }
#endif
    if (gt6_v86_now_us()-slot->posted<limit) return 0;
    add(job_stats.expired);
    return 1;
}
static int activate_job189(Batch187* slot,w2_compute fn,const gt6_v86_span* spans,
                           uint32_t n,uint32_t cost,bool fused) {
#if !defined(GT6_LEAD_0201_STAGED) || !defined(GT6_FUSE_0202_STAGED)
    (void)fused;
#endif
    Guard hold;
    add(batch_stats.attempts);
    const auto urgent=preferred.load(std::memory_order_relaxed)==GT6_V86_SPU;
    if (!hold.entered || !pool || !gt6_job189_mode() || !(
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED)
        fused ? (dispatch203 ? gt6_v86_activate203 : gt6_v86_activate202)
            (pool,slot->ticket,fn,spans[0],cost,urgent) :
#endif
        (lead197 ? gt6_v86_activate197 : ahead191 ? gt6_v86_activate191 : gt6_v86_activate189)
            (pool,slot->ticket,fn,spans,n,cost,urgent))) {
        add(job_stats.failed);
        add(batch_stats.refused);
        return 0; // owner releases the dormant ticket on every refusal
    }
    const auto now=gt6_v86_now_us();
    add(job_stats.pre_us,now-slot->posted);
    slot->posted=now;
    slot->count=n;
    add(job_stats.armed);
    add(batch_stats.admitted);
    add(batch_stats.tiles,n);
    return 1;
}
int gt6_job189_activate(uint64_t id,w2_compute fn,const void* const* inputs,
                        const uint32_t* sizes,uint32_t n,uint32_t cost) {
    auto* slot=lookup187(id);
    if (!slot || slot->count || !fn || !inputs || !sizes || n<2 || n>4 ||
        !cost || cost>2000 || !gt6_job189_mode()) return 0;
    gt6_v86_span spans[4];
    for (uint32_t i=0;i<n;++i) spans[i]={inputs[i],sizes[i]};
    return activate_job189(slot,fn,spans,n,cost,false);
}
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED)
int gt6_job202_activate(uint64_t id,w2_compute fn,const void* input,uint32_t bytes,uint32_t cost) {
    auto* slot=lookup187(id);
    if (!fuse202 || !slot || slot->count || !fn || !input || !bytes || bytes>GT6_V86_BYTES ||
        !cost || cost>2000 || !gt6_job189_mode()) return 0;
    const gt6_v86_span span{input,bytes};
    return activate_job189(slot,fn,&span,1u,cost,true);
}
#ifdef GT6_BATCH_0204_STAGED
static bool car_identity206(gt6_v86_car206& car) {
    const auto& a=gcm_tls206;
    const auto& s=gcm_tls192;
    const auto& o=gcm_tls199;
    if ((!gcm_trace192 && !graph210) || s.module!=249u || !s.tick[3] || s.tick[4] ||
        !o.submit || !a.owner || !a.owner_gen || !a.race || !a.view || !gcm_same206(&a,&s) ||
        o.generation!=a.generation || o.run!=a.run || o.scope!=a.scope || o.dma!=a.dma ||
        o.write_qpc!=a.write || o.link!=a.link || o.address!=a.address) return false;
    car={a.run,a.race,a.view,a.owner,a.owner_gen,a.input_plan};
    return true;
}
int gt6_job204_activate(uint64_t id,w2_compute fn,gt6_batch204_seal seal,
                        const void* owner,uint32_t cost) {
    auto* slot=lookup187(id);
    if (!batch204 || !slot || slot->count || !fn || !seal || !owner || !cost || cost>2000u ||
        !gt6_job189_mode()) return 0;
    Guard hold;
    add(batch_stats.attempts);
    const auto urgent=preferred.load(std::memory_order_relaxed)==GT6_V86_SPU;
    // The existing ticket is TLS owned. Use its producer key only as a
    // number. TLS storage and the synchronous seal context do not escape.
    const uint64_t producer=(group205 || input206) ? reinterpret_cast<uintptr_t>(&producer_key205) : 0u;
    gt6_v86_car206 car{};
    const auto* identity=input206 && car_identity206(car) ? &car : nullptr;
    const bool bound=slot->vehicle210.version!=0;
    if (bound && !gt6_vehicle_production210.current(slot->vehicle210)) {
        add(job_stats.failed);
        add(batch_stats.refused);
        return 0;
    }
    // An armed self-jump outranks unrelated cars. This observation never
    // claims the ticket and never substitutes for owner-side input checks.
    const bool targeted=bound ? gcm_wait_priority210(slot->vehicle210.job.address)!=0 : urgent;
    // Retire a speculative ticket before any LS snapshot if the final
    // producer scope, generation or upstream vehicle plan was lost.
    if ((cohort207 && (!identity || !identity->input_plan)) ||
        !hold.entered || !pool || !gt6_job189_mode() || !(input206
        ? gt6_v86_activate_car206(pool,slot->ticket,fn,seal,owner,cost,targeted,producer,
                                  identity)
        : producer
        ? gt6_v86_activate205(pool,slot->ticket,fn,seal,owner,cost,urgent,dispatch203,producer)
        : gt6_v86_activate204(pool,slot->ticket,fn,seal,owner,cost,urgent,dispatch203))) {
        add(job_stats.failed);
        add(batch_stats.refused);
        return 0;
    }
    const auto now=gt6_v86_now_us();
    add(job_stats.pre_us,now-slot->posted);
    slot->posted=now;
    slot->count=1u;
    slot->producer205=producer;
    add(job_stats.armed);
    add(batch_stats.admitted);
    add(batch_stats.tiles);
    return 1;
}
uint64_t gt6_job208_startup_us(uint64_t id) {
    const auto* slot=lookup187(id);
    return slot && slot->count==1u ? gt6_v86_now_us()-slot->posted : 0u;
}
int gt6_job204_take(uint64_t id,void* out,uint32_t expected,gt6_batch204_match match,const void* owner) {
    auto* slot=lookup187(id);
    if (!batch204 || !slot || slot->count!=1u || slot->consumed || !gt6_upper188_mode()) return 0;
    Guard hold;
    if (!hold.entered || !pool || !gt6_upper188_mode()) return 0;
    if (slot->vehicle210.version && !gt6_vehicle_production210.current(slot->vehicle210)) {
        add(job_stats.empty);
        return -1; // finish releases the ticket, no private bytes imported
    }
    const int result=slot->producer205
        ? gt6_v86_take205(pool,slot->ticket,out,expected,match,owner,slot->producer205)
        : gt6_v86_take204(pool,slot->ticket,out,expected,match,owner);
    if (result!=-2) slot->ticket.generation=0;
    // The worker writes owner-private storage. Recheck again after copying
    // so a rebind during the witness cannot be committed to the guest.
    if (result>0 && slot->vehicle210.version && !gt6_vehicle_production210.current(slot->vehicle210)) {
        add(job_stats.empty);
        return -1;
    }
    if (result>0) {
        slot->consumed=1u;
        add(job_stats.full);
        add(job_stats.saved);
        add(batch_stats.delivered);
    } else add(job_stats.empty);
    return result==-2 ? 0 : result;
}
#endif
#endif
void gt6_upper188_skipped(void) {
    if (state.load(std::memory_order_relaxed) & W2_TRACE) add(batch_stats.skipped);
}
int gt6_upper188_mode(void) {
    return int(upper_state.load(std::memory_order_relaxed));
}
int gt6_upper188_collect(uint64_t id,void* out,uint32_t pitch,
                         const uint32_t* expected,uint32_t tiles) {
    auto* slot=lookup187(id);
    if (!slot || slot->count!=tiles || slot->consumed || !gt6_upper188_mode()) return 0;
    Guard hold;
    if (!hold.entered || !pool || !gt6_upper188_mode()) return 0;
    uint32_t delivered=tiles;
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED)
    if (tiles==1u) {
        if (!out || !expected || !expected[0] || expected[0]>pitch) return 0;
        const auto bytes=gt6_v86_take_leaf(pool,slot->ticket,out,expected[0]);
        slot->ticket.generation=0; // take retires ready and late leaves.
        if (bytes!=expected[0]) { add(job_stats.empty); return 0; }
        add(job_stats.full);
        add(job_stats.saved);
    } else
#endif
    if (lead197) {
        delivered=gt6_v86_collect197(pool,slot->ticket,out,pitch,expected,tiles);
        if (!delivered) { add(job_stats.empty); return 0; }
        add(delivered==tiles ? job_stats.full : job_stats.prefix);
        add(job_stats.saved,delivered);
        add(job_stats.local,tiles-delivered);
    } else if (!gt6_v86_collect188(pool,slot->ticket,out,pitch,expected,tiles)) return 0;
    // Keep only the owner's acknowledgement until LS validation and finish.
    slot->consumed=(1u<<tiles)-1u;
    slot->ticket.generation=0;
    add(batch_stats.delivered,delivered);
    return 1;
}
int gt6_batch187_mode(void) {
    return int(batch_state.load(std::memory_order_relaxed));
}
uint64_t gt6_batch187_issue(uint32_t pc,w2_compute fn,const void* const* inputs,
                            const uint32_t* sizes,uint32_t n,uint32_t cost) {
    if (!gt6_batch187_mode() || pc!=0x14480u || !fn || !inputs || !sizes ||
        n<2 || n>4 || !cost || cost>2000) return 0;
    gt6_v86_span spans[4];
    for (uint32_t i=0;i<n;++i) {
        if (!inputs[i] || !sizes[i] || sizes[i]>GT6_V86_BYTES) return 0;
        spans[i]={inputs[i],sizes[i]};
    }
    add(batch_stats.attempts);
    Guard hold;
    Batch187* free_slot=nullptr;
    for (auto& slot:reservations187) if (!slot.id) { free_slot=&slot; break; }
    if (free_slot && hold.entered && pool && gt6_batch187_mode()) {
        const uint64_t now=gt6_v86_now_us();
        const uint64_t need=now+std::max<uint64_t>(2000u,2ull*n*cost);
        const auto urgent=preferred.load(std::memory_order_relaxed)==GT6_V86_SPU;
        if (gt6_v86_reserve187(pool,1,fn,spans,n,cost,need,urgent,&free_slot->ticket)) {
            free_slot->id=free_slot->ticket.generation;
            free_slot->count=n;
            free_slot->consumed=0;
            free_slot->posted=now;
            add(batch_stats.admitted);
            add(batch_stats.tiles,n);
            return free_slot->id;
        }
    }
    add(batch_stats.refused);
    return 0;
}
uint32_t gt6_batch187_take(uint64_t id,uint32_t index,void* out,uint32_t cap) {
    Batch187* slot=lookup187(id);
    if (!slot || index>=slot->count || !gt6_batch187_mode() ||
        (slot->consumed & (1u<<index))) return 0;
    Guard hold;
    if (!hold.entered || !pool) return 0;
    const uint32_t bytes=gt6_v86_read187(pool,slot->ticket,index,out,cap);
    if (bytes) {
        slot->consumed|=1u<<index;
        add(batch_stats.delivered);
    }
    return bytes;
}
void gt6_batch187_finish(uint64_t id,uint32_t status) {
    Batch187* slot=lookup187(id);
    if (!slot) return;
    slot->id=0;
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_BATCH_0204_STAGED)
    if (slot->vehicle210.version) gt6_vehicle_production210.release(slot->vehicle210);
#endif
    if (!slot->count) {
        add(job_stats.cancelled);
        Guard hold;
        if (hold.entered && pool) gt6_v86_release187(pool,slot->ticket);
        return;
    }
    if (status>4 || (status==1 && slot->consumed!=(1u<<slot->count)-1u)) status=4;
    add(batch_stats.finished[status]);
    if (status==4) { job_state.store(0); upper_state.store(0); batch_state.store(0); }
    if (status==1 || status==3)
        add(batch_stats.lead_us,gt6_v86_now_us()-slot->posted);
    if (!slot->ticket.generation) return;
    Guard hold;
    if (hold.entered && pool) gt6_v86_release187(pool,slot->ticket);
}
namespace {
SRWLOCK reporting=SRWLOCK_INIT;
bool installed;
std::atomic<bool> automatic{false};
uint64_t last_idle, last_total;
gt6_v86_config options;
std::atomic<gt6_wave2_0190_window_fn> s_win190_sink{nullptr};
uint32_t load_workers() {
    FILETIME idle{},kernel{},user{};
    if (!GetSystemTimes(&idle,&kernel,&user)) return 0;
    const auto time=[](FILETIME t) {return (uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    const uint64_t total=time(kernel)+time(user);
    const uint64_t diff=(last_total && total>last_total) ? total-last_total : 0;
    const uint64_t rest=time(idle)-last_idle;
    last_idle=time(idle); last_total=total;
    if (!diff || rest>diff) return 0;
    const auto available=uint32_t(gt6_v86_core_cap()*rest/diff);
    return available>2 ? available-2 : 0;
}
void enable_workers(const gt6_v86_config& cfg) {
    if (!cfg.workers || (!cfg.vspu && !cfg.rsx_prep && !batch_request)) return;
    auto actual=cfg;
    if (batch_request) actual.vspu=1;
    pool=gt6_v86_create(&actual,1);
    if (!pool) return;
#if defined(GT6_BATCH_0204_STAGED) && defined(GT6_FUSE_0202_STAGED)
    const char* burst=std::getenv("GT6_JOB_STANDBY_0204");
    if (batch204 && !group205 && !input206 && (!burst || std::strcmp(burst,"0"))) gt6_v86_burst204(pool,32u);
    const char* reserve=std::getenv("GT6_VH_PREBOOK_0210");
    if (graph210 && (!reserve || !std::strcmp(reserve,"1"))) {
        gt6_vehicle_production210.boundary.store(vehicle_boundary210,std::memory_order_release);
    }
#endif
    options=cfg;
    // A batch reservation replaces the failed in-kernel split. Do not
    // dispatch a second task on a batch fallback.
    batch_state.store(batch_request);
    upper_state.store(upper_request);
    job_state.store(job_request);
    state.fetch_or((batch_request ? batch_active : (cfg.vspu ? W2_VSPU : 0u)) |
                   (cfg.rsx_prep ? W2_PREP : 0u));
}
void window(uint32_t flips,uint64_t busy_us,uint64_t halt_us) {
    const uint64_t now=qpc(), tsc=__rdtsc();
    const uint64_t win_qpc_start=qpc_start;
    const double scale=tsc>tsc_start ? 1000.0*(now-qpc_start)/frequency/(tsc-tsc_start) : 0;
    qpc_start=now; tsc_start=tsc;
    /* Rebalance the same pool, never create a second set of workers or
     * promote an individual writer merely because it signalled a wake. */
    const uint32_t pressure=options.sched==GT6_W86_DEADLINE && flips ?
        (halt_us*3>busy_us ? GT6_V86_SPU : GT6_V86_RSX) : 0;
    preferred.store(pressure,std::memory_order_relaxed);
    const bool log=(gt6_wave2_flags() & W2_TRACE)!=0;
    if (log) std::fprintf(stderr,"[w2-window] qpc_s=%.9f flips=%u busy_us=%llu halt_us=%llu workers=%u priority=%u invalid=%llu\n",
            double(now)/frequency,flips,busy_us,halt_us,options.workers,pressure,take(invalid));
    for (unsigned i=0;i<nk;++i) {
        if (log && i<3) {
            uint64_t n=0,v=0,l=0,s=0,h=0,u=0;
            for (auto& profile:shards) {
                auto& m=profile.m[i];
                n+=take(m.calls); v+=take(m.vertices); l+=take(m.large);
                s+=take(m.samples); h+=take(m.repeats); u+=take(m.unknown);
            }
            std::fprintf(stderr,"[w2-mesh] pc=%05X calls=%llu vertices=%llu n65=%llu sampled_blocks=%llu exact_repeats=%llu unknown=%llu\n",tags[i],n,v,l,s,h,u);
        }
        auto& w=work[i];
        const auto attempts=take(w.attempts), issued=take(w.issued), ready=take(w.ready);
        const auto missed=take(w.missed), refused=take(w.refused), discarded=take(w.discarded);
        const auto checks=take(w.checks),bad=take(w.bad),reused=take(w.reused);
        const auto bytes=take(w.submitted_bytes), delivered=take(w.ready_bytes);
        uint32_t mask=limit[i].load();
        if (mask!=UINT32_MAX && attempts>=16) {
            const uint32_t adjusted=ready*4>=attempts*3 ? std::max(15u,mask>>1) :
                ready*4<attempts ? std::min(4095u,(mask<<1)|1u) : mask;
            limit[i].compare_exchange_strong(mask,adjusted);
        }
        if (log) std::fprintf(stderr,"[w2-job] tag=%05X attempted=%llu posted=%llu ready=%llu missed=%llu refused=%llu unused=%llu checked=%llu bad=%llu reused=%llu bytes_in=%llu bytes_out=%llu mask=%u\n",
            tags[i],attempts,issued,ready,missed,refused,discarded,checks,bad,reused,bytes,delivered,limit[i].load());
    }
    if (!log) return;
    uint64_t a[4]{};
    for (auto& profile:shards) for (int i=0;i<4;++i) a[i]+=take(profile.img[i]);
    std::fprintf(stderr,"[w2-spu] sampling=256 img249=%llu img236=%llu img_hi=%llu other=%llu\n",a[0],a[1],a[2],a[3]);
    uint64_t hk_n[2]{}, hk_us[2]{}, hk_to[2]{}, hk_ovl[2]{};
    for (unsigned i=0;i<2;++i) {
        auto& s=waits[i];
        hk_n[i]=take(s.count); hk_us[i]=take(s.usec);
        const auto pk=take(s.peak), sp=take(s.spin);
        hk_to[i]=take(s.timeout); hk_ovl[i]=take(s.overlap);
        const auto rc=take(s.recheck);
        std::fprintf(stderr,"[w2-halt] kind=%u count=%llu total_us=%llu peak_us=%llu early_or_spin=%llu timeouts=%llu put_overlap=%llu arm_recheck=%llu\n",
                   i+1,hk_n[i],hk_us[i],pk,sp,hk_to[i],hk_ovl[i],rc);
    }
    for (unsigned kind=0;kind<2;++kind) for (unsigned group=0;group<4;++group) {
        auto& w=writers[kind][group];
        const auto hit=take(w.matched),same=take(w.same),unknown=take(w.unknown);
        if (!(hit+same+unknown)) continue;
        const char* groups[]={"249","236","HI","other"};
        std::fprintf(stderr,"[w2-put] kind=%u resident=%s satisfies=%llu unchanged_or_unmet=%llu partial=%llu\n",
            kind+1,groups[group],hit,same,unknown);
    }
    if (put_attribution) {
        const auto totals=put_histogram.drain([](const gt6_put_key& key,uint64_t count) {
            std::fprintf(stderr,"[w3-put] kind=%u spu=%u image=%u overlay=%u ctx_pc=%05X predicate=%u count=%llu\n",
                key.kind,key.spu,key.image,key.overlay,key.ctx_pc,key.predicate,count);
        });
        std::fprintf(stderr,"[w3-put-total] recorded=%llu dropped=%llu overflow=%llu initializing=%llu\n",
            totals.recorded,totals.overflow+totals.initializing,totals.overflow,totals.initializing);
    }
    batch_report187();
    AcquireSRWLockExclusive(&draw_gate);
    const auto n=take(draws.sampled),frames=take(draws.frames),packets=take(draws.packets);
    const auto v=take(draws.plan),x=take(draws.tex),p=take(draws.pso),c=take(draws.copy);
    ReleaseSRWLockExclusive(&draw_gate);
    const auto ms=n ? scale/double(n) : 0;
    std::fprintf(stderr,"[w2-rsx] frames=%llu packets=%llu sampled=%llu vplan_ms=%.6f tex_ms=%.6f pso_ms=%.6f vcopy_ms=%.6f dropped=%llu\n",
            frames,packets,n,ms*v,ms*x,ms*p,ms*c,take(dropped_draws));
    if (const auto win190 = s_win190_sink.load(std::memory_order_acquire)) {
        win190(win_qpc_start, now, frequency, flips, busy_us, halt_us,
               hk_n[0], hk_us[0], hk_n[1], hk_us[1], hk_to[1], hk_ovl[1]);
    }
}
}
void gt6_wave2_register_0190_window(gt6_wave2_0190_window_fn sink) {
    s_win190_sink.store(sink, std::memory_order_release);
}
void gt6_wave2_start(void) {
    if (installed) return;
    installed=true;
    gt6_v86_options(&options,read_option,nullptr,0);
    const char* w=std::getenv("GT6_VH_WORKERS");
    automatic=w && !std::strcmp(w,"auto");
#ifndef GT6_NO_UPPER188
#ifndef GT6_NO_JOB189
    const char* job=std::getenv("GT6_JOB_SPU_0189");
    job_request=job && !std::strcmp(job,"2") ? 2u : job && !std::strcmp(job,"1") ? 1u : 0u;
#endif
    const char* parent=std::getenv("GT6_UPPER_SPU_0188");
    upper_request=parent && !std::strcmp(parent,"2") ? 2u :
                  parent && !std::strcmp(parent,"1") ? 1u : 0u;
#endif
    const char* mode=std::getenv("GT6_SPU_BATCH_0187");
    batch_request=mode && !std::strcmp(mode,"2") ? 2u :
                  mode && !std::strcmp(mode,"1") ? 1u : 0u;
#if !defined(GT6_NO_UPPER188) && !defined(GT6_NO_JOB189)
    const char* ahead=std::getenv("GT6_JOB_AHEAD_0191");
    ahead191=ahead && (!std::strcmp(ahead,"1") || !std::strcmp(ahead,"2"));
    if (ahead191) job_request=unsigned(ahead[0]-'0');
    const char* lead=std::getenv("GT6_JOB_LEAD_0197");
    lead197=lead && (!std::strcmp(lead,"1") || !std::strcmp(lead,"2"));
    if (lead197) job_request=unsigned(lead[0]-'0');
#ifdef GT6_PREFIX_0200_STAGED
    const char* prefix=std::getenv("GT6_JOB_PREFIX_0200");
    if (prefix && (!std::strcmp(prefix,"1") || !std::strcmp(prefix,"2"))) {
        lead197=true; // Same nonblocking executor and ticket lifetime.
        job_request=unsigned(prefix[0]-'0');
    }
#endif
#ifdef GT6_LEAD_0201_STAGED
    const char* first = std::getenv("GT6_JOB_LEAD_0201");
    lead201 = first && (!std::strcmp(first,"1") || !std::strcmp(first,"2"));
    if (lead201) {
        lead197=true;
        job_request=unsigned(first[0]-'0');
    }
#ifdef GT6_FUSE_0202_STAGED
    const char* fuse = std::getenv("GT6_JOB_FUSE_0202");
    const char* early = std::getenv("GT6_JOB_EARLY_0203");
#ifdef GT6_BATCH_0204_STAGED
    const char* wide = std::getenv("GT6_JOB_BATCH_0204");
    const char* producer = std::getenv("GT6_JOB_PIPE_0204");
    const bool pipe = producer && (!std::strcmp(producer,"1") || !std::strcmp(producer,"2"));
    const char* grouping = std::getenv("GT6_JOB_GROUP_0205");
    const char* early_input=std::getenv("GT6_JOB_INPUT_0206");
    input206 = pipe && early_input && !std::strcmp(early_input,"1");
    cohort207 = input206 && gt6_cohort_enabled207();
    graph210 = cohort207 && gt6_vehicle_graph210_enabled();
    group205 = !input206 && pipe && grouping && !std::strcmp(grouping,"1");
    if (pipe) wide=producer;
    batch204 = wide && (!std::strcmp(wide,"1") || !std::strcmp(wide,"2"));
    const bool short_prefix = !batch204 && early && (!std::strcmp(early,"1") || !std::strcmp(early,"2"));
    if (batch204) fuse=wide;
#else
    const bool short_prefix = early && (!std::strcmp(early,"1") || !std::strcmp(early,"2"));
#endif
    if (short_prefix) fuse=early;
    const char* dispatch = std::getenv("GT6_JOB_DISPATCH_0203");
    bool direct_ready = short_prefix;
#ifdef GT6_BATCH_0204_STAGED
    direct_ready |= batch204;
#endif
    dispatch203 = dispatch ? !std::strcmp(dispatch,"1") : direct_ready;
    const char* alert = std::getenv("GT6_JOB_PREWAKE_0203");
    prewake203 = direct_ready && dispatch203 && (!alert || std::strcmp(alert,"0"));
    fuse202 = fuse && (!std::strcmp(fuse,"1") || !std::strcmp(fuse,"2"));
    if (fuse202) {
        lead201=lead197=true;
        job_request=unsigned(fuse[0]-'0');
    }
#endif
#endif
#endif
    if (job_request) upper_request=job_request;
    if (upper_request) batch_request=upper_request;
    if (!automatic && !options.trace && !options.vspu && !options.rsx_prep &&
        !(batch_request && options.workers)) return;
    if (automatic) load_workers();
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    frequency=f.QuadPart; qpc_start=qpc(); tsc_start=__rdtsc();
    for (unsigned i=0;i<nk;++i) limit[i].store(i<3 ? 63u : 255u);
    uint32_t flags=(options.trace ? W2_TRACE : 0u) | (options.hub ? W2_HUB : 0u) |
        (options.hub && options.reuse ? W2_REUSE : 0u) | (options.verify ? W2_VERIFY : 0u) |
        (options.gpu_verify ? W2_GPU_VERIFY : 0u);
    const char* attr=std::getenv("GT6_PUT_ATTR_0187");
    put_attribution=options.trace && (!attr || std::strcmp(attr,"0")!=0);
    const char* sample4=std::getenv("LD_STAGE_SAMPLE_0187");
    if (options.trace && (!sample4 || std::strcmp(sample4,"0")!=0)) flags|=W2_SAMPLE4;
    state.store(flags);
    enable_workers(options);
    if (options.trace) {
        spu_wave2_register(sample_image);
        gcm_wave2_register(sample_wait);
        gcm_wave2_put_register(put_attribution ? sample_put<true> : sample_put<false>);
    }
    /* Callbacks remain immutable through shutdown, even with a live producer.
     * For auto mode the host refuses admission until the first observed window. */
    flags=gt6_wave2_flags();
    if (automatic && read_option(nullptr,"LD_VH_RSX_PREP") &&
        !std::strcmp(read_option(nullptr,"LD_VH_RSX_PREP"),"1")) flags|=W2_PREP;
    const rsx_w2_host host{flags,gt6_wave2_issue,gt6_wave2_take,gt6_wave2_compare,
                           sample_draw,gt6_wave2_eligible};
    rsx_w2_register(&host);
    std::fprintf(stderr,"[w2-start] flags=%u workers=%u auto=%u verify_cpu=%u verify_rsx=%u\n",
                 flags,options.workers,unsigned(automatic),options.verify,options.gpu_verify);
    std::atexit(gt6_wave2_stop);
}
void gt6_wave2_report(uint32_t flips,uint64_t busy_us,uint64_t halt_us) {
    if (!gt6_wave2_flags() && !automatic) return;
    AcquireSRWLockExclusive(&reporting);
    if (automatic && flips && !pool) {
        const uint32_t spare=load_workers();
        if (spare) {
            gt6_v86_config cfg;
            gt6_v86_options(&cfg,read_option,nullptr,spare);
            AcquireSRWLockExclusive(&lifetime);
            enable_workers(cfg);
            ReleaseSRWLockExclusive(&lifetime);
        }
    }
    if (gt6_wave2_flags()) window(flips,busy_us,halt_us);
    ReleaseSRWLockExclusive(&reporting);
}
void gt6_wave2_stop(void) {
    AcquireSRWLockExclusive(&reporting);
    if (gt6_wave2_flags() & W2_TRACE) window(0,0,0);
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED) && defined(GT6_BATCH_0204_STAGED)
    gt6_vehicle_production210.boundary.store(nullptr,std::memory_order_release);
    vehicle_boundary210(false);
#endif
    AcquireSRWLockExclusive(&lifetime);
    job_state.store(0);
    upper_state.store(0);
    batch_state.store(0);
    state.store(0);
    automatic.store(false);
    auto* old=pool;
    pool=nullptr;
    ReleaseSRWLockExclusive(&lifetime);
#if defined(GT6_LEAD_0201_STAGED) && defined(GT6_FUSE_0202_STAGED)
    uint64_t wakes=0,claims=0,alerts=0,joined=0;
    if (dispatch203 && gt6_v86_dispatch203_stats(old,&wakes,&claims) &&
        gt6_v86_alert203_stats(old,&alerts,&joined))
        std::fprintf(stderr,"[dispatch203] alerts=%llu joined=%llu solo=%llu direct=%llu\n",
            alerts,joined,wakes,claims);
#ifdef GT6_BATCH_0204_STAGED
    uint64_t intervals=0,arrivals=0;
    uint32_t active=0;
    if (batch204 && gt6_v86_burst_stats204(old,&intervals,&arrivals,&active))
        std::fprintf(stderr,"[standby204] intervals=%llu arrivals=%llu active_at_stop=%u\n",
            intervals,arrivals,active);
    gt6_v86_queue204 q{};
    if (batch204 && gt6_v86_queue_stats204(old,&q))
        std::fprintf(stderr,"[queue204] posted=%llu claimed=%llu wait_us=%llu max_us=%llu suppressed=%llu\n",
            q.posted,q.claimed,q.wait_us,q.max_us,q.suppressed);
    gt6_v86_input206 arrivals206{};
    if (input206 && gt6_v86_input_stats206(old,&arrivals206))
        std::fprintf(stderr,"[input206] offered=%llu admitted=%llu batches=%llu members=%llu largest=%llu early=%llu refused=%llu certified=%llu car_batches=%llu car_members=%llu preplanned=%llu plan_batches=%llu plan_members=%llu started_members=%llu started_batches=%llu wakes=%llu\n",
            arrivals206.offered,arrivals206.admitted,arrivals206.batches,arrivals206.members,
            arrivals206.largest,arrivals206.early,arrivals206.refused,
            arrivals206.certified,arrivals206.car_batches,arrivals206.car_members,
            arrivals206.preplanned,arrivals206.plan_batches,arrivals206.plan_members,
            arrivals206.started_members,arrivals206.started_batches,arrivals206.wakes);
    gt6_v86_graph210 graph{};
    if (graph210 && gt6_v86_graph_stats210(old,&graph)) {
        const auto& h=gt6_vehicle_production210;
        std::fprintf(stderr,"[vehicle210] roots=%llu leases=%llu conflicts=%llu unmatched=%llu stale=%llu booked=%llu targeted=%llu solo_hints=%llu solo_claims=%llu\n",
            h.published.load(),h.accepted.load(),h.conflicts.load(),h.unmatched.load(),h.stale.load(),
            graph.booked,graph.targeted,graph.solo_hints,graph.solo_claims);
        std::fprintf(stderr,"[prebook210] prepared=%llu transferred=%llu abandoned=%llu lead_us=%llu\n",
            graph_stats210.prepared.load(),graph_stats210.transferred.load(),
            graph_stats210.abandoned.load(),graph_stats210.lead_us.load());
    }
    gt6_v86_cohort207 wide{};
    if (cohort207 && gt6_v86_cohort_stats207(old,&wide))
        std::fprintf(stderr,"[cohort207] dispatches=%llu claimed=%llu started=%llu slot_scans=%llu yielded=%llu largest=%llu\n",
            wide.dispatches,wide.claimed,wide.started,wide.slot_scans,wide.yielded,wide.largest);
    gt6_v86_group205 grouped{};
    if (group205 && gt6_v86_group_stats205(old,&grouped))
        std::fprintf(stderr,"[group205] pairs=%llu combined=%llu early_taken=%llu yielded=%llu skipped=%llu refused=%llu\n",
            grouped.pairs,grouped.combined,grouped.early_taken,grouped.yielded,grouped.skipped,grouped.refused);
#endif
#endif
    gt6_v86_destroy(old);
    ReleaseSRWLockExclusive(&reporting);
}
