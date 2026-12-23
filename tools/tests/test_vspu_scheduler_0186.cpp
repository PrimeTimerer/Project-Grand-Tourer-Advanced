/* Compile the same fixture once as C11 (/TC) for an independent SPU lane
 * oracle, and once as C++ for the standalone host test. No game imports. */
#include "gt6_vspu_executor.h"
#ifndef __cplusplus
#include "ps3recomp/runtime/spu/spu_helpers.h"
void gt6_oracle86(const gt6_v86_mesh* in, gt6_v86_vec* out)
{
    for (uint32_t i=0; i<in->count; ++i) {
        const uint32_t* q=in->weights[i].lane;
        for (uint32_t j=0; j<4; ++j) {
            const uint32_t a=in->basis[0].lane[j], b=in->basis[1].lane[j];
            const uint32_t c=in->basis[2].lane[j], d=in->basis[3].lane[j];
            uint32_t l,h;
            if (in->op==GT6_V86_AFFINE) {
                l=spu__fma_lane(a,q[0],b,0,0);
                h=spu__fma_lane(c,q[1],l,0,0);
                out[i].lane[j]=spu__fma_lane(d,q[2],h,0,0);
            } else if (in->op==GT6_V86_TRI) {
                l=spu__fm_lane(a,q[0]);
                h=spu__fma_lane(b,q[1],l,0,0);
                out[i].lane[j]=spu__fma_lane(c,q[2],h,0,0);
            } else {
                l=spu__fma_lane(spu__fa_lane(b,a^0x80000000u),q[0],a,0,0);
                h=spu__fma_lane(spu__fa_lane(c,d^0x80000000u),q[0],d,0,0);
                out[i].lane[j]=spu__fma_lane(spu__fa_lane(h,l^0x80000000u),q[1],l,0,0);
            }
        }
    }
}
#else
#include "gt6_vehicle_hub.h"
#include "ps3recomp/libs/video/rsx_0186_prep.h"
#include <chrono>
#include <cstdlib>
#include <immintrin.h>
extern "C" void gt6_oracle86(const gt6_v86_mesh*, gt6_v86_vec*);
#include "gt6_vehicle_trace.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>

namespace {

#define CHECK_HUB_TRACE86(expression) do { if (!(expression)) { \
    std::fprintf(stderr, "hub/trace line %d: %s\n", __LINE__, #expression); \
    return false; } } while (false)

bool hub_snapshots86()
{
    gt6_vh_snapshot snapshot{};
    snapshot.vehicle = {1, 1, 0};
    snapshot.render_sample = 1;
    snapshot.versions[0] = 1;
    snapshot.versions[1] = 1;
    const unsigned char input[] = {1, 2, 3};
    const unsigned char output[] = {4, 5, 6};
    gt6_vh_span spans[] = {{input, 1}, {input + 1, 2}};
    gt6_vh_request request{snapshot.vehicle, 1, 1, 1, 0, 0, 0, 1, spans, 2};
    gt6_vh_handle builder{}, other{}, sibling{};
    gt6_vh_view view{}, held{};

    CHECK_HUB_TRACE86(gt6_vehicle_hub_begin_scene(1));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_set_snapshot(&snapshot));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_FALLBACK);
    gt6_vehicle_hub_configure(1);
    request.owner_verified = 0;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_FALLBACK);
    request.owner_verified = 1;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_BUILD);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &other, &view) == GT6_VH_PENDING);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_publish(builder, output, sizeof output));
    CHECK_HUB_TRACE86(!gt6_vehicle_hub_publish(builder, output, sizeof output));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &other, &held) == GT6_VH_READY);
    CHECK_HUB_TRACE86(held.size == sizeof output && std::memcmp(held.bytes, output, sizeof output) == 0);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_validate(held.lease, &request));

    gt6_vh_span resegmented[] = {{input, 2}, {input + 2, 1}};
    request.spans = resegmented;
    CHECK_HUB_TRACE86(!gt6_vehicle_hub_validate(held.lease, &request));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_BUILD);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_cancel(builder));
    gt6_vh_span reversed[] = {{input + 1, 2}, {input, 1}};
    request.spans = reversed;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_BUILD);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_cancel(builder));
    request.spans = spans;

    request.domain_mask = 2;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &sibling, &view) == GT6_VH_BUILD);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_publish(sibling, output, sizeof output));
    request.domain_mask = 3;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_BUILD);
    snapshot.render_sample = 2;
    snapshot.versions[0] = 2;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_set_snapshot(&snapshot));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_note_gpu(builder, 0, 1));
    CHECK_HUB_TRACE86(!gt6_vehicle_hub_publish(builder, output, sizeof output));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_note_gpu(held.lease, 1, 1));
    CHECK_HUB_TRACE86(!gt6_vehicle_hub_validate(held.lease, &request));
    CHECK_HUB_TRACE86(std::memcmp(held.bytes, output, sizeof output) == 0);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_release(held.lease));
    CHECK_HUB_TRACE86(!gt6_vehicle_hub_release(held.lease));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_FALLBACK);
    request.render_sample = 2;
    request.domain_mask = 2;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_READY);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_release(view.lease));
    request.domain_mask = 1;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_BUILD);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_cancel(builder));

    snapshot.render_sample = 3;
    snapshot.versions[0] = 0;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_set_snapshot(&snapshot));
    request.render_sample = 3;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_FALLBACK);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_remove_vehicle(snapshot.vehicle));
    CHECK_HUB_TRACE86(!gt6_vehicle_hub_set_snapshot(&snapshot));
    ++snapshot.vehicle.spawn_generation;
    snapshot.render_sample = 1;
    snapshot.versions[0] = 1;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_set_snapshot(&snapshot));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_FALLBACK);
    gt6_vehicle_hub_complete_gpu(0, 1);
    gt6_vehicle_hub_complete_gpu(1, 1);
    return true;
}

bool hub_fences86()
{
    CHECK_HUB_TRACE86(gt6_vehicle_hub_begin_scene(2));
    gt6_vh_snapshot snapshot{};
    snapshot.vehicle = {2, 1, 0};
    snapshot.render_sample = 1;
    snapshot.versions[0] = 1;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_set_snapshot(&snapshot));
    uint32_t input = 0;
    const gt6_vh_span span{&input, sizeof input};
    gt6_vh_request request{snapshot.vehicle, 1, 1, 1, 0, 0, 0, 1, &span, 1};
    gt6_vh_handle builder{};
    gt6_vh_view view{};

    for (; input < GT6_VH_ENTRY_CAPACITY; ++input) {
        CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_BUILD);
        CHECK_HUB_TRACE86(gt6_vehicle_hub_note_gpu(builder, 0, 2));
        CHECK_HUB_TRACE86(gt6_vehicle_hub_note_gpu(builder, 1, 3));
        CHECK_HUB_TRACE86(gt6_vehicle_hub_cancel(builder));
    }
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_FALLBACK);
    gt6_vehicle_hub_complete_gpu(0, 2);
    gt6_vehicle_hub_complete_gpu(1, 2);
    gt6_vehicle_hub_complete_gpu(1, UINT64_MAX);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_FALLBACK);
    gt6_vehicle_hub_complete_gpu(1, 3);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_request(&request, &builder, &view) == GT6_VH_BUILD);
    CHECK_HUB_TRACE86(gt6_vehicle_hub_cancel(builder));
    return true;
}

bool hub_concurrency86()
{
    CHECK_HUB_TRACE86(gt6_vehicle_hub_begin_scene(3));
    gt6_vh_snapshot snapshot{};
    snapshot.vehicle = {3, 1, 0};
    snapshot.render_sample = 1;
    snapshot.versions[0] = 1;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_set_snapshot(&snapshot));
    const uint32_t input = 33;
    const gt6_vh_span span{&input, sizeof input};
    const gt6_vh_request request{snapshot.vehicle, 1, 1, 1, 0, 0, 0, 1, &span, 1};
    constexpr unsigned thread_count = 8;
    constexpr unsigned repetitions = 512;
    std::thread workers[thread_count];
    std::atomic<unsigned> arrivals{0}, writers{0}, readers{0}, failures{0};
    std::atomic<bool> start{false}, publication_done{false};
    for (std::thread& worker : workers) {
        worker = std::thread([&] {
            while (!start.load(std::memory_order_acquire))
                std::this_thread::yield();
            gt6_vh_handle builder{};
            gt6_vh_view view{};
            const auto status = gt6_vehicle_hub_request(&request, &builder, &view);
            if (status == GT6_VH_BUILD)
                ++writers;
            else if (status != GT6_VH_PENDING)
                ++failures;
            ++arrivals;
            while (arrivals.load() != thread_count)
                std::this_thread::yield();
            if (status == GT6_VH_BUILD) {
                if (!gt6_vehicle_hub_publish(builder, &input, sizeof input))
                    ++failures;
                publication_done.store(true, std::memory_order_release);
            }
            if (writers == 0) {
                ++failures;
                return;
            }
            while (!publication_done.load(std::memory_order_acquire))
                std::this_thread::yield();
            for (unsigned i = 0; i < repetitions; ++i) {
                gt6_vh_handle unexpected{};
                const gt6_vh_status seen = gt6_vehicle_hub_request(&request, &unexpected, &view);
                if (seen == GT6_VH_READY) {
                    if (view.size == sizeof input && std::memcmp(view.bytes, &input, sizeof input) == 0)
                        ++readers;
                    else
                        ++failures;
                    if (!gt6_vehicle_hub_release(view.lease) || gt6_vehicle_hub_release(view.lease))
                        ++failures;
                } else {
                    ++failures;
                    if (seen == GT6_VH_BUILD)
                        gt6_vehicle_hub_cancel(unexpected);
                }
            }
        });
    }
    start.store(true, std::memory_order_release);
    for (std::thread& worker : workers)
        worker.join();
    CHECK_HUB_TRACE86(writers == 1 && readers == thread_count * repetitions && failures == 0);
    return true;
}

bool hub_eviction86()
{
    CHECK_HUB_TRACE86(gt6_vehicle_hub_begin_scene(4));
    gt6_vh_snapshot snapshot{};
    snapshot.vehicle = {4, 1, 3};
    snapshot.render_sample = 1;
    snapshot.versions[0] = 1;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_set_snapshot(&snapshot));
    uint32_t value = 0;
    gt6_vh_span span{&value, sizeof(value)};
    gt6_vh_request req{snapshot.vehicle, 1, 1, 1, 1, 1, 0, 1, &span, 1};
    gt6_vh_handle h{};
    gt6_vh_view v{};
    const auto request = [&] { return gt6_vehicle_hub_request(&req, &h, &v); };
    for (; value < GT6_VH_ENTRY_CAPACITY; ++value) {
        CHECK_HUB_TRACE86(request() == GT6_VH_BUILD);
        CHECK_HUB_TRACE86(gt6_vehicle_hub_publish(h, &value, sizeof(value)));
    }
    value=0;
    CHECK_HUB_TRACE86(request()==GT6_VH_READY && gt6_vehicle_hub_release(v.lease));
    value=100;
    CHECK_HUB_TRACE86(request()==GT6_VH_BUILD && gt6_vehicle_hub_publish(h, &value, sizeof(value)));
    value=1;
    CHECK_HUB_TRACE86(request()==GT6_VH_BUILD && gt6_vehicle_hub_cancel(h));
    value=0;
    CHECK_HUB_TRACE86(request()==GT6_VH_READY);
    ++snapshot.render_sample;
    snapshot.interpolation_bits=0x3f000000u;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_set_snapshot(&snapshot));
    ++req.render_sample;
    CHECK_HUB_TRACE86(!gt6_vehicle_hub_validate(v.lease,&req));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_release(v.lease));
    CHECK_HUB_TRACE86(request()==GT6_VH_BUILD && gt6_vehicle_hub_publish(h,&value,sizeof(value)));
    CHECK_HUB_TRACE86(request()==GT6_VH_READY);
    gt6_vehicle_hub_configure(0);
    CHECK_HUB_TRACE86(!gt6_vehicle_hub_validate(v.lease,&req));
    CHECK_HUB_TRACE86(!gt6_vehicle_hub_note_gpu(v.lease,0,UINT64_MAX));
    CHECK_HUB_TRACE86(gt6_vehicle_hub_release(v.lease));
    gt6_vehicle_hub_configure(1);
    CHECK_HUB_TRACE86(request()==GT6_VH_FALLBACK);
    ++snapshot.render_sample;
    CHECK_HUB_TRACE86(gt6_vehicle_hub_set_snapshot(&snapshot));
    ++req.render_sample;
    CHECK_HUB_TRACE86(request()==GT6_VH_BUILD && gt6_vehicle_hub_cancel(h));
    gt6_vehicle_hub_configure(0);
    return true;
}

using TraceRing86 = std::unique_ptr<Gt6VehicleTrace86, decltype(&gt6_trace86_destroy)>;

bool trace_spsc86()
{
    CHECK_HUB_TRACE86(!gt6_trace86_create(0, 4, 4));
    TraceRing86 tiny(gt6_trace86_create(1, 1, 4), gt6_trace86_destroy);
    CHECK_HUB_TRACE86(tiny);
    TraceEvent86 event{};
    uint32_t payload = 122;
    CHECK_HUB_TRACE86(gt6_trace86_push(tiny.get(), &event, &payload, sizeof payload));
    CHECK_HUB_TRACE86(!gt6_trace86_push(tiny.get(), &event, &payload, sizeof payload));
    CHECK_HUB_TRACE86(gt6_trace86_lost(tiny.get()) == 1);
    payload = 0;
    uint32_t need = 0;
    CHECK_HUB_TRACE86(gt6_trace86_pop(tiny.get(), &event, &payload, 1, &need) == -1 && need == 4);
    CHECK_HUB_TRACE86(gt6_trace86_pop(tiny.get(), &event, &payload, sizeof payload, &need) == 1);
    CHECK_HUB_TRACE86(payload == 122 && event.payload_ref == 1);

    constexpr uint32_t events = 4096;
    TraceRing86 ring(gt6_trace86_create(1, 64, 4), gt6_trace86_destroy);
    CHECK_HUB_TRACE86(ring);
    std::atomic<uint32_t> consumed{0};
    std::atomic<bool> finished{false}, failed{false}, stop{false};
    std::thread producer([&] {
        for (uint32_t i = 0; i < events; ++i) {
            while (i - consumed.load(std::memory_order_acquire) >= 32 && !stop)
                std::this_thread::yield();
            if (stop)
                break;
            TraceEvent86 work{};
            work.job_seq = static_cast<uint64_t>(i) + 1;
            const uint32_t proof = i ^ 0xa5a5a5a5u;
            if (!gt6_trace86_push(ring.get(), &work, &proof, sizeof proof)) {
                failed = true;
                break;
            }
        }
        finished.store(true, std::memory_order_release);
    });
    for (uint32_t i = 0; i < events;) {
        const bool done = finished.load(std::memory_order_acquire);
        const int popped = gt6_trace86_pop(ring.get(), &event, &payload, sizeof payload, &need);
        if (popped == 0) {
            if (done)
                break;
            std::this_thread::yield();
            continue;
        }
        if (popped != 1) {
            failed = true;
            stop = true;
            break;
        }
        if (need != 4 || event.job_seq != static_cast<uint64_t>(i) + 1 ||
            event.payload_ref != event.job_seq || payload != (i ^ 0xa5a5a5a5u))
            failed = true;
        consumed.store(++i, std::memory_order_release);
    }
    producer.join();
    CHECK_HUB_TRACE86(!failed && consumed == events && gt6_trace86_lost(ring.get()) == 0);
    return true;
}

bool trace_export86(const char* path)
{
    if (!path)
        return true;
    TraceRing86 ring(gt6_trace86_create(1, 32, 4), gt6_trace86_destroy);
    CHECK_HUB_TRACE86(ring);
    const auto push = [&](uint64_t qpc, uint16_t stage, uint64_t job, unsigned char proof = 0) {
        TraceEvent86 event{};
        event.qpc = qpc;
        event.stage = stage;
        event.job_seq = job;
        event.scene_epoch = 1;
        event.render_seq = 1;
        if (stage == GT6_TRACE86_KERNEL_BEGIN || stage == GT6_TRACE86_KERNEL_END)
            event.kernel = 7;
        if (stage == GT6_TRACE86_WORK_NEED) {
            event.kernel = 7;
            event.content_gen = 1;
            event.flags = GT6_TRACE86_FROZEN_EXACT;
            event.work_units = 8;
        }
        if (stage == GT6_TRACE86_HALT_SATISFIED) {
            event.flags = GT6_TRACE86_PROVEN;
            event.producer_seq = 11;
        }
        return gt6_trace86_push(ring.get(), &event, proof ? &proof : nullptr, proof ? 1u : 0u);
    };
    CHECK_HUB_TRACE86(push(100, GT6_TRACE86_FRAME_OPEN, 0));
    CHECK_HUB_TRACE86(push(101, GT6_TRACE86_WORK_NEED, 1, 'A'));
    CHECK_HUB_TRACE86(push(102, GT6_TRACE86_WORK_NEED, 2, 'A'));
    CHECK_HUB_TRACE86(push(103, GT6_TRACE86_RESULT_READY, 1));
    CHECK_HUB_TRACE86(push(104, GT6_TRACE86_WORK_NEED, 3, 'B'));
    CHECK_HUB_TRACE86(push(105, GT6_TRACE86_RESULT_READY, 3));
    CHECK_HUB_TRACE86(push(106, GT6_TRACE86_WORK_NEED, 4, 'A'));
    CHECK_HUB_TRACE86(push(107, GT6_TRACE86_RESULT_EXPIRE, 1));
    CHECK_HUB_TRACE86(push(108, GT6_TRACE86_WORK_NEED, 5, 'A'));
    CHECK_HUB_TRACE86(push(109, GT6_TRACE86_RESULT_READY, 5));
    CHECK_HUB_TRACE86(push(110, GT6_TRACE86_HALT_BEGIN, 9));
    CHECK_HUB_TRACE86(push(112, GT6_TRACE86_HALT_SATISFIED, 9));
    CHECK_HUB_TRACE86(push(113, GT6_TRACE86_FIFO_RESUME, 9));
    CHECK_HUB_TRACE86(push(114, GT6_TRACE86_RESULT_EXPIRE, 3));
    CHECK_HUB_TRACE86(push(115, GT6_TRACE86_RESULT_EXPIRE, 5));
    CHECK_HUB_TRACE86(push(116, GT6_TRACE86_KERNEL_BEGIN, 4));
    CHECK_HUB_TRACE86(push(118, GT6_TRACE86_KERNEL_END, 4));
    CHECK_HUB_TRACE86(push(119, GT6_TRACE86_PRESENT, 19));

    FILE* file = nullptr;
#ifdef _MSC_VER
    CHECK_HUB_TRACE86(fopen_s(&file, path, "wbx") == 0);
#else
    file = std::fopen(path, "wbx");
#endif
    CHECK_HUB_TRACE86(file);
    const bool exported = gt6_trace86_export_begin(file, 1000) &&
                          gt6_trace86_export_ring(file, 1, ring.get()) &&
                          gt6_trace86_export_end(file);
    const int closed = std::fclose(file);
    CHECK_HUB_TRACE86(exported && closed == 0);
    return true;
}

#undef CHECK_HUB_TRACE86

} // namespace

int test_hub_trace86(const char* export_path)
{
    return hub_snapshots86() && hub_fences86() && hub_concurrency86() && hub_eviction86() &&
           trace_spsc86() && trace_export86(export_path) ? 0 : 1;
}

namespace {
#define ENSURE(c) do { if (!(c)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c); std::abort(); } } while(false)
template<typename Predicate> void eventually(Predicate ok) {
    const auto stop=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while (!ok()) {
        ENSURE(std::chrono::steady_clock::now()<stop);
        std::this_thread::yield();
    }
}
const char* switches(void* context,const char* name) {
    if (!std::strcmp(name,"GT6_VH_WORKERS")) return static_cast<const char*>(context);
    return !std::strcmp(name,"GT6_VH_SCHED") || !std::strcmp(name,"GT6_VH_TRACE") ? "2" : "1";
}
void test_options() {
    gt6_v86_config config{};
    const gt6_v86_config zero{};
    gt6_v86_options(&config,nullptr,nullptr,4);
    ENSURE(!std::memcmp(&config,&zero,sizeof(zero)) && !gt6_v86_create(&config,1));
    char fixed[]="4", invalid[]="40", automatic[]="auto";
    gt6_v86_options(&config,switches,fixed,0);
    ENSURE(config.workers==4 && config.trace==2 && config.hub && config.verify && config.reuse);
    ENSURE(config.vspu && config.sched==2 && config.rsx_prep && config.ahead && config.ib &&
           config.compute && config.async_queue && config.gpu_verify);
    gt6_v86_options(&config,switches,invalid,4);
    ENSURE(!config.workers && !config.sched && !config.vspu && !config.rsx_prep && !config.ahead);
    gt6_v86_options(&config,switches,automatic,0);
    ENSURE(!config.workers);
    gt6_v86_options(&config,switches,automatic,2);
    ENSURE(config.workers<=2);
    std::printf("OPTIONS=13 DEFAULTS_OFF=1 PHYSICAL_CAP=%u AUTO_MAX2=%u\n",gt6_v86_core_cap(),config.workers);
}
void test_dag() {
    gt6_w86_plan plan{};
    gt6_w86_node nodes[4]={{0,10,500},{1,25,500},{1,10,500},{6,5,100}};
    ENSURE(gt6_w86_build(&plan,1,nodes,4,GT6_W86_DEADLINE,8));
    ENSURE(plan.ready==1 && plan.urgent==15 && plan.latest[0]==60 && plan.latest[3]==95);
    ENSURE(!gt6_w86_claim(&plan,2,0,0) && !gt6_w86_claim(&plan,1,3,0));
    ENSURE(gt6_w86_claim(&plan,1,0,1) && gt6_w86_finish(&plan,1,0,1)==1);
    ENSURE(!gt6_w86_finish(&plan,1,0,1) && plan.ready==6);
    ENSURE(gt6_w86_next(&plan,1,12)==1);
    ENSURE(gt6_w86_claim(&plan,1,2,12) && gt6_w86_claim(&plan,1,1,12));
    ENSURE(gt6_w86_finish(&plan,1,2,1) && !plan.ready);
    ENSURE(gt6_w86_finish(&plan,1,1,1) && plan.ready==8);
    ENSURE(!gt6_w86_claim(&plan,1,3,96) && plan.failed==8);
    nodes[0].parents=8;
    ENSURE(!gt6_w86_build(&plan,2,nodes,4,0,0) && plan.generation==1);
    nodes[0].parents=16;
    ENSURE(!gt6_w86_build(&plan,2,nodes,4,0,0));
    nodes[0].parents=0;
    ENSURE(gt6_w86_build(&plan,2,nodes,4,0,0) && gt6_w86_claim(&plan,2,0,0));
    ENSURE(gt6_w86_cancel(&plan,2,1) && plan.failed==15 && plan.running==1);
    ENSURE(gt6_w86_finish(&plan,2,0,1)==-1 && !plan.done && !plan.running && !plan.ready);
    ENSURE(gt6_w86_build(&plan,3,nodes,4,2,0) && gt6_w86_next(&plan,3,61)<0 && plan.failed==15);
    gt6_w86_node parallel[3]={{0,140,500},{0,80,120},{0,10,900}};
    for (uint32_t mode=0;mode<=2;++mode) {
        ENSURE(gt6_w86_build(&plan,4,parallel,3,mode,0));
        ENSURE(gt6_w86_next(&plan,4,0)==(mode==2?1:0));
        ENSURE(gt6_w86_urgent(&plan,4,4));
        ENSURE(gt6_w86_next(&plan,4,0)==(mode==2?2:0));
    }
    gt6_w86_node chain[32]{};
    for (uint32_t i=0;i<32;++i) chain[i]={i==31?0u:1u<<(i+1u),1,100};
    ENSURE(gt6_w86_build(&plan,5,chain,32,2,1) && plan.urgent==UINT32_MAX);
    for (int j=31;j>=0;--j) {
        ENSURE(gt6_w86_next(&plan,5,1)==j);
        ENSURE(gt6_w86_claim(&plan,5,uint32_t(j),1));
        ENSURE(gt6_w86_finish(&plan,5,uint32_t(j),1)==1);
    }
    ENSURE(plan.done==UINT32_MAX && !plan.ready);
    gt6_w86_wait wait{5,5,100,120,150,2,0x10,0x11,1};
    uint64_t a=0,b=0;
    ENSURE(gt6_w86_split_wait(&wait,&a,&b) && a==20 && b==30);
    wait.written_word=0x10;
    ENSURE(!gt6_w86_split_wait(&wait,&a,&b));
    wait.kind=1;wait.published=80;
    ENSURE(gt6_w86_split_wait(&wait,&a,&b) && !a && b==50);
    wait.write_generation=6;ENSURE(!gt6_w86_split_wait(&wait,&a,&b));
    wait.write_generation=5;wait.verified_writer=0;ENSURE(!gt6_w86_split_wait(&wait,&a,&b));
    std::puts("DAG=PASS CHAIN=32 DIAMOND=1 CYCLE_REJECTED=1 WAIT_SPLIT=PASS");
}
uint32_t seed=0x18286u;
uint32_t value86() {
    seed^=seed<<13; seed^=seed>>17; seed^=seed<<5;
    if (!(seed&31)) return seed&0x80000000u;
    return (seed&0x807fffffu) | ((116u+((seed>>23)%23u))<<23);
}
void test_kernel() {
    gt6_v86_mesh m{};
    gt6_v86_vec expected[GT6_V86_VERTICES],actual[GT6_V86_VERTICES];
    const gt6_v86_span source{&m,sizeof(m)};
    m.fp_mode=GT6_V86_RZFZ;
    unsigned total=0;
    const unsigned saved=_mm_getcsr();
    for (m.op=1;m.op<=3;++m.op) for (uint32_t n=1;n<=GT6_V86_VERTICES;++n) {
        m.count=n;
        for (auto& row:m.basis) for (auto& lane:row.lane) lane=value86();
        for (auto& row:m.weights) for (auto& lane:row.lane) lane=value86();
        gt6_oracle86(&m,expected);
        const unsigned control=0x1f80u | ((n&3u)<<13) | (n&0x3fu);
        _mm_setcsr(control);
        const uint32_t size=gt6_v86_mesh_kernel(source,nullptr,0,actual,sizeof(actual));
        ENSURE(_mm_getcsr()==control);
        ENSURE(size==n*sizeof(gt6_v86_vec));
        ENSURE(!std::memcmp(actual,expected,size));
        total+=n;
    }
    _mm_setcsr(saved);
    m.op=GT6_V86_QUAD;
    std::memset(actual,0xa5,sizeof(actual));
    std::memcpy(expected,actual,sizeof(actual));
    const uint32_t bad[]={1,0x7fc00001u,0x7f800000u,0x7f7fffffu,0x80000001u};
    for (uint32_t bits:bad) {
        m.weights[m.count-1].lane[0]=bits;
        ENSURE(!gt6_v86_mesh_kernel(source,nullptr,0,actual,sizeof(actual)));
        ENSURE(!std::memcmp(actual,expected,sizeof(actual)));
    }
    m.weights[m.count-1].lane[0]=0;
    ENSURE(!gt6_v86_mesh_kernel(source,nullptr,0,actual,sizeof(actual)-1));
    m.fp_mode=0;
    ENSURE(!gt6_v86_mesh_kernel(source,nullptr,0,actual,sizeof(actual)));
    ENSURE(!std::memcmp(actual,expected,sizeof(actual)));
    std::printf("MESH_BLOCKS=384 VECTORS=%u LANES=%u BIT_DIFFS=0 MXCSR=PASS\n",total,total*4u);
}
uint32_t sum_job(gt6_v86_span in,const gt6_v86_span* parents,uint32_t mask,
                 void* dst,uint32_t cap) {
    uint32_t value;
    if (in.bytes!=sizeof(value) || cap<sizeof(value)) return 0;
    std::memcpy(&value,in.data,sizeof(value));
    for (uint32_t i=0;i<GT6_V86_MAX_BATCH;++i) if (mask & (1u<<i)) {
        uint32_t component;
        if (parents[i].bytes!=sizeof(component)) return 0;
        std::memcpy(&component,parents[i].data,sizeof(component));
        value+=component;
    }
    std::memcpy(dst,&value,sizeof(value));
    return sizeof(value);
}
std::atomic<bool> entered{false},resume_job{false};
uint32_t gate_job(gt6_v86_span in,const gt6_v86_span* parents,uint32_t mask,
                  void* dst,uint32_t cap) {
    entered.store(true,std::memory_order_release);
    eventually([]{return resume_job.load(std::memory_order_acquire);});
    return sum_job(in,parents,mask,dst,cap);
}
uint32_t fail_job(gt6_v86_span,const gt6_v86_span*,uint32_t,void*,uint32_t) {
    return 0;
}
void check_pool(uint32_t workers) {
    gt6_v86_config config{};
    config.workers=workers;config.vspu=config.rsx_prep=1;
    config.sched=GT6_W86_DEADLINE;
    auto* p=gt6_v86_create(&config,77);
    ENSURE(p);
    uint32_t inputs[]={1,2,4,8};
    gt6_v86_task jobs[4]{};
    for (uint32_t i=0;i<4;++i) {
        jobs[i].kind=i%2+1;
        jobs[i].node={i==0?0u:i==3?6u:1u,1,UINT64_MAX};
        jobs[i].input={&inputs[i],sizeof(inputs[i])};
        jobs[i].compute=sum_job;
    }
    gt6_v86_ticket ticket{};
    if (workers==1) ENSURE(!gt6_v86_submit(p,77,jobs,4,0,&ticket));
    const unsigned n=workers>1?4u:2u;
    ENSURE(gt6_v86_submit(p,77,jobs,n,0,&ticket));
    ENSURE(gt6_v86_boost(p,ticket,1u<<(n-1)));
    for (uint32_t& x:inputs) x=1000;
    eventually([&]{return gt6_v86_status(p,ticket,n-1)!=0;});
    uint32_t out=0;
    ENSURE(gt6_v86_take(p,ticket,n-1,&out,sizeof(out))==sizeof(out));
    ENSURE(out==(n==4?16u:3u));
    ENSURE(!gt6_v86_take(p,ticket,n-1,&out,sizeof(out)));
    ENSURE(gt6_v86_retire(p,ticket) && !gt6_v86_retire(p,ticket));
    const gt6_v86_ticket old=ticket;
    jobs[0].compute=fail_job;
    ENSURE(gt6_v86_submit(p,77,jobs,2,0,&ticket));
    ENSURE(gt6_v86_status(p,old,0)==-1 && !gt6_v86_retire(p,old));
    eventually([&]{return gt6_v86_status(p,ticket,1)<0;});
    ENSURE(gt6_v86_retire(p,ticket));
    jobs[0].compute=gate_job;
    entered=false; resume_job=false;
    ENSURE(gt6_v86_submit(p,77,jobs,2,0,&ticket));
    eventually([]{return entered.load(std::memory_order_acquire);});
    out=777;
    ENSURE(!gt6_v86_take(p,ticket,0,&out,sizeof(out)) && out==777);
    ENSURE(gt6_v86_advance(p,78) && !gt6_v86_advance(p,78));
    ENSURE(gt6_v86_status(p,ticket,0)<0 && !gt6_v86_submit(p,77,jobs,1,0,&ticket));
    resume_job=true;
    gt6_v86_counters stats{};
    eventually([&]{return gt6_v86_stats(p,&stats) && !stats.running && !stats.pending;});
    ENSURE(stats.published==n && stats.missed==1 && stats.discarded==2);
    ENSURE(stats.executed_spu && stats.executed_rsx && stats.taken==1);
    gt6_v86_mesh mesh{};
    mesh.count=32;mesh.op=1;mesh.fp_mode=GT6_V86_RZFZ;
    for (auto& row:mesh.basis) for (auto& lane:row.lane) lane=value86();
    for (auto& row:mesh.weights) for (auto& lane:row.lane) lane=value86();
    gt6_v86_vec expect[32],actual[32];
    gt6_oracle86(&mesh,expect);
    gt6_v86_task vt{{0,1,UINT64_MAX},GT6_V86_SPU,{&mesh,sizeof(mesh)},gt6_v86_mesh_kernel};
    ENSURE(gt6_v86_submit(p,78,&vt,1,0,&ticket));
    mesh={};
    eventually([&]{return gt6_v86_status(p,ticket,0)!=0;});
    ENSURE(gt6_v86_take(p,ticket,0,actual,sizeof(actual))==sizeof(actual));
    ENSURE(!std::memcmp(expect,actual,sizeof(actual)) && gt6_v86_retire(p,ticket));

    rsx0186_callbacks cb{};
    ENSURE(gt6_v86_rsx_callbacks(p,&cb) && rsx0186_callbacks_valid(&cb));
    rsx0186_job job{};
    uint32_t raw[]={4,2,1,0,3};
    rsx0186_snapshot now{78,0,1,1,1,1,1,1,1,1,1,1,1,{RSX0186_FAN,5,1,0,5,raw}};
    rsx0186_result meta{};
    const uint32_t fan[]={5,3,2,5,2,1,5,1,4};
    uint32_t words[9]{};
    ENSURE(rsx0186_start(&cb,&job,&now,UINT64_MAX,1));
    eventually([&]{return cb.poll(cb.context,1)==1;});
    ENSURE(rsx0186_finish(&cb,&job,&now,words,9,&meta));
    ENSURE(meta.count==9 && meta.low==1 && meta.high==5 && !std::memcmp(fan,words,sizeof(words)));
    ENSURE(!rsx0186_start(&cb,&job,&now,UINT64_MAX,1)); // ABA
    for (uint64_t k=2;k<=5;++k) {
        now.lease=k;
        ENSURE(rsx0186_start(&cb,&job,&now,UINT64_MAX,1));
        eventually([&]{return cb.poll(cb.context,k)==1;});
        if (k==2) raw[0]++;
        if (k==3) now.packet_seq++;
        if (k==4) now.io_map_gen++;
        if (k==5) now.pass_open=0;
        ENSURE(!rsx0186_finish(&cb,&job,&now,words,9,&meta));
        ENSURE(!cb.poll(cb.context,k) && !std::memcmp(fan,words,sizeof(words)));
    }
    gt6_v86_destroy(p);
    std::printf("POOL=%u DAG_OUTPUT=PASS SPU_COMPARE=PASS RSX_BRIDGE=PASS CANCELLED=PASS\n",workers);
}
void test_busy() {
    gt6_v86_config cfg{};
    cfg.workers=1;cfg.vspu=1;
    gt6_v86_pool* p=gt6_v86_create(&cfg,1);
    ENSURE(p);
    uint32_t val=1;
    gt6_v86_task a{{0,1,UINT64_MAX},GT6_V86_SPU,{&val,4},gate_job};
    entered=false; resume_job=false;
    gt6_v86_ticket t[4]{};
    ENSURE(gt6_v86_submit(p,1,&a,1,0,&t[0]));
    eventually([]{return entered.load();});
    a.compute=sum_job;
    ENSURE(gt6_v86_submit(p,1,&a,1,0,&t[1]));
    ENSURE(gt6_v86_submit(p,1,&a,1,0,&t[2]));
    ENSURE(!gt6_v86_submit(p,1,&a,1,0,&t[3]));
    ENSURE(gt6_v86_retire(p,t[1]));
    ENSURE(gt6_v86_submit(p,1,&a,1,0,&t[3]));
    ENSURE(!gt6_v86_retire(p,t[1]));
    resume_job=true;
    gt6_v86_destroy(p);
}
} // namespace

int main(int argc,char** argv) {
    ENSURE(argc==1 || argc==2);
    test_options();
    test_dag();
    test_kernel();
    check_pool(1);
    check_pool(2);
    check_pool(4);
    test_busy();
    ENSURE(!test_hub_trace86(argc==2 ? argv[1] : nullptr));
    std::puts("HUB_READS=4096 WRITERS=1 SPSC=4096 GPU_LIFETIME=PASS QUEUE_FULL=PASS WAVE1=PASS");
    return 0;
}
#endif
