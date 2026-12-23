#pragma once
#include "gt6_input_plan_0206.h"
#include "ps3recomp/include/gcm_producer_0192.h"
#include <atomic>
#include <cstdint>

// The submitter owns the vehicle roots. An img249 owner adds one dependency
// edge only after the original descriptor, J write and matching GET were
// proved. No worker owns a guest pointer, a label, or a vehicle identity.
inline bool gt6_vehicle_graph210_enabled()
{
    static const bool on=[] {
        const char* s=std::getenv("GT6_VH_GRAPH_0210");
        if (!s || std::strcmp(s,"1") || !gt6_plan_enabled206() || !gt6_cohort_enabled207()) return false;
        // A disabled pool must not turn on the provenance path on its own.
        const char* w=std::getenv("GT6_VH_WORKERS");
        return w && (!std::strcmp(w,"auto") ||
                     ((*w=='1' || *w=='2' || *w=='4') && !w[1]));
    }();
    return on;
}
struct Gt6VehicleHub210 {
    struct Root {
        uint64_t run,submit,plan;
        uint32_t race,view,present,owner,generation,render,model,pass;
    };
    struct Packet {
        uint64_t run,submit,plan,scope,jgen,dma;
        uint32_t race,view,owner,generation,link,address;
        static Packet current() {
            const auto& a=gcm_tls206;
            const auto& s=gcm_tls192;
            const auto& o=gcm_tls199;
            if ((!gcm_trace192 && !gt6_vehicle_graph210_enabled()) || s.module!=249 || !s.tick[3] || s.tick[4] ||
                !a.input_plan || !o.submit || !a.owner || !a.owner_gen || !a.race || !a.view ||
                !gcm_same206(&a,&s) || (a.address&3u) || (a.link&3u) ||
                !o.request_qpc || o.request_qpc>o.write_qpc || o.write_qpc>s.tick[3] ||
                o.generation!=a.generation || o.run!=a.run || o.scope!=a.scope || o.dma!=a.dma ||
                o.write_qpc!=a.write || o.link!=a.link || o.address!=a.address) return {};
            return {a.run,o.submit,a.input_plan,a.scope,a.generation,a.dma,
                    a.race,a.view,a.owner,a.owner_gen,a.link,a.address};
        }
        bool matches(const Packet& b) const {
            return run && run==b.run && submit==b.submit && plan==b.plan && scope==b.scope &&
                jgen==b.jgen && dma==b.dma && race==b.race && view==b.view && owner==b.owner &&
                generation==b.generation && link==b.link && address==b.address;
        }
    };
    // A scoreboarding entry cannot survive a camera/scene switch or a
    // rebind. Per-owner revisions are independent across vehicles.
    std::atomic<uint64_t> scene{1};
    std::atomic<uint64_t> ownership[128]{};
    using Boundary=void (*)(bool);
    std::atomic<Boundary> boundary{nullptr};
    void signal(bool open) {
        if (const auto fn=boundary.load(std::memory_order_acquire)) fn(open);
    }
    void rebind(uint32_t owner) {
        ownership[car_slot(owner)].fetch_add(1,std::memory_order_acq_rel);
    }
    void reset() { scene.fetch_add(1,std::memory_order_acq_rel); }
    struct Row {
        std::atomic_flag busy=ATOMIC_FLAG_INIT;
        Root data{};
        uint64_t scene_rev=0,owner_rev=0;
        std::atomic<uint64_t> version{0};
    };
    struct alignas(64) Lane { std::atomic_flag busy=ATOMIC_FLAG_INIT; };
    struct Lease {
        Packet job{};
        uint64_t version=0,scene_rev=0,owner_rev=0;
        Lease()=default;
        Lease(const Lease&)=delete;
        Lease& operator=(const Lease&)=delete;
    };
    // Aliasing these tables can only decline offload. A stale submit cannot
    // retire or publish into the newer submit that displaced it.
    Row roots[512]{};
    Lane cars[128]{},targets[256]{};
    std::atomic<uint64_t> published{0},accepted{0},conflicts{0},unmatched{0},stale{0};
    static uint32_t car_slot(uint32_t id) { return (id^(id>>7)^(id>>16))&127u; }
    static uint32_t word_slot(uint32_t ea) { return ((ea>>2)^(ea>>10)^(ea>>18))&255u; }
    bool publish(const Root& r) {
        if (!r.run || !r.submit || !r.plan || !r.race || !r.view || !r.present ||
            !r.owner || !r.generation || !r.render) return false;
        auto& row=roots[r.submit&511u];
        if (row.busy.test_and_set(std::memory_order_acquire)) return false;
        const auto v=row.version.load(std::memory_order_relaxed);
        const bool ok=v!=UINT64_MAX && (row.data.run!=r.run || row.data.submit<r.submit);
        if (ok) {
            row.data=r;
            row.scene_rev=scene.load(std::memory_order_acquire);
            row.owner_rev=ownership[car_slot(r.owner)].load(std::memory_order_acquire);
            row.version.store(v+1,std::memory_order_release);
            published.fetch_add(1,std::memory_order_relaxed);
        }
        row.busy.clear(std::memory_order_release);
        return ok;
    }
    bool acquire(Lease& l,const Packet& p) {
        if (l.version) return false;
        auto& row=roots[p.submit&511u];
        if (!p.run || !p.submit || !p.plan || !p.scope || !p.jgen || !p.dma ||
            !p.link || !p.address || ((p.link|p.address)&3u) ||
            row.busy.test_and_set(std::memory_order_acquire)) {
            unmatched.fetch_add(1,std::memory_order_relaxed);
            return false;
        }
        const auto& r=row.data;
        const auto v=row.version.load(std::memory_order_relaxed);
        const auto scene_id=row.scene_rev,owner_id=row.owner_rev;
        const bool same=v && r.submit==p.submit && r.plan==p.plan && r.run==p.run &&
            scene_id==scene.load(std::memory_order_acquire) &&
            owner_id==ownership[car_slot(p.owner)].load(std::memory_order_acquire) &&
            r.race==p.race && r.view==p.view && r.owner==p.owner && r.generation==p.generation;
        row.busy.clear(std::memory_order_release);
        if (!same) { unmatched.fetch_add(1,std::memory_order_relaxed); return false; }
        auto& car=cars[car_slot(p.owner)].busy;
        if (!car.test_and_set(std::memory_order_acquire)) {
            if (!targets[word_slot(p.address)].busy.test_and_set(std::memory_order_acquire)) {
                l.job=p;
                l.version=v;
                l.scene_rev=scene_id;
                l.owner_rev=owner_id;
                accepted.fetch_add(1,std::memory_order_relaxed);
                return true;
            }
            car.clear(std::memory_order_release);
        }
        conflicts.fetch_add(1,std::memory_order_relaxed);
        return false;
    }
    bool current(const Lease& l) {
        if (l.version && l.job.matches(Packet::current()) &&
            l.scene_rev==scene.load(std::memory_order_acquire) &&
            l.owner_rev==ownership[car_slot(l.job.owner)].load(std::memory_order_acquire) &&
            roots[l.job.submit&511u].version.load(std::memory_order_acquire)==l.version) return true;
        stale.fetch_add(1,std::memory_order_relaxed);
        return false;
    }
    void release(Lease& l) {
        if (!l.version) return;
        targets[word_slot(l.job.address)].busy.clear(std::memory_order_release);
        cars[car_slot(l.job.owner)].busy.clear(std::memory_order_release);
        l.version=0;
    }
};

inline Gt6VehicleHub210 gt6_vehicle_production210;
