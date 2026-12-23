#pragma once
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

// A receipt is optional evidence. Neither ownership, completion nor a wake
// can depend on it. There is no EA-only lookup and no wait for the consumer.
namespace gt6_post208 {
inline bool active()
{
    static const bool on=[] {
        const char* attr=std::getenv("GT6_REQ_ATTR_0208");
        const char* trace=std::getenv("GT6_REQ_TRACE_0206");
        return attr && !std::strcmp(attr,"1") && trace && !std::strcmp(trace,"1");
    }();
    return on;
}
struct Token {
    uint64_t serial=0,run=0,submit=0,model=0;
};
struct Pending {
    Token key{};
    uintptr_t context=0;
    uint32_t job=0,payload=0;
};
struct Receipt {
    Token key{};
    uint64_t enter=0,before=0,post=0,advanced=0,retries=0;
};
struct alignas(64) Slot {
    std::atomic_flag busy=ATOMIC_FLAG_INIT;
    Receipt value{};
};
inline thread_local Pending pending{};
inline std::atomic<uint64_t> issued{0};
inline constexpr unsigned capacity=2048;
inline Slot records[capacity]{};

inline void begin(const void* context,uint32_t job,uint32_t payload,uint64_t model)
{
    if (!active()) return;
    pending={};
    if (context && job>=0x10000u && model)
        pending={{issued.fetch_add(1,std::memory_order_relaxed)+1u,0,0,model},
            reinterpret_cast<uintptr_t>(context),job,payload};
}
inline uint64_t associate(uint32_t ea,uint64_t run,uint64_t submit,uint64_t model)
{
    auto& p=pending;
    if (!run || !submit || !p.key.serial || !model || model!=p.key.model) return 0;
    if (ea==p.job && !p.key.run) {
        p.key.run=run;
        p.key.submit=submit;
    } else if (!ea || ea!=p.payload || p.key.run!=run || p.key.submit!=submit) return 0;
    return p.key.serial;
}
inline Token take(const void* context,uint32_t job)
{
    const auto p=pending;
    pending={};
    if (p.context!=reinterpret_cast<uintptr_t>(context) || !p.key.run || !p.key.submit ||
        p.job!=job) return {};
    return p.key;
}
inline void put(Token key,uint64_t enter,uint64_t before,uint64_t post,uint64_t advanced,uint64_t retries)
{
    if (!key.serial || !key.run || !key.submit || !key.model || !advanced ||
        key.model>enter || enter>before || before>post) return;
    auto& slot=records[key.serial%capacity];
    if (slot.busy.test_and_set(std::memory_order_acquire)) return;
    if (slot.value.key.serial<key.serial)
        slot.value={key,enter,before,post,advanced,retries};
    slot.busy.clear(std::memory_order_release);
}
inline Receipt get(uint64_t serial,uint64_t run,uint64_t submit,uint64_t model,uint64_t observed)
{
    if (!serial) return {};
    auto& slot=records[serial%capacity];
    if (slot.busy.test_and_set(std::memory_order_acquire)) return {};
    const auto r=slot.value;
    slot.busy.clear(std::memory_order_release);
    if (r.key.serial!=serial || r.key.run!=run || r.key.submit!=submit ||
        r.key.model!=model || r.post>observed) return {};
    return r;
}
} // namespace gt6_post208
