#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace gt6_request206 {

enum Phase {
    model_prepare, model_counter_call, model_submit, pending_created, pending_age,
    flush_size_gt, flush_explicit, flush_unknown, flush_empty, flush_fallback, flush_post,
    model_queue, aggregate_queue, model_cas, aggregate_cas,
    model_ready, aggregate_ready, model_ready_skip, aggregate_ready_skip,
    counter_disabled, counter_applied, counter_original, unknown, phase_count
};

struct Totals {
    std::atomic<uint64_t> count{0};
    std::atomic<uint64_t> ticks{0};
    std::atomic<uint64_t> retries{0};
};

inline Totals totals[phase_count]{};
inline uint64_t frequency = 0;

inline void dump()
{
    constexpr const char* names[phase_count] = {
        "model_prepare", "model_counter_call", "model_submit", "pending_created", "pending_age",
        "flush_size_gt", "flush_explicit", "flush_unknown", "flush_empty", "flush_fallback", "flush_post",
        "model_queue", "aggregate_queue", "model_cas", "aggregate_cas",
        "model_ready", "aggregate_ready", "model_ready_skip", "aggregate_ready_skip",
        "counter_disabled", "counter_applied", "counter_original", "unknown"
    };
    for (unsigned i = 0; i < phase_count; ++i) {
        const Totals& item = totals[i];
        std::fprintf(stderr, "[req206] phase=%s count=%llu ticks=%llu retries=%llu qpc_hz=%llu\n",
                     names[i], static_cast<unsigned long long>(item.count.load(std::memory_order_relaxed)),
                     static_cast<unsigned long long>(item.ticks.load(std::memory_order_relaxed)),
                     static_cast<unsigned long long>(item.retries.load(std::memory_order_relaxed)),
                     static_cast<unsigned long long>(frequency));
    }
}

inline bool enabled()
{
    static const bool active = [] {
        char mode[2]{};
        if (GetEnvironmentVariableA("GT6_REQ_TRACE_0206", mode, 2) != 1 || mode[0] != '1')
            return false;
        LARGE_INTEGER value{};
        if (!QueryPerformanceFrequency(&value) || value.QuadPart <= 0)
            return false;
        frequency = static_cast<uint64_t>(value.QuadPart);
        return std::atexit(dump) == 0;
    }();
    return active;
}

inline uint64_t stamp()
{
    LARGE_INTEGER value{};
    return QueryPerformanceCounter(&value) && value.QuadPart > 0
        ? static_cast<uint64_t>(value.QuadPart) : 0;
}

inline void count(Phase phase)
{
    totals[phase].count.fetch_add(1, std::memory_order_relaxed);
}

inline uint64_t interval(Phase phase, uint64_t start, uint64_t retries = 0)
{
    const uint64_t end = stamp();
    if (start == 0 || end < start) {
        count(unknown);
    } else {
        totals[phase].ticks.fetch_add(end - start, std::memory_order_relaxed);
    }
    count(phase);
    if (retries != 0)
        totals[phase].retries.fetch_add(retries, std::memory_order_relaxed);
    return end;
}

struct Model {
    bool active = enabled();
    uint64_t start = active ? stamp() : 0;

    void before_counter()
    {
        if (active)
            start = interval(model_prepare, start);
    }

    void after_counter()
    {
        if (active)
            interval(model_counter_call, start);
    }

    void submit() const
    {
        if (active)
            count(model_submit);
    }
};

// The producer pointer is an identity cookie only. No memory is borrowed.
void begin_packet(const void*,uint32_t,uint32_t);
void link_packet(const void*,uint32_t,uint32_t,uint32_t);
void send_packet(const void*,uint32_t,uint32_t,uint64_t);

struct Pending {
    const void* producer = nullptr;
    uint32_t ea = 0;
    uint64_t created = 0;
};

inline thread_local Pending pending;

inline void create_pending(const void* producer, uint32_t ea)
{
    if (!enabled())
        return;
    if (pending.ea != 0 || ea == 0)
        count(unknown);
    if (ea != 0)
        count(pending_created);
    pending = {producer, ea, ea != 0 ? stamp() : 0};
}

struct Flush {
    bool active = enabled();
    uint32_t matched = 0;

    explicit Flush(uint64_t lr)
    {
        if (active)
            count(lr == 0x00C2F800 ? flush_size_gt :
                  lr == 0x008E46BC ? flush_explicit : flush_unknown);
    }

    void observe(const void* producer, uint32_t ea)
    {
        if (!active)
            return;
        if (ea == 0)
            count(flush_empty);
        else if (pending.producer == producer && pending.ea == ea) {
            matched = ea;
            interval(pending_age, pending.created);
        }
        else
            count(unknown);
        pending = {};
    }

    void post() const
    {
        if (active)
            count(flush_post);
    }

    void fallback() const
    {
        if (active)
            count(flush_fallback);
    }
};

struct Queue {
    bool model;
    bool active;
    uint64_t start;

    explicit Queue(uint64_t lr)
        : model(lr == 0x008EB19C), active((model || lr == 0x00C2B498) && enabled()),
          start(active ? stamp() : 0)
    {
        if (active)
            count(model ? model_queue : aggregate_queue);
    }

    void commit(uint64_t retries)
    {
        if (active)
            start = interval(model ? model_cas : aggregate_cas, start, retries);
    }

    void ready_begin()
    {
        if (active)
            start = stamp();
    }

    void ready_return() const
    {
        if (active)
            interval(model ? model_ready : aggregate_ready, start);
    }

    void ready_skip() const
    {
        if (active)
            count(model ? model_ready_skip : aggregate_ready_skip);
    }
};

}
