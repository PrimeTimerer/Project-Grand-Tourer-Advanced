#include "gt6_vehicle_hub.h"

#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <new>

namespace {

enum class State { Free, Building, Ready, Retired };
enum class HandleKind { Free, Writer, Reader };

struct Vehicle {
    bool active;
    bool snapshot_usable;
    gt6_vh_snapshot snapshot;
    uint64_t version_high_water[GT6_VH_DOMAIN_COUNT];
};

struct Entry {
    State state;
    uint64_t last_use;
    uint32_t pins;
    gt6_vh_vehicle vehicle;
    uint32_t domain_mask;
    uint64_t versions[GT6_VH_DOMAIN_COUNT];
    uint32_t kernel_revision;
    uint32_t output_kind;
    uint32_t output_layout;
    uint32_t fp_mode;
    uint32_t span_count;
    uint32_t span_sizes[GT6_VH_MAX_SPANS];
    uint64_t fences[GT6_VH_GPU_QUEUES];
    uint32_t result_size;
    unsigned char proof[GT6_VH_MAX_PROOF_BYTES];
};

struct Result {
    alignas(std::max_align_t) unsigned char bytes[GT6_VH_MAX_RESULT_BYTES];
};

struct Handle {
    HandleKind kind;
    uint64_t generation;
    uint32_t entry;
};

std::mutex hub_mutex;
bool enabled;
uint64_t scene;
uint64_t gpu_completed[GT6_VH_GPU_QUEUES];
Vehicle vehicles[GT6_VH_VEHICLE_CAPACITY];
Entry entries[GT6_VH_ENTRY_CAPACITY];
std::unique_ptr<Result[]> results;
Handle handles[GT6_VH_HANDLE_CAPACITY];
uint64_t access_order;

constexpr uint32_t domain_bits = (uint32_t{1} << GT6_VH_DOMAIN_COUNT) - 1;

bool same_vehicle(gt6_vh_vehicle a, gt6_vh_vehicle b)
{
    return a.scene_epoch == b.scene_epoch && a.spawn_generation == b.spawn_generation &&
           a.entry_slot == b.entry_slot;
}

bool current_scene(gt6_vh_vehicle vehicle)
{
    return scene != 0 && vehicle.scene_epoch == scene &&
           vehicle.entry_slot < GT6_VH_VEHICLE_CAPACITY && vehicle.spawn_generation != 0;
}

bool recyclable(const Entry& entry)
{
    if (entry.pins != 0)
        return false;
    for (uint32_t queue = 0; queue < GT6_VH_GPU_QUEUES; ++queue) {
        if (entry.fences[queue] > gpu_completed[queue])
            return false;
    }
    return true;
}

void reclaim(Entry& entry)
{
    if (entry.state == State::Retired && recyclable(entry))
        entry.state = State::Free;
}

void retire(Entry& entry)
{
    if (entry.state == State::Building || entry.state == State::Ready) {
        entry.state = State::Retired;
        reclaim(entry);
    }
}

void retire_vehicle(gt6_vh_vehicle vehicle, uint32_t changed_domains)
{
    for (Entry& entry : entries) {
        if ((entry.domain_mask & changed_domains) != 0 && same_vehicle(entry.vehicle, vehicle))
            retire(entry);
    }
}

void reset_vehicles()
{
    for (Vehicle& vehicle : vehicles)
        vehicle = {};
    for (Entry& entry : entries)
        retire(entry);
}

bool proof_valid(const gt6_vh_request& request)
{
    if (request.owner_verified != 1 || request.kernel_revision == 0 ||
        request.domain_mask == 0 || (request.domain_mask & ~domain_bits) != 0 ||
        !request.spans || request.span_count == 0 || request.span_count > GT6_VH_MAX_SPANS)
        return false;

    uint32_t remaining = GT6_VH_MAX_PROOF_BYTES;
    for (uint32_t i = 0; i < request.span_count; ++i) {
        const gt6_vh_span& span = request.spans[i];
        if (span.size > remaining || (span.size != 0 && !span.bytes))
            return false;
        remaining -= span.size;
    }
    return remaining != GT6_VH_MAX_PROOF_BYTES;
}

bool dependencies_known(const gt6_vh_request& request, const gt6_vh_snapshot& snapshot)
{
    for (uint32_t i = 0; i < GT6_VH_DOMAIN_COUNT; ++i) {
        if ((request.domain_mask & (uint32_t{1} << i)) && snapshot.versions[i] == 0)
            return false;
    }
    return true;
}

const gt6_vh_snapshot* current_snapshot(const gt6_vh_request& request)
{
    if (!enabled || !current_scene(request.vehicle) || !proof_valid(request))
        return nullptr;
    const Vehicle& vehicle = vehicles[request.vehicle.entry_slot];
    if (!vehicle.active || !vehicle.snapshot_usable ||
        !same_vehicle(request.vehicle, vehicle.snapshot.vehicle) ||
        request.render_sample != vehicle.snapshot.render_sample ||
        !dependencies_known(request, vehicle.snapshot))
        return nullptr;
    return &vehicle.snapshot;
}

bool matches(const Entry& entry, const gt6_vh_request& request, const gt6_vh_snapshot& snapshot)
{
    if (!same_vehicle(entry.vehicle, request.vehicle) || entry.domain_mask != request.domain_mask ||
        entry.kernel_revision != request.kernel_revision || entry.output_kind != request.output_kind ||
        entry.output_layout != request.output_layout || entry.fp_mode != request.fp_mode ||
        entry.span_count != request.span_count)
        return false;

    for (uint32_t i = 0; i < GT6_VH_DOMAIN_COUNT; ++i) {
        if ((request.domain_mask & (uint32_t{1} << i)) && entry.versions[i] != snapshot.versions[i])
            return false;
    }

    uint32_t offset = 0;
    for (uint32_t i = 0; i < request.span_count; ++i) {
        const gt6_vh_span& span = request.spans[i];
        if (entry.span_sizes[i] != span.size ||
            (span.size != 0 && std::memcmp(entry.proof + offset, span.bytes, span.size) != 0))
            return false;
        offset += span.size;
    }
    return true;
}

uint32_t free_handle()
{
    for (uint32_t i = 0; i < GT6_VH_HANDLE_CAPACITY; ++i) {
        if (handles[i].kind == HandleKind::Free &&
            handles[i].generation != (std::numeric_limits<uint64_t>::max)())
            return i;
    }
    return GT6_VH_HANDLE_CAPACITY;
}

gt6_vh_handle issue(uint32_t index, uint32_t entry, HandleKind kind)
{
    Handle& handle = handles[index];
    ++handle.generation;
    handle.entry = entry;
    handle.kind = kind;
    ++entries[entry].pins;
    return {handle.generation, index};
}

Handle* resolve(gt6_vh_handle token)
{
    if (token.index >= GT6_VH_HANDLE_CAPACITY)
        return nullptr;
    Handle& handle = handles[token.index];
    return handle.kind != HandleKind::Free && handle.generation == token.generation ? &handle : nullptr;
}

void finish(Handle& handle)
{
    Entry& entry = entries[handle.entry];
    handle.kind = HandleKind::Free;
    --entry.pins;
    reclaim(entry);
}

void init_entry(Entry& entry, const gt6_vh_request& request, const gt6_vh_snapshot& snapshot)
{
    entry.state = State::Building;
    entry.vehicle = request.vehicle;
    entry.domain_mask = request.domain_mask;
    entry.kernel_revision = request.kernel_revision;
    entry.output_kind = request.output_kind;
    entry.output_layout = request.output_layout;
    entry.fp_mode = request.fp_mode;
    entry.span_count = request.span_count;
    entry.result_size = 0;
    std::memcpy(entry.versions, snapshot.versions, sizeof entry.versions);
    std::memset(entry.fences, 0, sizeof entry.fences);

    uint32_t offset = 0;
    for (uint32_t i = 0; i < request.span_count; ++i) {
        const gt6_vh_span& span = request.spans[i];
        entry.span_sizes[i] = span.size;
        if (span.size != 0)
            std::memcpy(entry.proof + offset, span.bytes, span.size);
        offset += span.size;
    }
}

} // namespace

void gt6_vehicle_hub_configure(uint32_t on)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    if (on == 1 && !results)
        results.reset(new (std::nothrow) Result[GT6_VH_ENTRY_CAPACITY]);
    if (enabled && on != 1) {
        for (Vehicle& vehicle : vehicles)
            vehicle.snapshot_usable = false;
        for (Entry& entry : entries)
            retire(entry);
    }
    enabled = on == 1 && results != nullptr;
}

int gt6_vehicle_hub_begin_scene(uint64_t epoch)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    if (epoch <= scene)
        return 0;
    reset_vehicles();
    scene = epoch;
    return 1;
}

int gt6_vehicle_hub_set_snapshot(const gt6_vh_snapshot* snapshot)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    if (!snapshot || snapshot->render_sample == 0 || !current_scene(snapshot->vehicle))
        return 0;

    Vehicle& vehicle = vehicles[snapshot->vehicle.entry_slot];
    const uint64_t generation = snapshot->vehicle.spawn_generation;
    const uint64_t previous = vehicle.snapshot.vehicle.spawn_generation;
    if (generation < previous || (generation == previous && !vehicle.active))
        return 0;

    if (generation > previous) {
        if (vehicle.active)
            retire_vehicle(vehicle.snapshot.vehicle, domain_bits);
        vehicle = {};
    } else {
        if (snapshot->render_sample <= vehicle.snapshot.render_sample ||
            snapshot->simulation_tick < vehicle.snapshot.simulation_tick)
            return 0;

        /* An interpolated transform can change between physics ticks even
         * when the underlying pose versions are unchanged. Static material
         * entries remain valid unless their own proof or domain changes. */
        uint32_t changed = 0;
        if (snapshot->interpolation_bits != vehicle.snapshot.interpolation_bits)
            changed = GT6_VH_DOMAIN_ROOT | GT6_VH_DOMAIN_DEFORM | GT6_VH_DOMAIN_POSE |
                      GT6_VH_DOMAIN_ATTACHMENT | GT6_VH_DOMAIN_WHEELS | GT6_VH_DOMAIN_VIEW;
        for (uint32_t i = 0; i < GT6_VH_DOMAIN_COUNT; ++i) {
            const uint64_t version = snapshot->versions[i];
            if (version != 0 && version < vehicle.version_high_water[i])
                return 0;
            if (version != vehicle.snapshot.versions[i])
                changed |= uint32_t{1} << i;
        }
        if (changed != 0)
            retire_vehicle(vehicle.snapshot.vehicle, changed);
    }

    vehicle.active = true;
    vehicle.snapshot_usable = true;
    vehicle.snapshot = *snapshot;
    for (uint32_t i = 0; i < GT6_VH_DOMAIN_COUNT; ++i) {
        if (snapshot->versions[i] > vehicle.version_high_water[i])
            vehicle.version_high_water[i] = snapshot->versions[i];
    }
    return 1;
}

int gt6_vehicle_hub_remove_vehicle(gt6_vh_vehicle vehicle)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    if (!current_scene(vehicle))
        return 0;
    Vehicle& slot = vehicles[vehicle.entry_slot];
    if (!slot.active || !same_vehicle(slot.snapshot.vehicle, vehicle))
        return 0;
    retire_vehicle(vehicle, domain_bits);
    slot.active = false;
    slot.snapshot_usable = false;
    return 1;
}

gt6_vh_status gt6_vehicle_hub_request(const gt6_vh_request* request,
                                     gt6_vh_handle* out_builder, gt6_vh_view* out_view)
{
    if (out_builder)
        *out_builder = {};
    if (out_view)
        *out_view = {};
    if (!request || !out_builder || !out_view)
        return GT6_VH_FALLBACK;

    const std::lock_guard<std::mutex> lock(hub_mutex);
    const gt6_vh_snapshot* snapshot = current_snapshot(*request);
    if (!snapshot)
        return GT6_VH_FALLBACK;

    uint32_t free_entry = GT6_VH_ENTRY_CAPACITY;
    uint32_t victim = GT6_VH_ENTRY_CAPACITY;
    for (uint32_t index = 0; index < GT6_VH_ENTRY_CAPACITY; ++index) {
        Entry& entry = entries[index];
        if (entry.state == State::Free && free_entry == GT6_VH_ENTRY_CAPACITY)
            free_entry = index;
        if (entry.state != State::Building && entry.state != State::Ready)
            continue;
        if (!matches(entry, *request, *snapshot)) {
            if (entry.state == State::Ready && recyclable(entry) &&
                (victim == GT6_VH_ENTRY_CAPACITY || entry.last_use < entries[victim].last_use))
                victim = index;
            continue;
        }
        if (entry.state == State::Building)
            return GT6_VH_PENDING;
        const uint32_t handle = free_handle();
        if (handle == GT6_VH_HANDLE_CAPACITY)
            return GT6_VH_FALLBACK;
        entry.last_use = ++access_order;
        *out_view = {issue(handle, index, HandleKind::Reader), results[index].bytes, entry.result_size};
        return GT6_VH_READY;
    }

    const uint32_t index = free_entry != GT6_VH_ENTRY_CAPACITY ? free_entry : victim;
    const uint32_t handle = free_handle();
    if (index == GT6_VH_ENTRY_CAPACITY || handle == GT6_VH_HANDLE_CAPACITY)
        return GT6_VH_FALLBACK;
    if (entries[index].state == State::Ready)
        retire(entries[index]);
    init_entry(entries[index], *request, *snapshot);
    *out_builder = issue(handle, index, HandleKind::Writer);
    entries[index].last_use = ++access_order;
    return GT6_VH_BUILD;
}

int gt6_vehicle_hub_validate(gt6_vh_handle lease, const gt6_vh_request* current)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    const Handle* handle = resolve(lease);
    if (!handle || handle->kind != HandleKind::Reader || !current)
        return 0;
    const Entry& entry = entries[handle->entry];
    if (entry.state != State::Ready)
        return 0;
    const gt6_vh_snapshot* snapshot = current_snapshot(*current);
    return snapshot && matches(entry, *current, *snapshot) ? 1 : 0;
}

int gt6_vehicle_hub_publish(gt6_vh_handle builder, const void* bytes, uint32_t size)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    Handle* handle = resolve(builder);
    if (!handle || handle->kind != HandleKind::Writer)
        return 0;

    Entry& entry = entries[handle->entry];
    const bool accepted = entry.state == State::Building && bytes && size != 0 &&
                          size <= GT6_VH_MAX_RESULT_BYTES;
    if (accepted) {
        std::memcpy(results[handle->entry].bytes, bytes, size);
        entry.result_size = size;
        entry.state = State::Ready;
    } else {
        retire(entry);
    }
    finish(*handle);
    return accepted ? 1 : 0;
}

int gt6_vehicle_hub_cancel(gt6_vh_handle builder)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    Handle* handle = resolve(builder);
    if (!handle || handle->kind != HandleKind::Writer)
        return 0;
    retire(entries[handle->entry]);
    finish(*handle);
    return 1;
}

int gt6_vehicle_hub_note_gpu(gt6_vh_handle token, uint32_t queue, uint64_t fence)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    Handle* handle = resolve(token);
    if (!handle || queue >= GT6_VH_GPU_QUEUES || fence == 0 || fence == UINT64_MAX)
        return 0;
    uint64_t& last = entries[handle->entry].fences[queue];
    if (fence > last)
        last = fence;
    return 1;
}

int gt6_vehicle_hub_release(gt6_vh_handle lease)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    Handle* handle = resolve(lease);
    if (!handle || handle->kind != HandleKind::Reader)
        return 0;
    finish(*handle);
    return 1;
}

void gt6_vehicle_hub_complete_gpu(uint32_t queue, uint64_t fence)
{
    const std::lock_guard<std::mutex> lock(hub_mutex);
    if (queue >= GT6_VH_GPU_QUEUES || fence == UINT64_MAX || fence <= gpu_completed[queue])
        return;
    gpu_completed[queue] = fence;
    for (Entry& entry : entries)
        reclaim(entry);
}

namespace {
struct alignas(64) PureBlock {
    std::mutex lock;
    uint64_t key, frame;
    uint32_t pc, bytes, produced;
    unsigned char proof[GT6_VH_MAX_PROOF_BYTES], result[2049];
};
PureBlock blocks[GT6_VH_ENTRY_CAPACITY];
}
int gt6_vehicle_hub_block(uint32_t pc,const void* input,uint32_t size,uint64_t frame,
                          uint64_t* token,void* out,uint32_t* capacity) {
    if (token) *token=0;
    if (!token || !input || !size || size>GT6_VH_MAX_PROOF_BYTES ||
        (pc!=0x11b30 && pc!=0x14480 && pc!=0xc250)) return -1;
    const auto* bytes=static_cast<const unsigned char*>(input);
    /* Direct mapping is only a filter. Compare the entire frozen block,
     * including FP and all data controlling the decode, before any use. */
    uint32_t h=pc ^ size*0x9e3779b1u;
    for (uint32_t i=0;i<size;i+=16u) h=(h^bytes[i])*16777619u;
    const uint32_t slot=(h^(h>>16))%GT6_VH_ENTRY_CAPACITY;
    auto& b=blocks[slot];
    std::unique_lock<std::mutex> hold(b.lock,std::try_to_lock);
    if (!hold) return -1;
    if (b.key && b.pc==pc && b.bytes==size && frame>=b.frame && frame-b.frame<=2 &&
        !std::memcmp(input,b.proof,size)) {
        *token=b.key;
        if (!out || !capacity || !b.produced || *capacity<b.produced) return 1;
        *capacity=b.produced;
        std::memcpy(out,b.result,b.produced);
        return 2;
    }
    if (b.key>UINT64_MAX-64u) return -1;
    b.key=b.key ? b.key+64u : 64u+slot;
    b.pc=pc; b.bytes=size; b.frame=frame; b.produced=0;
    std::memcpy(b.proof,input,size);
    *token=b.key;
    return 0;
}
int gt6_vehicle_hub_complete_block(uint64_t token,const void* result,uint32_t size) {
    auto& b=blocks[token%GT6_VH_ENTRY_CAPACITY];
    if (!token || !result || !size || size>sizeof(b.result)) return 0;
    std::unique_lock<std::mutex> hold(b.lock,std::try_to_lock);
    if (!hold || b.key!=token) return 0;
    if (b.produced) return size==b.produced && !std::memcmp(result,b.result,size);
    std::memcpy(b.result,result,size);
    b.produced=size;
    return 1;
}
