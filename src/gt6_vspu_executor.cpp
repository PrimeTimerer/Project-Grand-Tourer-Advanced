#include "gt6_vspu_executor.h"
#include "ps3recomp/libs/video/rsx_0186_prep.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <immintrin.h>
#include <atomic>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <new>
#include <thread>

uint64_t gt6_v86_now_us(void) {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

/* Respect both process affinity and process CPU sets. If topology is ambiguous
 * leave auto scheduling off. No affinity, power or priority changes. */
uint32_t gt6_v86_core_cap(void) {
    HANDLE self=GetCurrentProcess();
    USHORT groups[1]{}, ng=1;
    DWORD_PTR mask=0, system=0;
    if (!GetProcessGroupAffinity(self,&ng,groups) || ng!=1 ||
        !GetProcessAffinityMask(self,&mask,&system)) return 0;
    DWORD bytes=0;
    alignas(SYSTEM_CPU_SET_INFORMATION) unsigned char buffer[32768];
    ULONG set_ids[128], needed=0;
    if (!GetProcessDefaultCpuSets(self,set_ids,128,&needed) ||
        !GetSystemCpuSetInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buffer),
                                     sizeof(buffer),&bytes,self,0)) return 0;
    DWORD_PTR available=0;
    for (DWORD off=0; off<bytes;) {
        if (bytes-off<sizeof(SYSTEM_CPU_SET_INFORMATION)) return 0;
        const auto* info=reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(buffer+off);
        if (!info->Size || info->Size>bytes-off) return 0;
        off+=info->Size;
        if (info->Type!=CpuSetInformation) continue;
        const auto& c=info->CpuSet;
        if (c.Group!=groups[0] || c.LogicalProcessorIndex>=sizeof(mask)*8 ||
            c.Parked || (c.Allocated && !c.AllocatedToTargetProcess)) continue;
        ULONG k=0;
        while (k<needed && set_ids[k]!=c.Id) ++k;
        if (needed && k==needed) continue;
        available|=DWORD_PTR(1)<<c.LogicalProcessorIndex;
    }
    alignas(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX) unsigned char cores[32768];
    bytes=sizeof(cores);
    if (!GetLogicalProcessorInformationEx(RelationProcessorCore,
            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(cores),&bytes)) return 0;
    uint32_t result=0;
    for (DWORD off=0; off<bytes;) {
        const auto* p=reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(cores+off);
        if (p->Size==0 || p->Size>bytes-off) return 0;
        off+=p->Size;
        if (p->Relationship!=RelationProcessorCore) continue;
        const auto& pr=p->Processor;
        for (WORD i=0; i<pr.GroupCount; ++i) {
            if (pr.GroupMask[i].Group==groups[0] && (pr.GroupMask[i].Mask & available & mask)) {
                ++result; break;
            }
        }
    }
    return result;
}

void gt6_v86_options(gt6_v86_config* out, gt6_v86_lookup read, void* ctx, uint32_t spare) {
    if (!out) return;
    *out={};
    if (!read) return;
    auto get=[&](const char* name, unsigned max=1u)->uint32_t {
        const char* s=read(ctx,name);
        return s && s[0]>='1' && s[0]<='0'+int(max) && !s[1] ? uint32_t(s[0]-'0') : 0u;
    };
    out->trace=get("GT6_VH_TRACE",2);
    out->hub=get("GT6_VH_HUB");
    out->verify=get("GT6_VH_VERIFY");
    out->reuse=get("GT6_VH_REUSE");
    const char* opt=read(ctx,"GT6_VH_WORKERS");
    if (opt && !std::strcmp(opt,"auto") && spare) {
        const uint32_t cap=gt6_v86_core_cap();
        if (cap) {
            if (spare>=cap) spare=cap-1u;
            out->workers=spare>=4 ? 4 : spare>=2 ? 2 : spare;
        }
    } else if (opt && (*opt=='1'||*opt=='2'||*opt=='4') && !opt[1]) {
        out->workers=uint32_t(*opt-'0');
    }
    out->vspu=get("GT6_VH_VSPU");
    out->sched=get("GT6_VH_SCHED",2);
    out->rsx_prep=get("LD_VH_RSX_PREP");
    out->ahead=get("LD_VH_RSX_AHEAD");
    out->ib=get("LD_VH_IB");
    out->compute=get("LD_VH_COMPUTE");
    out->async_queue=get("LD_VH_ASYNC");
    out->gpu_verify=get("LD_VH_VERIFY");
    if (!out->workers) {
        out->vspu=out->rsx_prep=0;
        if (out->sched==GT6_W86_DEADLINE) out->sched=GT6_W86_FIFO;
    }
    if (out->sched==GT6_W86_OBSERVE && !out->trace) out->sched=GT6_W86_FIFO;
    if (!out->rsx_prep) out->ahead=0;
    if (!out->compute) out->async_queue=0;
}

namespace {
struct SavedFP {
    const unsigned original=_mm_getcsr();
    ~SavedFP() { _mm_setcsr(original); }
};
#if defined(__FMA__) && defined(__AVX2__)
__m128 as_vec(const gt6_v86_vec& a) {
    __m128 value;
    std::memcpy(&value,&a,sizeof(value));
    return value;
}
bool ordinary(__m128 x) {
    const __m128i v=_mm_and_si128(_mm_castps_si128(x),_mm_set1_epi32(INT32_MAX));
    const __m128i tiny=_mm_and_si128(_mm_cmpgt_epi32(v,_mm_setzero_si128()),
                                     _mm_cmpgt_epi32(_mm_set1_epi32(0x800000),v));
    return !_mm_movemask_epi8(_mm_or_si128(tiny,_mm_cmpgt_epi32(v,_mm_set1_epi32(0x7f7ffffe))));
}
#endif
}

/* Host-only interpolation. A rejected block leaves output untouched. No
 * shuffles into live records, pipeline epilogue, channel or guest writes. */
uint32_t gt6_v86_mesh_kernel(gt6_v86_span input,const gt6_v86_span*,uint32_t mask,
                             void* output,uint32_t capacity) {
#if defined(__FMA__) && defined(__AVX2__)
    if (mask || !input.data || input.bytes!=sizeof(gt6_v86_mesh) || !output) return 0;
    gt6_v86_mesh a;
    std::memcpy(&a,input.data,sizeof(a));
    if (a.reserved || a.fp_mode!=GT6_V86_RZFZ || a.op<GT6_V86_AFFINE || a.op>GT6_V86_QUAD ||
        !a.count || a.count>GT6_V86_VERTICES || a.count>capacity/sizeof(gt6_v86_vec)) return 0;
    SavedFP fp;
    _mm_setcsr(GT6_V86_RZFZ);
    const __m128 u=as_vec(a.basis[0]), v=as_vec(a.basis[1]), w=as_vec(a.basis[2]);
    const __m128 d=as_vec(a.basis[3]);
    if (!ordinary(u)||!ordinary(v)||!ordinary(w)||(a.op!=GT6_V86_TRI && !ordinary(d))) return 0;
    const __m128 da=a.op==GT6_V86_QUAD ? _mm_sub_ps(v,u) : _mm_setzero_ps();
    const __m128 dc=a.op==GT6_V86_QUAD ? _mm_sub_ps(w,d) : _mm_setzero_ps();
    if (!ordinary(da)||!ordinary(dc)) return 0;
    gt6_v86_vec tmp[GT6_V86_VERTICES];
    for (uint32_t i=0;i<a.count;++i) {
        const __m128 weight=as_vec(a.weights[i]);
        if (!ordinary(weight)) return 0;
        const __m128 x=_mm_permute_ps(weight,0), y=_mm_permute_ps(weight,0x55);
        const __m128 z=_mm_permute_ps(weight,0xaa);
        __m128 lo,hi,value;
        if (a.op==GT6_V86_AFFINE) {
            lo=_mm_fmadd_ps(u,x,v);
            hi=_mm_fmadd_ps(w,y,lo);
            value=_mm_fmadd_ps(d,z,hi);
        } else if (a.op==GT6_V86_TRI) {
            lo=_mm_mul_ps(u,x);
            hi=_mm_fmadd_ps(v,y,lo);
            value=_mm_fmadd_ps(w,z,hi);
        } else {
            lo=_mm_fmadd_ps(da,x,u);
            hi=_mm_fmadd_ps(dc,x,d);
            const __m128 delta=_mm_sub_ps(hi,lo);
            if (!ordinary(delta)) return 0;
            value=_mm_fmadd_ps(delta,y,lo);
        }
        if (!ordinary(lo)||!ordinary(hi)||!ordinary(value)) return 0;
        const __m128i bits=_mm_castps_si128(value);
        const __m128i clean=_mm_andnot_si128(_mm_cmpeq_epi32(bits,_mm_set1_epi32(INT32_MIN)),bits);
        std::memcpy(&tmp[i],&clean,sizeof(clean));
    }
    const uint32_t bytes=a.count*uint32_t(sizeof(tmp[0]));
    std::memcpy(output,tmp,bytes);
    return bytes;
#else
    (void)input; (void)mask; (void)output; (void)capacity;
    return 0; /* Scalar/SSE-only build keeps the original kernel. */
#endif
}

namespace {
constexpr uint32_t windows=GT6_V86_MAX_BATCH;
uint32_t flag86(uint32_t i) { return 1u<<i; }
struct Job {
    gt6_v86_compute run=nullptr;
    w2_compute leaf=nullptr;
    uint32_t kind=0, bytes=0, written=0;
    uint64_t need=0, posted=0;
    alignas(64) unsigned char input[GT6_V86_BYTES], output[GT6_V86_BYTES];
};
struct Window {
    gt6_w86_plan plan{};
    Job tasks[windows];
    uint64_t epoch=0;
    uint32_t taken=0;
    uint64_t expire=0;
    uint32_t grouped=0;
    bool prefix_mode=false;
    bool alerted203=false;
    bool sealed204=false;
    uint64_t ready204=0;
    uint64_t producer205=0;
    uint32_t cost205=0;
    std::atomic<uint32_t> result205{0};
    std::atomic<bool> cancel205{false};
    bool transferred205=false;
    // Assigned on job entry, before the worker can observe any payload.
    uint64_t cohort206=0;
    bool wide207=false,graph210=false;
    gt6_v86_car206 car206{};
    std::atomic<uint64_t> seal206{0},key206{0};
    std::atomic<uint32_t> prefix{0};
    std::atomic<bool> group_cancelled{false};
    bool open=false;
};
std::atomic<uint64_t> generation{0};
uint64_t new_generation() {
    uint64_t n=generation.load(std::memory_order_relaxed);
    while (n!=UINT64_MAX) {
        if (generation.compare_exchange_weak(n,n+1,std::memory_order_relaxed)) return n+1;
    }
    return 0; // fail closed instead of recycling a token
}
struct Choice {
    Window* window=nullptr;
    uint32_t index=0;
};
bool better(const Choice& a,const Choice& b,bool priority) {
    if (!b.window) return true;
    const auto& lhs=a.window->plan;
    const auto& rhs=b.window->plan;
    const bool x=(lhs.urgent & flag86(a.index))!=0;
    const bool y=(rhs.urgent & flag86(b.index))!=0;
    if (priority && x!=y) return x;
    if (priority && lhs.latest[a.index]!=rhs.latest[b.index])
        return lhs.latest[a.index]<rhs.latest[b.index];
    return a.window->tasks[a.index].posted<b.window->tasks[b.index].posted;
}
}

struct gt6_v86_pool {
    struct DrawLease {
        uint64_t key;
        gt6_v86_ticket ticket;
        rsx0186_job* owner;
        bool complete;
    } draws[windows]{};
    uint64_t last_draw_lease=0;
    std::mutex gate;
    std::condition_variable wake;
    std::thread threads[4];
    Window slots[windows];
    std::atomic<uint64_t> retired[windows]{}, retired_leaf[windows]{};
    gt6_v86_ticket dispatch203{};
    uint64_t early_wakes203=0, direct_claims203=0;
    uint64_t alert203=0, alerts203=0, joined203=0;
    // Only a real opt-in producer hint or a sealed job can arm one bounded
    // interval. All fields except the sleep interrupt are protected by gate.
    uint32_t burst_us204=0;
    bool arm204=false, watching204=false;
    uint64_t waits204=0, arrivals204=0;
    gt6_v86_queue204 queue204{};
    std::atomic<bool> bell204{false};
    std::atomic<uint64_t> revision205{0};
    uint32_t reserved205=0;
    gt6_v86_group205 stats205{};
    gt6_v86_input206 inputs206{};
    gt6_v86_cohort207 stats207{};
    gt6_v86_graph210 stats210{};
    std::atomic<uint64_t> offers206{0};
    void apply_pending_retire(uint32_t slot) {
        auto& pending=retired[slot];
        if (!pending.load(std::memory_order_acquire)) return;
        const auto gen=pending.exchange(0,std::memory_order_acquire);
        auto& w=slots[slot];
        if (w.open && w.plan.generation==gen) close(w);
    }
    void apply_pending_leaf_retire(uint32_t slot) {
        if (!retired_leaf[slot].load(std::memory_order_relaxed)) return;
        const auto leaf=retired_leaf[slot].exchange(0,std::memory_order_acquire);
        auto& w=slots[slot];
        if (w.open && !w.grouped && w.plan.count==1 && w.tasks[0].leaf &&
            w.plan.generation==leaf) close(w);
    }
    void reap() {
        uint64_t now=0;
        for (uint32_t i=0;i<windows;++i) {
            // A guest may exit or never reach the predicted consumer.
            if (slots[i].open && slots[i].expire) {
                if (!now) now=gt6_v86_now_us();
                if (now>slots[i].expire) close(slots[i]);
            }
            apply_pending_leaf_retire(i);
            apply_pending_retire(i);
        }
    }
    gt6_v86_config cfg{};
    uint64_t epoch=0, order=0;
    std::atomic<uint64_t> visible_epoch{0};
    gt6_v86_counters counters{};
    bool stop=false;

    Window* find(gt6_v86_ticket t) {
        if (!t.generation || t.slot>=windows || t.epoch!=epoch) return nullptr;
        auto& w=slots[t.slot];
        return w.open && w.epoch==epoch && t.generation==w.plan.generation ? &w : nullptr;
    }
    bool runnable() const {
        if (dispatch203.generation) return true;
        for (const auto& w: slots) if (w.open && w.plan.ready) return true;
        return false;
    }
    void close(Window& w) {
        if (w.open) {
            if (dispatch203.generation==w.plan.generation) dispatch203.generation=0;
            if (alert203==w.plan.generation) alert203=0;
            w.open=false;
            if (w.cohort206 && !w.plan.count) {
                uint64_t gen=w.plan.generation;
                // A producer already filling its slot is the only thread
                // allowed to release it (including after cancellation).
                w.seal206.compare_exchange_strong(gen,0,std::memory_order_acq_rel);
            }
            if (w.producer205) w.cancel205.store(true,std::memory_order_release);
            if (w.grouped) w.group_cancelled.store(true,std::memory_order_release);
            gt6_w86_cancel(&w.plan,w.plan.generation,(1u<<w.plan.count)-1u);
        }
    }
    void counts(uint64_t& pending,uint64_t& running) const {
        pending=running=0;
        for (const auto& w: slots) {
            if (w.open && !w.plan.count) ++pending; // Dormant booking.
            for (uint32_t i=0;i<w.plan.count;++i) {
                if (w.plan.running & flag86(i)) ++running;
                else if (w.open && !((w.plan.done|w.plan.failed)&flag86(i))) ++pending;
            }
        }
    }
    uint32_t graph_book_slot212(uint32_t limit) const {
        uint32_t pending=0,free=0;
        for (uint32_t i=0;i<windows;++i) {
            const auto& w=slots[i];
            if (!w.open) {
                if (!w.plan.running) free|=flag86(i);
                continue;
            }
            const uint32_t active=flag86(w.plan.count)-1u;
            const uint32_t unavailable=w.plan.running|w.plan.done|w.plan.failed;
            pending+=w.plan.count ? static_cast<uint32_t>(__builtin_popcount(active&~unavailable)) : 1u;
            if (pending>=limit) return windows;
        }
        // A canceled seal may finish without the gate. Check these leases
        // after accounting, in the original first-free order.
        while (free) {
            const auto slot=static_cast<uint32_t>(__builtin_ctz(free));
            if (!slots[slot].seal206.load(std::memory_order_acquire)) return slot;
            free&=free-1u;
        }
        return windows;
    }
    Choice choose(uint64_t now) {
        reap();
        Choice fifo,ranked;
        for (auto& w: slots) {
            if (!w.open || gt6_w86_next(&w.plan,w.plan.generation,now)<0) continue;
            for (uint32_t i=0;i<w.plan.count;++i) {
                if (!(w.plan.ready & flag86(i))) continue;
                const Choice candidate{&w,i};
                if (better(candidate,fifo,false)) fifo=candidate;
                if (cfg.sched && better(candidate,ranked,true)) ranked=candidate;
            }
        }
        if (fifo.window && cfg.sched) {
            ++counters.observed_choices;
            if (fifo.window!=ranked.window || fifo.index!=ranked.index) ++counters.priority_changes;
        }
        return cfg.sched==GT6_W86_DEADLINE ? ranked : fifo;
    }
    Choice take_dispatch203() {
        const auto ticket=dispatch203;
        dispatch203.generation=0;
        apply_pending_leaf_retire(ticket.slot);
        apply_pending_retire(ticket.slot);
        auto* w=find(ticket);
        return w && (w->plan.ready & 1u) ? Choice{w,0} : Choice{};
    }
    void ready_change205() {
        if (reserved205) revision205.fetch_add(1,std::memory_order_release);
    }
    void claim_stats204(const Window& w,uint64_t now) {
        const uint64_t dt=now>=w.ready204 ? now-w.ready204 : 0;
        ++queue204.claimed;
        queue204.wait_us+=dt;
        if (dt>queue204.max_us) queue204.max_us=dt;
    }
    Window* companion205(Window& first,uint64_t now) {
        if (!first.producer205) return nullptr;
        uint32_t running=0;
        Choice next;
        for (auto& w:slots) {
            running+=static_cast<uint32_t>(__builtin_popcount(w.plan.running));
            if (!w.open) continue;
            for (uint32_t i=0;i<w.plan.count;++i) {
                if (!(w.plan.ready&flag86(i)) || now>w.plan.latest[i]) continue;
                const Choice candidate{&w,i};
                if (better(candidate,next,cfg.sched==GT6_W86_DEADLINE)) next=candidate;
            }
        }
        // Leave parallel capacity alone. Only take the scheduler's very next
        // choice, with enough slack to execute it after the first packet.
        if (running-reserved205<cfg.workers || !next.window) return nullptr;
        auto& other=*next.window;
        if (other.cohort206 || !other.producer205 || other.producer205==first.producer205 ||
            other.tasks[0].leaf!=first.tasks[0].leaf ||
            other.plan.latest[0]-now<first.cost205) return nullptr;
        return gt6_w86_claim(&other.plan,other.plan.generation,0,now) ? &other : nullptr;
    }
    struct Part205 {
        Window* window;
        uint32_t slot;
        uint64_t epoch,generation,latest,need;
        uint64_t started=0;
        uint32_t written=0;
    };
    Part205 part205(Window& w) {
        return {&w,static_cast<uint32_t>(&w-slots),w.epoch,w.plan.generation,w.plan.latest[0],w.expire};
    }
    bool live205(const Part205& part) const {
        return visible_epoch.load(std::memory_order_acquire)==part.epoch &&
            !part.window->cancel205.load(std::memory_order_acquire) &&
            retired[part.slot].load(std::memory_order_acquire)!=part.generation &&
            retired_leaf[part.slot].load(std::memory_order_acquire)!=part.generation;
    }
    void run205(Part205& part,uint64_t now) {
        if (now>part.latest || !live205(part)) return;
        part.started=now ? now : 1u;
        auto& job=part.window->tasks[0];
        try {
            SavedFP fp;
            part.written=job.leaf(job.input,job.bytes,job.output,GT6_V86_BYTES);
        } catch (...) { part.written=0; }
        if (part.written && part.written<=GT6_V86_BYTES && gt6_v86_now_us()<=part.need && live205(part))
            part.window->result205.store(part.written,std::memory_order_release);
    }
    void finish205(Part205& part) {
        apply_pending_leaf_retire(part.slot);
        apply_pending_retire(part.slot);
        auto& w=*part.window;
        if (part.started) {
            claim_stats204(w,part.started);
            ++counters.executed_spu;
        }
        // The leaf published privately before the next one began. As with
        // ordinary 0204, the owner can take it only by the ticket's deadline.
        const bool valid=w.open && w.result205.load(std::memory_order_relaxed)!=0;
        if (gt6_w86_finish(&w.plan,part.generation,0,valid)==1) {
            w.tasks[0].written=part.written;
            ++counters.published;
        } else if (!w.transferred205) ++counters.discarded;
    }
    void pair205(std::unique_lock<std::mutex>& lock,Window& first,Window& other) {
        Part205 a=part205(first), b=part205(other);
        ++stats205.pairs;
        ++reserved205;
        const uint64_t revision=revision205.load(std::memory_order_relaxed);
        lock.unlock();
        run205(a,gt6_v86_now_us());
        const auto second_start=gt6_v86_now_us();
        if (revision205.load(std::memory_order_acquire)==revision) run205(b,second_start);
        lock.lock();
        --reserved205;
        ready_change205(); // A lane is about to finish these two claims.
        finish205(a);
        if (a.started && b.started) ++stats205.combined;
        if (!b.started) {
            apply_pending_leaf_retire(b.slot);
            apply_pending_retire(b.slot);
            auto& w=*b.window;
            if (w.open && !(w.plan.failed&1u) && gt6_v86_now_us()<=b.latest) {
                w.plan.running&=~1u;
                w.plan.ready|=1u; // Same generation, priority and enqueue order.
                ++stats205.yielded;
                dispatch203.generation=0;
                ready_change205();
                wake.notify_one();
                return;
            }
            ++stats205.skipped;
        }
        finish205(b);
    }
    // Only the highest ranked ready peer may join. Never hold a leaf
    // waiting for the remaining producers to reach their input boundary.
    bool cohort206(std::unique_lock<std::mutex>& lock,Window& first,uint64_t now) {
        Part205 packet[4]={part205(first)};
        unsigned n=1;
        uint64_t cost=first.cost205;
        uint32_t lanes=0;
        for (const auto& w:slots) lanes+=static_cast<uint32_t>(__builtin_popcount(w.plan.running));
        if (lanes<reserved205+cfg.workers) return false;
        while (n<4) {
            Choice best;
            for (auto& w:slots) {
                if (!w.open || !w.plan.ready) continue;
                for (uint32_t i=0;i<w.plan.count;++i) {
                    if (!(w.plan.ready&flag86(i)) || now>w.plan.latest[i]) continue;
                    const Choice c{&w,i};
                    if (better(c,best,cfg.sched==GT6_W86_DEADLINE)) best=c;
                }
            }
            if (!best.window) break;
            auto& peer=*best.window;
            // An exact upstream plan outranks provisional local grouping.
            // The same submit group can reach different local reservation
            // windows. Never wait for another car or skip a higher priority job.
            if (!peer.cohort206 || peer.wide207 || peer.car206.input_plan!=first.car206.input_plan ||
                (!first.car206.input_plan && peer.cohort206!=first.cohort206) ||
                peer.tasks[0].leaf!=first.tasks[0].leaf ||
                !peer.producer205 || best.index || peer.plan.latest[0]-now<cost) break;
            bool duplicate=false;
            for (unsigned i=0;i<n;++i) {
                const auto& prev=*packet[i].window;
                const auto& a=prev.car206;
                const auto& b=peer.car206;
                // Never infer different cars from different CPU threads.
                // Unattributed work is safe, but stays in anonymous cohorts.
                if (prev.producer205==peer.producer205 || a.run!=b.run ||
                    a.race!=b.race || a.view!=b.view || (a.run && a.owner==b.owner))
                    duplicate=true;
            }
            if (duplicate || !gt6_w86_claim(&peer.plan,peer.plan.generation,0,now)) break;
            cost+=peer.cost205;
            packet[n++]=part205(peer);
        }
        if (n<2) return false;
        run_cohort(lock,packet,n,false);
        return true;
    }
    void cohort207(std::unique_lock<std::mutex>& lock,Window& first,uint64_t now) {
        Part205 packet[windows]={part205(first)};
        unsigned n=1;
        if (first.car206.input_plan) {
            Choice ready[windows]{};
            uint32_t lanes=0;
            const bool priority=cfg.sched==GT6_W86_DEADLINE;
            for (uint32_t s=0;s<windows;++s) {
                auto& w=slots[s];
                lanes+=static_cast<uint32_t>(__builtin_popcount(w.plan.running));
                if (!w.open) continue;
                uint32_t mask=w.plan.ready;
                while (mask) {
                    const auto i=static_cast<uint32_t>(__builtin_ctz(mask));
                    mask&=mask-1u;
                    if (now>w.plan.latest[i]) continue;
                    const Choice c{&w,i};
                    if (better(c,ready[s],priority)) ready[s]=c;
                }
            }
            stats207.slot_scans+=windows;
            uint64_t cost=first.cost205;
            while (lanes>=reserved205+cfg.workers && n<windows) {
                Choice best;
                uint32_t slot=0;
                for (uint32_t s=0;s<windows;++s) {
                    if (ready[s].window && better(ready[s],best,priority)) {
                        best=ready[s];
                        slot=s;
                    }
                }
                if (!best.window) break;
                auto& peer=*best.window;
                const auto& a=first.car206;
                const auto& b=peer.car206;
                // A ready graph or a different plan remains a priority barrier.
                // The retained candidate of an accepted slot is its only node.
                if (!peer.wide207 || best.index || !peer.cohort206 ||
                    a.run!=b.run || a.race!=b.race || a.view!=b.view ||
                    a.input_plan!=b.input_plan || peer.tasks[0].leaf!=first.tasks[0].leaf ||
                    peer.plan.latest[0]-now<cost) break;
                bool duplicate=false;
                for (unsigned i=0;i<n;++i) {
                    const auto& prev=*packet[i].window;
                    if (prev.producer205==peer.producer205 || prev.car206.owner==b.owner) {
                        duplicate=true;
                        break;
                    }
                }
                if (duplicate || !gt6_w86_claim(&peer.plan,peer.plan.generation,0,now)) break;
                ready[slot]={};
                cost+=peer.cost205;
                packet[n++]=part205(peer);
            }
        }
        run_cohort(lock,packet,n,true);
    }
    void run_cohort(std::unique_lock<std::mutex>& lock,Part205* packet,unsigned n,bool wide) {
        if (wide) {
            ++stats207.dispatches;
            stats207.claimed+=n;
            if (stats207.largest<n) stats207.largest=n;
        }
        if (n>=2u) {
            const auto& car=packet[0].window->car206;
            if (car.run) {
                if (car.input_plan) {
                    ++inputs206.plan_batches;
                    inputs206.plan_members+=n;
                }
                ++inputs206.car_batches;
                inputs206.car_members+=n;
            }
            ++inputs206.batches;
            inputs206.members+=n;
            if (inputs206.largest<n) inputs206.largest=n;
        }
        reserved205+=n-1u;
        const uint64_t revision=revision205.load(std::memory_order_relaxed);
        lock.unlock();
        // Each publication is independent. The owner can take the first
        // result while the worker is still processing another producer.
        for (unsigned i=0;i<n;++i) {
            if (i && revision205.load(std::memory_order_acquire)!=revision) break;
            run205(packet[i],gt6_v86_now_us());
        }
        lock.lock();
        reserved205-=n-1u;
        unsigned started=0;
        for (unsigned i=0;i<n;++i) started+=packet[i].started!=0;
        if (wide) stats207.started+=started;
        if (n>=2u) inputs206.started_members+=started;
        if (started>=2u) ++inputs206.started_batches;
        ready_change205();
        bool retry=false;
        for (unsigned i=0;i<n;++i) {
            auto& part=packet[i];
            if (!part.started) {
                apply_pending_leaf_retire(part.slot);
                apply_pending_retire(part.slot);
                auto& w=*part.window;
                if (w.open && !(w.plan.failed&1u) && gt6_v86_now_us()<=part.latest) {
                    w.plan.running&=~1u;
                    w.plan.ready|=1u;
                    if (wide) ++stats207.yielded;
                    retry=true;
                    continue;
                }
            }
            finish205(part);
        }
        if (retry) {
            dispatch203.generation=0;
            ready_change205();
            wake.notify_one();
        }
    }
    void worker() {
        std::unique_lock<std::mutex> lock(gate);
        while (true) {
            wake.wait(lock,[&]{
                if (arm204 && !watching204) return true;
                // A worker got the gate. An alert that arrived too soon
                // cannot suppress the next publication's real notification.
                alert203=0;
                return stop || runnable();
            });
            if (stop) return;
            if (!runnable()) {
                // A pre-alert may precede immutable input availability. Sleep
                // normally once the budget is spent. The owner never waits.
                if (!arm204 || watching204) continue;
                arm204=false;
                watching204=true;
                ++waits204;
                const auto until=gt6_v86_now_us()+burst_us204;
                bell204.store(false,std::memory_order_relaxed);
                lock.unlock();
                for (unsigned i=0;i<4096;++i) {
                    if (bell204.load(std::memory_order_acquire)) break;
                    _mm_pause();
                    if (!(i&15u) && gt6_v86_now_us()>=until) break;
                }
                lock.lock();
                watching204=false;
                if (runnable()) ++arrivals204;
                continue;
            }
            const bool direct=dispatch203.generation!=0;
            const Choice choice=direct ? take_dispatch203() : choose(gt6_v86_now_us());
            if (!choice.window) continue;
            auto& w=*choice.window;
            auto& plan=w.plan;
            const uint32_t i=choice.index;
            const auto now=gt6_v86_now_us();
            if (direct && now>w.expire) { close(w); continue; }
            if (!gt6_w86_claim(&plan,plan.generation,i,now)) continue;
            if (w.cohort206) {
                if (direct && w.graph210 && w.wide207) {
                    ++stats210.solo_claims;
                    Part205 one=part205(w);
                    run_cohort(lock,&one,1u,true);
                    continue;
                }
                if (w.wide207) { cohort207(lock,w,now); continue; }
                if (cohort206(lock,w,now)) continue;
            } else if (!direct) {
                if (auto* other=companion205(w,now)) { pair205(lock,w,*other); continue; }
            }
            if (w.sealed204) claim_stats204(w,now);
            if (direct) {
                ++direct_claims203;
                if (cfg.sched) ++counters.observed_choices;
            }
            Job& job=w.tasks[i];
            const uint32_t mask=plan.parents[i];
            gt6_v86_span parents[windows]{};
            for (uint32_t j=0;j<plan.count;++j) {
                if (mask & flag86(j)) parents[j]={w.tasks[j].output,w.tasks[j].written};
            }
            if (job.kind==GT6_V86_SPU) ++counters.executed_spu;
            else ++counters.executed_rsx;
            const auto slot=static_cast<uint32_t>(&w-slots);
            const uint64_t gen=plan.generation;
            lock.unlock();
            uint32_t written=0;
            {
                try {
                    if (w.grouped) {
                        // Only 0197 permits the owner to import finished private tiles.
                        // close() cannot recycle the storage while this node runs.
                        for (uint32_t j=0;j<w.grouped;++j) {
                            if (w.group_cancelled.load(std::memory_order_acquire) ||
                                retired[slot].load(std::memory_order_acquire)==gen ||
                                gt6_v86_now_us()>job.need) {
                                written=0;
                                break;
                            }
                            auto& part=w.tasks[j];
                            SavedFP fp;
                            part.written=part.leaf(part.input,part.bytes,part.output,GT6_V86_BYTES);
                            if (!part.written || part.written>GT6_V86_BYTES) { written=0; break; }
                            written=job.written;
                            if (w.prefix_mode) w.prefix.store(j+1u,std::memory_order_release);
                        }
                    } else {
                        SavedFP fp;
                        written=job.leaf ? job.leaf(job.input,job.bytes,job.output,GT6_V86_BYTES) :
                            job.run({job.input,job.bytes},parents,mask,job.output,GT6_V86_BYTES);
                    }
                } catch (...) { written=0; }
            }
            lock.lock();
            ready_change205(); // Let another lane return an unstarted partner.
            apply_pending_retire(slot);
            /* close() may have retired this scene meanwhile. We never reuse
             * a closed slot until its last running callback has come back. */
            const bool valid=w.open && written && written<=GT6_V86_BYTES &&
                             gt6_v86_now_us()<=job.need;
            const uint32_t old=plan.ready;
            const int accepted=gt6_w86_finish(&plan,plan.generation,i,valid);
            if (accepted==1) {
                job.written=written;
                ++counters.published;
                for (uint32_t j=0;j<plan.count;++j)
                    if ((plan.ready & ~old) & flag86(j)) w.tasks[j].posted=++order;
                if (plan.ready & ~old) {
                    dispatch203.generation=0; // New competing work uses ordinary ranking.
                    ready_change205();
                    wake.notify_all();
                }
            } else ++counters.discarded;
            if (w.sealed204 && burst_us204 && !watching204) arm204=true;
        }
    }
};

gt6_v86_pool* gt6_v86_create(const gt6_v86_config* cfg, uint64_t epoch) {
    if (!cfg || !epoch || (cfg->workers!=1 && cfg->workers!=2 && cfg->workers!=4) ||
        (!cfg->vspu && !cfg->rsx_prep) || cfg->sched>GT6_W86_DEADLINE) return nullptr;
    gt6_v86_pool* p=nullptr;
    try {
        p=new gt6_v86_pool;
        p->cfg=*cfg;
        p->epoch=epoch;
        p->visible_epoch.store(epoch,std::memory_order_relaxed);
        for (uint32_t i=0;i<cfg->workers;++i)
            p->threads[i]=std::thread(&gt6_v86_pool::worker,p);
        return p;
    } catch (...) {
        gt6_v86_destroy(p);
        return nullptr;
    }
}
void gt6_v86_destroy(gt6_v86_pool* p) {
    if (!p) return;
    {
        std::lock_guard<std::mutex> lock(p->gate);
        p->stop=true;
        p->bell204.store(true,std::memory_order_release);
        for (auto& w:p->slots) p->close(w);
    }
    p->wake.notify_all();
    for (auto& t:p->threads) if (t.joinable()) t.join();
    delete p;
}
int gt6_v86_advance(gt6_v86_pool* p,uint64_t epoch) {
    if (!p) return 0;
    std::lock_guard<std::mutex> lock(p->gate);
    if (epoch<=p->epoch) return 0;
    p->epoch=epoch;
    p->visible_epoch.store(epoch,std::memory_order_release);
    for (auto& w:p->slots) p->close(w);
    return 1;
}
static void publish86(gt6_v86_pool* p,Window& w,const gt6_w86_plan& plan,
                      uint64_t epoch,const gt6_v86_task* tasks,w2_compute leaf,bool sealed=false) {
    p->dispatch203.generation=0; // This publication can compete with the prior hint.
    p->alert203=0;
    p->ready_change205();
    w.plan=plan;
    w.grouped=0;
    w.prefix_mode=false;
    w.sealed204=sealed;
    w.producer205=0;
    w.cohort206=0;
    w.wide207=false;
    w.epoch=epoch;
    w.taken=0;
    w.expire=(leaf && plan.count>1) ? tasks[0].node.need_us : 0;
    for (uint32_t i=0;i<plan.count;++i) {
        auto& job=w.tasks[i];
        job.leaf=leaf; job.run=tasks[i].compute; job.kind=tasks[i].kind;
        job.bytes=tasks[i].input.bytes; job.written=0;
        job.need=tasks[i].node.need_us;
        job.posted=++p->order;
        if (!sealed) std::memcpy(job.input,tasks[i].input.data,job.bytes);
    }
    w.open=true;
    ++p->counters.accepted;
    if (p->watching204) p->bell204.store(true,std::memory_order_release);
}
static int submit86(gt6_v86_pool* p,uint64_t epoch,const gt6_v86_task* tasks,uint32_t n,
                   uint32_t blocked,gt6_v86_ticket* ticket, w2_compute leaf) {
    if (!p || !tasks || !ticket || !n || n>windows) return 0;
    gt6_w86_node nodes[windows];
    for (uint32_t i=0;i<n;++i) {
        const auto& t=tasks[i];
        if ((!t.compute && !leaf) || !t.input.data || !t.input.bytes || t.input.bytes>GT6_V86_BYTES ||
            !((t.kind==GT6_V86_SPU && p->cfg.vspu) ||
              (t.kind==GT6_V86_RSX && p->cfg.rsx_prep))) return 0;
        nodes[i]=t.node;
    }
    gt6_w86_plan plan;
    const uint64_t gen=new_generation();
    if (!gt6_w86_build(&plan,gen,nodes,n,p->cfg.sched,blocked)) return 0;
    std::unique_lock<std::mutex> lock(p->gate,std::defer_lock);
    if (leaf) {
        if (!lock.try_lock()) return 0;
    } else lock.lock();
    p->reap();
    uint64_t pending,running;
    p->counts(pending,running);
    uint32_t slot=0;
    while (slot<windows && (p->slots[slot].open || p->slots[slot].plan.running ||
           p->slots[slot].seal206.load(std::memory_order_acquire))) ++slot;
    if (slot==windows || p->stop || p->epoch!=epoch || pending+n>std::max(leaf && n>1 ? 4u : 0u,2u*p->cfg.workers) ||
        gt6_w86_next(&plan,gen,gt6_v86_now_us())<0 || plan.failed) {
        ++p->counters.refused;
        return 0;
    }
    publish86(p,p->slots[slot],plan,epoch,tasks,leaf);
    *ticket={epoch,gen,slot};
    lock.unlock();
    if (leaf && n==1) p->wake.notify_one();
    else p->wake.notify_all();
    return 1;
}
int gt6_v86_submit(gt6_v86_pool* p,uint64_t epoch,const gt6_v86_task* tasks,uint32_t n,
                   uint32_t blocked,gt6_v86_ticket* ticket) {
    return submit86(p,epoch,tasks,n,blocked,ticket,nullptr);
}
int gt6_v86_submit_leaf(gt6_v86_pool* p,uint64_t epoch,uint32_t kind,w2_compute fn,
                        gt6_v86_span span,uint32_t cost,uint64_t need,uint32_t urgent,
                        gt6_v86_ticket* ticket) {
    const gt6_v86_task task{{0,cost,need},kind,span,nullptr};
    return fn && submit86(p,epoch,&task,1,urgent,ticket,fn);
}
// One reservation publishes the whole batch. The original owner must
// revalidate its guest inputs before consuming any output and always retire
// the reservation, even on a late or stale result. No producer waits.
int gt6_v86_reserve187(gt6_v86_pool* p,uint64_t epoch,w2_compute fn,
                       const gt6_v86_span* tiles,uint32_t n,uint32_t cost,
                       uint64_t need,uint32_t urgent,gt6_v86_ticket* t) {
    if (!p || !fn || !tiles || n<2 || n>4 || !cost || need==UINT64_MAX) return 0;
    gt6_v86_task jobs[4];
    for (uint32_t i=0;i<n;++i)
        jobs[i]={{0,cost,need},GT6_V86_SPU,tiles[i],nullptr};
    return submit86(p,epoch,jobs,n,urgent ? (1u<<n)-1u : 0u,t,fn);
}

static bool graph_book_scan212() {
    static const bool enabled=[] {
        const char* s=std::getenv("GT6_VH_BOOK_SCAN_0212");
        return !s || std::strcmp(s,"0");
    }();
    return enabled;
}

static int book_input206(gt6_v86_pool* p,uint64_t epoch,uint64_t expire,uint64_t key,
                         gt6_v86_ticket* out,bool wide=false,bool graph=false) {
    if (!p || !p->cfg.vspu || !out || !expire || expire==UINT64_MAX) return 0;
    const bool scan=graph && graph_book_scan212();
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) return 0;
    p->reap();
    const uint32_t limit=(wide ? windows : key ? 4u : 2u)*p->cfg.workers;
    uint32_t slot=0;
    if (scan) slot=p->graph_book_slot212(limit);
    else {
        uint64_t pending,running;
        p->counts(pending,running);
        while (slot<windows && (p->slots[slot].open || p->slots[slot].plan.running ||
               p->slots[slot].seal206.load(std::memory_order_acquire))) ++slot;
        if (pending>=limit) return 0;
    }
    if (slot==windows || p->stop || p->epoch!=epoch || gt6_v86_now_us()>=expire) return 0;
    const auto gen=new_generation();
    if (!gen) return 0;
    auto& w=p->slots[slot];
    w.plan={};
    w.alerted203=false;
    w.sealed204=false;
    w.producer205=0;
    w.grouped=0;
    w.prefix_mode=false;
    w.plan.generation=gen;
    w.epoch=epoch;
    w.taken=0;
    w.expire=expire;
    w.cohort206=0;
    w.wide207=wide;
    w.graph210=graph;
    if (graph) ++p->stats210.booked;
    if (key) {
        if (gen==UINT64_MAX) return 0;
        // Group already-booked distinct producers, before there are any
        // register or LS snapshots. Cohorts never span a worker claim,
        // a retired reservation, a recycled generation or a scene change.
        uint64_t group=0;
        for (const auto& candidate:p->slots) {
            if (wide) break; // Certified groups are assigned upstream.
            if (!candidate.open || !candidate.cohort206 || candidate.wide207 || candidate.plan.running ||
                candidate.plan.done || candidate.plan.failed) continue;
            unsigned members=0;
            bool compatible=true;
            for (const auto& peer:p->slots) {
                if (!peer.open || peer.cohort206!=candidate.cohort206) continue;
                ++members;
                if (peer.plan.running || peer.plan.done || peer.plan.failed ||
                    peer.key206.load(std::memory_order_relaxed)==key) compatible=false;
            }
            if (compatible && members<4u) { group=candidate.cohort206; break; }
        }
        w.cohort206=group ? group : gen;
        w.key206.store(key,std::memory_order_relaxed);
        w.seal206.store(gen,std::memory_order_release);
    }
    w.open=true;
    *out={epoch,gen,slot};
    return 1;
}

int gt6_v86_book189(gt6_v86_pool* p,uint64_t epoch,uint64_t expire,gt6_v86_ticket* out) {
    return book_input206(p,epoch,expire,0,out);
}
int gt6_v86_book206(gt6_v86_pool* p,uint64_t epoch,uint64_t expire,uint64_t key,gt6_v86_ticket* out) {
    return key ? book_input206(p,epoch,expire,key,out) : 0;
}
int gt6_v86_book207(gt6_v86_pool* p,uint64_t epoch,uint64_t expire,uint64_t key,gt6_v86_ticket* out) {
    return key ? book_input206(p,epoch,expire,key,out,true) : 0;
}

int gt6_v86_book210(gt6_v86_pool* p,uint64_t epoch,uint64_t expire,uint64_t key,gt6_v86_ticket* out) {
    return key ? book_input206(p,epoch,expire,key,out,true,true) : 0;
}
int gt6_v86_graph_stats210(gt6_v86_pool* p,gt6_v86_graph210* out) {
    if (!p || !out) return 0;
    std::lock_guard<std::mutex> hold(p->gate);
    *out=p->stats210;
    return 1;
}
int gt6_v86_activate206(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,gt6_batch204_seal seal,
                        const void* owner,uint32_t cost,uint32_t urgent,uint64_t key) {
    return gt6_v86_activate_car206(p,t,fn,seal,owner,cost,urgent,key,nullptr);
}

int gt6_v86_activate_car206(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,gt6_batch204_seal seal,
                            const void* owner,uint32_t cost,uint32_t urgent,uint64_t key,
                            const gt6_v86_car206* car) {
    if (car && (!car->run || !car->race || !car->view || !car->owner || !car->generation)) return 0;
    if (!p || !fn || !seal || !key || !cost || !owner ||
        t.slot>=windows || !t.generation || t.generation==UINT64_MAX) return 0;
    auto& w=p->slots[t.slot];
    p->offers206.fetch_add(1,std::memory_order_relaxed);
    // A successful exchange leases this particular generation. A concurrent
    // close or epoch advance may cancel it, but cannot recycle the buffer.
    uint64_t gen=t.generation;
    if (w.seal206.load(std::memory_order_acquire)!=gen ||
        w.key206.load(std::memory_order_relaxed)!=key ||
        p->visible_epoch.load(std::memory_order_acquire)!=t.epoch ||
        !w.seal206.compare_exchange_strong(gen,UINT64_MAX,std::memory_order_acq_rel)) return 0;
    struct Release {
        Window& window;
        ~Release() { window.seal206.store(0,std::memory_order_release); }
    } release{w};
    const auto expiry=w.expire;
    const bool wide=w.wide207;
    const gt6_w86_node node{0,cost,expiry};
    gt6_w86_plan plan;
    if (wide) {
        // Also enforce the provenance boundary here. The seal callback
        // itself can read local storage, even if it eventually rejects.
        if (!car || !car->input_plan) return 0;
        // This booking holds exactly one zero-parent node. The dormant plan
        // already owns the generation and was zeroed before the seal lease.
        if (expiry<=cost || gt6_v86_now_us()>expiry-cost) return 0;
    } else if (!gt6_w86_build(&plan,t.generation,&node,1u,p->cfg.sched,urgent ? 1u : 0u) ||
               gt6_w86_next(&plan,t.generation,gt6_v86_now_us())<0) return 0;
    uint32_t bytes=0;
    try { bytes=seal(owner,w.tasks[0].input,GT6_V86_BYTES); }
    catch (...) { return 0; }
    if (!bytes || bytes>GT6_V86_BYTES) return 0;
    const uint64_t ready=gt6_v86_now_us();
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) return 0;
    p->apply_pending_retire(t.slot);
    if (p->stop || p->find(t)!=&w || !w.cohort206 || w.plan.count ||
        (wide ? gt6_v86_now_us()>expiry-cost :
                gt6_w86_next(&plan,t.generation,gt6_v86_now_us())<0)) return 0;
    const bool active=p->runnable();
    if (wide) {
        p->dispatch203.generation=0;
        p->alert203=0;
        p->ready_change205();
        w.plan.count=w.plan.ready=w.plan.order[0]=w.plan.serial=1u;
        w.plan.mode=p->cfg.sched;
        w.plan.urgent=urgent ? 1u : 0u;
        w.plan.latest[0]=expiry-cost;
        w.sealed204=true;
        auto& job=w.tasks[0];
        job.leaf=fn;
        job.run=nullptr;
        job.kind=GT6_V86_SPU;
        job.bytes=bytes;
        job.written=0;
        job.need=expiry;
        job.posted=++p->order;
        ++p->counters.accepted;
        if (p->watching204) p->bell204.store(true,std::memory_order_release);
    } else {
        const uint64_t cohort=w.cohort206;
        const gt6_v86_task task{node,GT6_V86_SPU,{nullptr,bytes},nullptr};
        publish86(p,w,plan,t.epoch,&task,fn,true);
        w.cohort206=cohort;
    }
    w.car206=car ? *car : gt6_v86_car206{};
    if (car) {
        ++p->inputs206.certified;
        if (car->input_plan) ++p->inputs206.preplanned;
    }
    w.producer205=key;
    w.cost205=cost;
    w.transferred205=false;
    w.result205.store(0,std::memory_order_relaxed);
    w.cancel205.store(false,std::memory_order_relaxed);
    w.ready204=ready;
    w.expire=expiry;
    ++p->queue204.posted;
    ++p->inputs206.admitted;
    if (wide && w.graph210) {
        if (urgent) ++p->stats210.targeted;
        if (!active) {
            // A new ready leaf or a released dependency clears this hint
            // under the same gate. take_dispatch203 also checks retirement.
            p->dispatch203=t;
            ++p->stats210.solo_hints;
        }
    }
    // A first publication always wakes a lane. Never trade another
    // available lane for a bigger batch.
    if (!active || p->cfg.workers>1u) {
        ++p->inputs206.wakes;
        if (wide) lock.unlock();
        p->wake.notify_one();
    }
    return 1;
}
int gt6_v86_input_stats206(gt6_v86_pool* p,gt6_v86_input206* out) {
    if (!p || !out) return 0;
    std::lock_guard<std::mutex> hold(p->gate);
    *out=p->inputs206;
    out->offered=p->offers206.load(std::memory_order_relaxed);
    out->refused=out->offered-out->admitted;
    return 1;
}
int gt6_v86_cohort_stats207(gt6_v86_pool* p,gt6_v86_cohort207* out) {
    if (!p || !out) return 0;
    std::lock_guard<std::mutex> hold(p->gate);
    *out=p->stats207;
    return 1;
}

void gt6_v86_burst204(gt6_v86_pool* p,uint32_t budget) {
    if (!p) return;
    std::lock_guard<std::mutex> hold(p->gate);
    p->burst_us204=std::min(budget,32u);
    if (!budget) {
        p->arm204=false;
        p->bell204.store(true,std::memory_order_release);
    }
}
int gt6_v86_burst_stats204(gt6_v86_pool* p,uint64_t* waits,uint64_t* arrivals,uint32_t* active) {
    if (!p || !waits || !arrivals || !active) return 0;
    std::lock_guard<std::mutex> hold(p->gate);
    *waits=p->waits204;
    *arrivals=p->arrivals204;
    *active=p->watching204 || p->arm204;
    return 1;
}

int gt6_v86_queue_stats204(gt6_v86_pool* p,gt6_v86_queue204* out) {
    if (!p || !out) return 0;
    std::lock_guard<std::mutex> hold(p->gate);
    *out=p->queue204;
    return 1;
}

int gt6_v86_alert203(gt6_v86_pool* p,gt6_v86_ticket t) {
    if (!p) return 0;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock || p->stop || p->alert203 || p->runnable()) return 0;
    auto* w=p->find(t);
    if (!w || w->plan.count || w->alerted203 || gt6_v86_now_us()>=w->expire) return 0;
    w->alerted203=true;
    p->alert203=t.generation;
    ++p->alerts203;
    if (p->watching204) { ++p->queue204.suppressed; return 1; }
    if (p->burst_us204) p->arm204=true;
    p->wake.notify_one();
    return 1;
}

static int activate_tiles(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,bool grouped,
                        const gt6_v86_span* tiles,uint32_t n,uint32_t cost,uint32_t urgent,
                        bool prefix=false,bool fused=false,bool early=false) {
    if (!p || !fn || !tiles || (fused ? n!=1 : n<2 || n>4) || !cost) return 0;
    for (uint32_t i=0;i<n;++i)
        if (!tiles[i].data || !tiles[i].bytes || tiles[i].bytes>GT6_V86_BYTES) return 0;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) return 0;
    p->reap();
    auto* w=p->find(t);
    if (p->stop || !w || w->plan.count || w->cohort206) return 0;
    uint64_t pending,running;
    p->counts(pending,running);
    const uint32_t nodes_needed=grouped ? 1u : n;
    // The dormant booking is already included in pending. A fused leaf is
    // worthwhile only if it need not queue behind a full set of workers.
    if (fused && pending+running>p->cfg.workers) {
        ++p->counters.refused;
        return 0;
    }
    if (pending-1+nodes_needed>std::max(4u,2u*p->cfg.workers)) return 0;
    gt6_w86_node nodes[4];
    gt6_v86_task jobs[4];
    for (uint32_t i=0;i<n;++i) {
        nodes[i]={0,cost,w->expire};
        jobs[i]={nodes[i],GT6_V86_SPU,tiles[i],nullptr};
    }
    gt6_w86_plan plan;
    if (!gt6_w86_build(&plan,t.generation,nodes,nodes_needed,p->cfg.sched,urgent ? flag86(nodes_needed)-1u : 0u) ||
        gt6_w86_next(&plan,t.generation,gt6_v86_now_us())<0 || plan.failed) return 0;
    const bool direct=early && !p->runnable();
    if (direct) {
        // The worker must reacquire this gate before seeing the plan. The
        // wake can overlap the private copy without exposing incomplete data.
        // Only coalesce if no worker has rechecked the predicate since
        // this same ticket's alert. All state transitions use p->gate.
        if (p->alert203==t.generation) ++p->joined203;
        else p->wake.notify_one();
        ++p->early_wakes203;
    }
    publish86(p,*w,plan,t.epoch,jobs,fn);
    if (fused) w->expire=nodes[0].need_us;
    if (grouped) {
        w->group_cancelled.store(false,std::memory_order_relaxed);
        w->grouped=n;
        w->prefix_mode=prefix;
        if (prefix) w->prefix.store(0,std::memory_order_relaxed);
        w->expire=nodes[0].need_us;
        for (uint32_t i=1;i<n;++i) {
            auto& dst=w->tasks[i];
            dst.kind=GT6_V86_SPU;
            dst.leaf=fn;
            dst.bytes=tiles[i].bytes;
            dst.written=0;
            std::memcpy(dst.input,tiles[i].data,dst.bytes);
        }
    }
    if (direct) p->dispatch203=t;
    lock.unlock();
    if (!direct) {
        if (grouped || fused) p->wake.notify_one(); else p->wake.notify_all();
    }
    return 1;
}

int gt6_v86_activate189(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,
                        const gt6_v86_span* tiles,uint32_t n,uint32_t cost,uint32_t urgent) {
    return activate_tiles(p,t,fn,false,tiles,n,cost,urgent);
}
int gt6_v86_activate191(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,
                        const gt6_v86_span* tiles,uint32_t n,uint32_t cost,uint32_t urgent) {
    return activate_tiles(p,t,fn,true,tiles,n,cost,urgent);
}

/* Pure, independent leaves only. The worker publishes a prefix into
 * private storage. The owner never spins, never exposes a partial result
 * to the guest and never borrows storage from a recycled generation. */
int gt6_v86_activate197(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,
                        const gt6_v86_span* tiles,uint32_t n,uint32_t cost,uint32_t urgent) {
    return activate_tiles(p,t,fn,true,tiles,n,cost,urgent,true);
}

int gt6_v86_activate202(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,
                        gt6_v86_span input,uint32_t cost,uint32_t urgent) {
    return activate_tiles(p,t,fn,false,&input,1u,cost,urgent,false,true);
}

int gt6_v86_activate203(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,
                        gt6_v86_span input,uint32_t cost,uint32_t urgent) {
    return activate_tiles(p,t,fn,false,&input,1u,cost,urgent,false,true,true);
}

static int activate_sealed204(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,
                             gt6_batch204_seal seal,const void* owner,uint32_t cost,uint32_t urgent,
                             uint32_t early,uint64_t producer) {
    if (!p || !fn || !seal || !owner || !cost) return 0;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) return 0;
    p->reap();
    auto* w=p->find(t);
    if (p->stop || !w || w->plan.count || w->cohort206) return 0;
    if (!producer) {
        uint64_t pending,running;
        p->counts(pending,running);
        if (pending+running>p->cfg.workers) { ++p->counters.refused; return 0; }
    }
    const gt6_w86_node node{0,cost,w->expire};
    gt6_w86_plan plan;
    if (!gt6_w86_build(&plan,t.generation,&node,1u,p->cfg.sched,urgent ? 1u : 0u)) return 0;
    const auto now=gt6_v86_now_us();
    if (gt6_w86_next(&plan,t.generation,now)<0) return 0;
    bool joinable=false;
    bool share_wake=false;
    if (producer) {
        uint32_t occupied=0;
        for (const auto& candidate:p->slots) {
            // Dormant tickets hold storage, but they cannot occupy workers.
            for (uint32_t i=0;i<candidate.plan.count;++i)
                if ((candidate.plan.running&flag86(i)) ||
                    (candidate.open && !((candidate.plan.done|candidate.plan.failed)&flag86(i)))) ++occupied;
            if (candidate.open && candidate.producer205 && candidate.producer205!=producer &&
                candidate.plan.ready && candidate.tasks[0].leaf==fn &&
                candidate.plan.latest[0]>=now && candidate.plan.latest[0]-now>=cost &&
                plan.latest[0]-now>=candidate.cost205) joinable=true;
        }
        // A full pool may queue one sealed packet without waiting. A second
        // extra credit requires an already-ready independent companion.
        if (occupied>p->cfg.workers+1u || (occupied==p->cfg.workers+1u && !joinable) ||
            (occupied==p->cfg.workers && !joinable && plan.latest[0]-now<cost)) {
            ++p->counters.refused;
            ++p->stats205.refused;
            return 0;
        }
        share_wake=joinable && occupied>=p->cfg.workers;
    }
    // Let a sleeping worker approach the gate while the private packet is
    // being assembled. Publication, cancellation and claiming share the gate.
    const bool direct=early && !p->runnable();
    if (direct) {
        if (p->alert203==t.generation) {
            ++p->joined203;
            p->alert203=0;
        } else if (p->watching204) ++p->queue204.suppressed;
        else p->wake.notify_one();
        if (p->burst_us204 && !p->watching204) p->arm204=true;
        ++p->early_wakes203;
    }
    const uint32_t bytes=seal(owner,w->tasks[0].input,GT6_V86_BYTES);
    if (!bytes || bytes>GT6_V86_BYTES) return 0;
    const uint64_t ready=gt6_v86_now_us();
    if (gt6_w86_next(&plan,t.generation,ready)<0) return 0;
    const gt6_v86_task task{node,GT6_V86_SPU,{nullptr,bytes},nullptr};
    publish86(p,*w,plan,t.epoch,&task,fn,true);
    if (producer) {
        w->producer205=producer;
        w->cost205=cost;
        w->transferred205=false;
        w->result205.store(0,std::memory_order_relaxed);
        w->cancel205.store(false,std::memory_order_relaxed);
    }
    w->ready204=ready;
    ++p->queue204.posted;
    w->expire=node.need_us;
    if (direct) p->dispatch203=t;
    // An already-ready tagged packet has had its notification before its
    // producer dropped the gate. Its companion does not need a second wake.
    if (producer && !direct && !share_wake) p->wake.notify_one();
    lock.unlock();
    if (!producer && !direct) p->wake.notify_one();
    return 1;
}

int gt6_v86_activate204(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,
                        gt6_batch204_seal seal,const void* owner,uint32_t cost,uint32_t urgent,uint32_t early) {
    return activate_sealed204(p,t,fn,seal,owner,cost,urgent,early,0);
}
int gt6_v86_activate205(gt6_v86_pool* p,gt6_v86_ticket t,w2_compute fn,
                        gt6_batch204_seal seal,const void* owner,uint32_t cost,uint32_t urgent,
                        uint32_t early,uint64_t producer) {
    return producer ? activate_sealed204(p,t,fn,seal,owner,cost,urgent,early,producer) : 0;
}

int gt6_v86_dispatch203_stats(gt6_v86_pool* p,uint64_t* wakes,uint64_t* claims) {
    if (!p || !wakes || !claims || wakes==claims) return 0;
    std::lock_guard<std::mutex> lock(p->gate);
    *wakes=p->early_wakes203;
    *claims=p->direct_claims203;
    return 1;
}

int gt6_v86_alert203_stats(gt6_v86_pool* p,uint64_t* alerts,uint64_t* joined) {
    if (!p || !alerts || !joined || alerts==joined) return 0;
    std::lock_guard<std::mutex> lock(p->gate);
    *alerts=p->alerts203;
    *joined=p->joined203;
    return 1;
}

uint32_t gt6_v86_collect197(gt6_v86_pool* p,gt6_v86_ticket t,void* out,uint32_t pitch,
                            const uint32_t* expected,uint32_t tiles) {
    if (!p || !out || !expected || t.slot>=windows || tiles<2 || tiles>4 ||
        !pitch || pitch>GT6_V86_BYTES) return 0;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) return 0;
    p->apply_pending_retire(t.slot);
    Window* w=p->find(t);
    if (!w || !w->prefix_mode || w->grouped!=tiles || w->taken ||
        w->plan.failed || !w->expire || gt6_v86_now_us()>w->expire) return 0;
    const auto ready=w->prefix.load(std::memory_order_acquire);
    if (!ready || ready>tiles) { ++p->counters.missed; return 0; }
    struct Input { uint32_t count; alignas(32) unsigned char bytes[2304]; };
    Input suffix[3];
    const auto fn=w->tasks[0].leaf;
    if (!fn) return 0;
    for (uint32_t i=0;i<tiles;++i) {
        const auto& j=w->tasks[i];
        if (j.leaf!=fn || !expected[i] || expected[i]>pitch ||
            (i<ready ? j.written!=expected[i] : j.bytes>sizeof suffix[0].bytes)) return 0;
    }
    auto* dst=static_cast<unsigned char*>(out);
    for (uint32_t i=0;i<ready;++i)
        std::memcpy(dst+i*pitch,w->tasks[i].output,expected[i]);
    for (uint32_t i=ready;i<tiles;++i) {
        auto& s=suffix[i-ready];
        s.count=w->tasks[i].bytes;
        std::memcpy(s.bytes,w->tasks[i].input,s.count);
    }
    const auto deadline=w->expire;
    w->taken=1;
    p->counters.taken+=ready;
    p->close(*w);
    lock.unlock();
    // A running leaf may finish privately. Cancellation stops the next
    // sibling. Compute only the unclaimed suffix on the original owner.
    for (uint32_t i=ready;i<tiles;++i) {
        const auto& s=suffix[i-ready];
        SavedFP fp;
        try {
            if (fn(s.bytes,s.count,dst+i*pitch,pitch)!=expected[i]) return 0;
        } catch (...) { return 0; }
    }
    return gt6_v86_now_us()<=deadline && p->visible_epoch.load(std::memory_order_acquire)==t.epoch ? ready : 0;
}

uint32_t gt6_v86_read187(gt6_v86_pool* p,gt6_v86_ticket t,uint32_t i,void* dst,uint32_t cap) {
    if (!p || !dst || !cap) return 0;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) return 0;
    Window* w=p->find(t);
    if (!w || w->sealed204 || w->grouped || i>=w->plan.count || !w->tasks[i].leaf || (w->taken&flag86(i))) return 0;
    const auto& j=w->tasks[i];
    /* All siblings must be complete before the first copy. Never partially
     * publish to LS. The consumer assembles copies in private scratch. */
    if (w->plan.done!=flag86(w->plan.count)-1u || cap<j.written || gt6_v86_now_us()>j.need) {
        ++p->counters.missed;
        return 0;
    }
    std::memcpy(dst,j.output,j.written);
    w->taken|=flag86(i);
    ++p->counters.taken;
    return j.written;
}

int gt6_v86_collect188(gt6_v86_pool* p,gt6_v86_ticket t,void* out,uint32_t pitch,
                       const uint32_t* expected,uint32_t tiles) {
    if (!p || t.slot>=windows || !out || !expected || tiles<2 || tiles>4 || !pitch || pitch>GT6_V86_BYTES)
        return 0;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) return 0;
    p->apply_pending_retire(t.slot);
    Window* w=p->find(t);
    const uint32_t all=w && w->grouped ? 1u : flag86(tiles)-1u;
    if (!w || w->prefix_mode || w->taken || !w->expire || (w->grouped ? w->grouped : w->plan.count)!=tiles ||
        w->plan.failed || w->plan.done!=all || gt6_v86_now_us()>w->expire) {
        ++p->counters.missed;
        return 0;
    }
    for (uint32_t i=0;i<tiles;++i) {
        const auto& job=w->tasks[i];
        if (!job.leaf || job.kind!=GT6_V86_SPU || !expected[i] || expected[i]>pitch ||
            job.written!=expected[i]) return 0;
    }
    auto* dst=static_cast<unsigned char*>(out);
    for (uint32_t i=0;i<tiles;++i)
        std::memcpy(dst+i*pitch,w->tasks[i].output,w->tasks[i].written);
    w->taken=all;
    p->counters.taken+=tiles;
    p->close(*w);
    return 1;
}

static void deferred_retire(gt6_v86_pool* p,gt6_v86_ticket t,bool leaf_only=false) {
    auto& pending=leaf_only ? p->retired_leaf[t.slot] : p->retired[t.slot];
    auto old=pending.load(std::memory_order_relaxed);
    while (old<t.generation && !pending.compare_exchange_weak(old,t.generation,
           std::memory_order_release,std::memory_order_relaxed)) {}
}

void gt6_v86_release187(gt6_v86_pool* p,gt6_v86_ticket t) {
    if (!p || t.slot>=windows || !t.generation) return;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) { deferred_retire(p,t); return; }
    Window* w=p->find(t);
    if (w) p->close(*w);
}
int gt6_v86_boost(gt6_v86_pool* p,gt6_v86_ticket t,uint32_t mask) {
    if (!p) return 0;
    std::lock_guard<std::mutex> lock(p->gate);
    auto* w=p->find(t);
    const int boosted=w ? gt6_w86_urgent(&w->plan,t.generation,mask) : 0;
    if (boosted) p->ready_change205();
    return boosted;
}
int gt6_v86_status(gt6_v86_pool* p,gt6_v86_ticket t,uint32_t i) {
    if (!p) return -1;
    std::lock_guard<std::mutex> lock(p->gate);
    auto* w=p->find(t);
    if (!w || i>=w->plan.count || ((w->plan.failed|w->taken)&flag86(i)) ||
        gt6_v86_now_us()>w->tasks[i].need) return -1;
    return (w->plan.done & flag86(i)) ||
           (w->producer205 && i==0u && w->result205.load(std::memory_order_acquire)) ? 1 : 0;
}
uint32_t gt6_v86_take(gt6_v86_pool* p,gt6_v86_ticket t,uint32_t i,void* out,uint32_t cap) {
    if (!p) return 0;
    std::lock_guard<std::mutex> lock(p->gate);
    auto* w=p->find(t);
    if (!w || w->sealed204 || w->grouped || i>=w->plan.count || (w->taken&flag86(i))) return 0;
    w->taken|=flag86(i);
    const auto& job=w->tasks[i];
    if (!(w->plan.done & flag86(i)) || !out || cap<job.written || gt6_v86_now_us()>job.need) {
        ++p->counters.missed;
        return 0;
    }
    std::memcpy(out,job.output,job.written);
    ++p->counters.taken;
    return job.written;
}
/* A consumer never waits on a preempted worker. Deferred retirement is
 * generation-qualified and is drained before the next claim or submission. */
uint32_t gt6_v86_take_leaf(gt6_v86_pool* p,gt6_v86_ticket t,void* out,uint32_t cap) {
    if (!p || !t.generation || t.slot>=windows) return 0;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) {
        deferred_retire(p,t,true);
        return 0;
    }
    auto* w=p->find(t);
    if (!w || w->sealed204 || w->grouped || w->plan.count!=1 || !w->tasks[0].leaf) return 0;
    auto& job=w->tasks[0];
    const uint32_t bytes=out && (w->plan.done&1u) && cap>=job.written &&
                        gt6_v86_now_us()<=job.need ? job.written : 0u;
    if (bytes) { std::memcpy(out,job.output,bytes); ++p->counters.taken; }
    else ++p->counters.missed;
    p->close(*w);
    return bytes;
}
int gt6_v86_take204(gt6_v86_pool* p,gt6_v86_ticket t,void* out,uint32_t expected,
                    gt6_batch204_match match,const void* owner) {
    if (!p || !t.generation || t.slot>=windows || !out || !expected || !match || !owner) return 0;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) { deferred_retire(p,t,true); return 0; }
    auto* w=p->find(t);
    if (!w || !w->sealed204 || w->producer205 || w->plan.count!=1u) return 0;
    const auto& job=w->tasks[0];
    int result=0;
    if ((w->plan.done&1u) && job.written==expected && gt6_v86_now_us()<=job.need) {
        if (!match(owner,job.input,job.bytes)) result=-1;
        else if (gt6_v86_now_us()<=job.need) {
            std::memcpy(out,job.output,expected);
            ++p->counters.taken;
            result=1;
        }
    }
    if (result<=0) ++p->counters.missed;
    p->close(*w);
    return result;
}
int gt6_v86_take205(gt6_v86_pool* p,gt6_v86_ticket t,void* out,uint32_t expected,
                    gt6_batch204_match match,const void* owner,uint64_t producer) {
    if (!p || !t.generation || t.slot>=windows || !out || !expected || !match || !owner || !producer)
        return -2;
    std::unique_lock<std::mutex> lock(p->gate,std::try_to_lock);
    if (!lock) return -2;
    p->apply_pending_retire(t.slot);
    auto* w=p->find(t);
    if (!w || w->producer205!=producer || !w->sealed204 || w->plan.count!=1u) return -2;
    const auto& job=w->tasks[0];
    const bool finished=(w->plan.done&1u)!=0;
    const uint32_t bytes=finished ? job.written : w->result205.load(std::memory_order_acquire);
    int result=0;
    if (bytes==expected && gt6_v86_now_us()<=job.need) {
        if (!match(owner,job.input,job.bytes)) result=-1;
        else if (gt6_v86_now_us()<=job.need) {
            std::memcpy(out,job.output,bytes);
            ++p->counters.taken;
            if (!finished) {
                w->transferred205=true;
                ++p->counters.published;
                if (w->cohort206) ++p->inputs206.early;
                else ++p->stats205.early_taken;
            }
            result=1;
        }
    }
    if (result<=0) ++p->counters.missed;
    p->close(*w);
    return result;
}
int gt6_v86_group_stats205(gt6_v86_pool* p,gt6_v86_group205* out) {
    if (!p || !out) return 0;
    std::lock_guard<std::mutex> lock(p->gate);
    *out=p->stats205;
    return 1;
}
int gt6_v86_retire(gt6_v86_pool* p,gt6_v86_ticket t) {
    if (!p) return 0;
    std::lock_guard<std::mutex> lock(p->gate);
    auto* w=p->find(t);
    if (!w) return 0;
    p->close(*w);
    return 1;
}
int gt6_v86_stats(gt6_v86_pool* p,gt6_v86_counters* out) {
    if (!p || !out) return 0;
    std::lock_guard<std::mutex> lock(p->gate);
    *out=p->counters;
    p->counts(out->pending,out->running);
    return 1;
}

namespace {
static_assert(sizeof(rsx0186_output)<=GT6_V86_BYTES && sizeof(rsx0186_input)<=GT6_V86_BYTES);
uint32_t prepare_indices(gt6_v86_span in,const gt6_v86_span*,uint32_t mask,
                         void* out,uint32_t capacity) {
    if (mask || in.bytes<offsetof(rsx0186_input,raw) || in.bytes>sizeof(rsx0186_input) ||
        capacity<sizeof(rsx0186_output)) return 0;
    rsx0186_input src;
    std::memcpy(&src,in.data,in.bytes);
    if (src.indexed>1 || src.count>RSX0186_PREP_LIMIT ||
        in.bytes!=offsetof(rsx0186_input,raw)+src.indexed*src.count*sizeof(uint32_t)) return 0;
    const rsx0186_indices args{src.primitive,src.count,src.bias,0,src.indexed*src.count,
                               src.indexed ? src.raw : nullptr};
    rsx0186_output result;
    if (!rsx0186_prepare(&args,result.words,RSX0186_PREP_WORDS,&result.meta)) return 0;
    const auto bytes=uint32_t(offsetof(rsx0186_output,words)+result.meta.count*sizeof(uint32_t));
    std::memcpy(out,&result,bytes);
    return bytes;
}
int draw_issue(void* ctx,uint64_t lease,void* raw) {
    auto* p=static_cast<gt6_v86_pool*>(ctx);
    auto* job=static_cast<rsx0186_job*>(raw);
    if (!p || !job || lease<=p->last_draw_lease || lease!=job->frozen.lease ||
        job->input.count>RSX0186_PREP_LIMIT || job->input.indexed>1) return 0;
    for (auto& d:p->draws) {
        if (d.key) continue;
        const uint32_t bytes=uint32_t(offsetof(rsx0186_input,raw)+
            job->input.count*job->input.indexed*sizeof(uint32_t));
        const gt6_v86_task task{{0,job->cost_us,job->need_us},GT6_V86_RSX,
                                 {&job->input,bytes},prepare_indices};
        if (!gt6_v86_submit(p,job->frozen.epoch,&task,1,0,&d.ticket)) return 0;
        p->last_draw_lease=lease;
        d.key=lease; d.owner=job; d.complete=false;
        return 1;
    }
    return 0;
}
int draw_poll(void* ctx,uint64_t lease) {
    if (!ctx || !lease) return 0;
    auto* p=static_cast<gt6_v86_pool*>(ctx);
    for (auto& d:p->draws) if (d.key==lease) {
        if (!d.complete && gt6_v86_status(p,d.ticket,0)==1) {
            d.complete=gt6_v86_take(p,d.ticket,0,&d.owner->output,sizeof(d.owner->output))!=0;
        }
        return d.complete && gt6_v86_now_us()<=d.owner->need_us;
    }
    return 0;
}
void draw_release(void* ctx,uint64_t lease) {
    if (!ctx || !lease) return;
    auto* p=static_cast<gt6_v86_pool*>(ctx);
    for (auto& d:p->draws) if (d.key==lease) {
        gt6_v86_retire(p,d.ticket);
        d={};
        return;
    }
}
}
int gt6_v86_rsx_callbacks(gt6_v86_pool* p,rsx0186_callbacks* out) {
    if (!out) return 0;
    *out={};
    if (!p || !p->cfg.rsx_prep) return 0;
    *out={sizeof(*out),RSX0186_ABI,p,draw_issue,draw_poll,draw_release};
    return 1;
}
