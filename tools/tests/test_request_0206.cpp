#include "gt6_request_0206.h"
#include <cstring>
#include <initializer_list>

using namespace gt6_request206;

struct ppu_context {
    uint64_t gpr[32]{};
    uint32_t cr = 0;
    uint32_t xer = 0;
    uint64_t lr = 0;
    unsigned flushes = 0;
};

static void func_00C2E610(ppu_context* ctx)
{
    ++ctx->flushes;
    Flush trace(ctx->lr);
    trace.observe(ctx, 0);
}

#define DRAIN_TRAMPOLINE(ctx) ((void)(ctx))
static unsigned lifted_flush_count(ppu_context* ctx, uint64_t bytes)
{
    ctx->gpr[29] = bytes;
#include "threshold206.inc"
    return ctx->flushes;
}
#undef DRAIN_TRAMPOLINE

static uint64_t events(Phase phase)
{
    return totals[phase].count.load(std::memory_order_relaxed);
}

#define CHECK(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s\n", #condition); return 1; } } while (0)

int main(int argc, char** argv)
{
    CHECK(argc == 2);
    const bool on = std::strcmp(argv[1], "on") == 0;
    CHECK(enabled() == on);

    for (const uint32_t xer : {0u, 0x80000000u}) {
        ppu_context ctx;
        ctx.xer = xer;
        ctx.cr = 0x89abcde0u;
        CHECK(lifted_flush_count(&ctx, 0x3ffff) == 0);
        CHECK(lifted_flush_count(&ctx, 0x40000) == 0);
        CHECK(lifted_flush_count(&ctx, 0x40001) == 1);
        CHECK(lifted_flush_count(&ctx, 0x100040000ull) == 1);
        CHECK(lifted_flush_count(&ctx, 0x80000000u) == 2);
        CHECK(ctx.lr == 0x00C2F800 && (ctx.cr & ~0xFu) == 0x89abcde0u);
    }

    Model model;
    model.before_counter();
    model.after_counter();
    model.submit();

    Queue model_publish(0x008EB19C);
    model_publish.commit(7);
    model_publish.ready_begin();
    model_publish.ready_return();
    Queue aggregate_publish(0x00C2B498);
    aggregate_publish.commit(3);
    aggregate_publish.ready_skip();
    Queue unrelated(0x00907B0C);
    unrelated.commit(99);
    unrelated.ready_begin();
    unrelated.ready_return();

    ppu_context first;
    ppu_context second;
    create_pending(&first, 0x8000);
    Flush explicit_flush(0x008E46BC);
    explicit_flush.observe(&first, 0x8000);
    explicit_flush.post();

    // Failed correlation on different producer context, missing creation, and changed EA.
    create_pending(&first, 0x9000);
    Flush unknown_flush(0x00C2E718);
    unknown_flush.observe(&second, 0x9000);
    unknown_flush.fallback();
    explicit_flush.observe(&first, 0x9000);
    create_pending(&first, 0xA000);
    explicit_flush.observe(&first, 0xA010);

    if (!on) {
        for (const Totals& item : totals) {
            CHECK(item.count.load(std::memory_order_relaxed) == 0);
            CHECK(item.ticks.load(std::memory_order_relaxed) == 0);
            CHECK(item.retries.load(std::memory_order_relaxed) == 0);
        }
        CHECK(pending.ea == 0);
        return 0;
    }

    CHECK(events(model_prepare) == 1 && events(model_counter_call) == 1 && events(model_submit) == 1);
    CHECK(events(model_queue) == 1 && events(aggregate_queue) == 1);
    CHECK(events(model_cas) == 1 && events(aggregate_cas) == 1);
    CHECK(totals[model_cas].retries.load(std::memory_order_relaxed) == 7);
    CHECK(totals[aggregate_cas].retries.load(std::memory_order_relaxed) == 3);
    CHECK(events(model_ready) == 1 && events(aggregate_ready_skip) == 1);
    CHECK(events(aggregate_ready) == 0 && events(model_ready_skip) == 0);
    CHECK(events(pending_created) == 3 && events(pending_age) == 1);
    CHECK(events(flush_size_gt) == 4 && events(flush_empty) == 4);
    CHECK(events(flush_explicit) == 1 && events(flush_unknown) == 1);
    CHECK(events(flush_post) == 1 && events(flush_fallback) == 1 && events(unknown) == 3);
    CHECK(pending.ea == 0);
    return 0;
}
