#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

struct gt6_put_key {
    uint32_t kind, spu, image, overlay, ctx_pc, predicate;

    bool operator==(const gt6_put_key& other) const {
        return kind==other.kind && spu==other.spu && image==other.image &&
               overlay==other.overlay && ctx_pc==other.ctx_pc && predicate==other.predicate;
    }
};

struct gt6_put_totals {
    uint64_t recorded, overflow, initializing;
};

template<std::size_t Slots=256>
class gt6_put_histogram {
    static_assert(Slots && (Slots & (Slots-1))==0, "capacity must be a power of two");
    static_assert(std::atomic<uint32_t>::is_always_lock_free &&
                  std::atomic<uint64_t>::is_always_lock_free, "PUT counters must be lock-free");
    enum : uint32_t { empty, initializing, ready };
    struct Entry {
        std::atomic<uint32_t> state{};
        gt6_put_key key{};
        std::atomic<uint64_t> count{};
    };
    Entry entries[Slots]{};
    std::atomic<uint64_t> overflow_count{}, initializing_count{};

public:
    void record(const gt6_put_key& key) {
        uint32_t hash=2166136261u;
        for (uint32_t field : {key.kind,key.spu,key.image,key.overlay,key.ctx_pc,key.predicate})
            hash=(hash^field)*16777619u;
        for (std::size_t i=0;i<Slots && i<8;++i) {
            auto& entry=entries[(hash+i)&(Slots-1)];
            auto state=entry.state.load(std::memory_order_acquire);
            if (state==empty &&
                entry.state.compare_exchange_strong(state,initializing,std::memory_order_acq_rel)) {
                entry.key=key;
                entry.count.store(1,std::memory_order_relaxed);
                entry.state.store(ready,std::memory_order_release);
                return;
            }
            // Skipping an unpublished key could create a duplicate bucket.
            if (state==initializing) {
                initializing_count.fetch_add(1,std::memory_order_relaxed);
                return;
            }
            if (entry.key==key) {
                entry.count.fetch_add(1,std::memory_order_relaxed);
                return;
            }
        }
        overflow_count.fetch_add(1,std::memory_order_relaxed);
    }

    template<typename Emit>
    gt6_put_totals drain(Emit emit) {
        gt6_put_totals totals{};
        for (auto& entry : entries) {
            if (entry.state.load(std::memory_order_acquire)!=ready) continue;
            const auto count=entry.count.exchange(0,std::memory_order_relaxed);
            if (count) emit(entry.key,count);
            totals.recorded+=count;
        }
        totals.overflow=overflow_count.exchange(0,std::memory_order_relaxed);
        totals.initializing=initializing_count.exchange(0,std::memory_order_relaxed);
        return totals;
    }
};
