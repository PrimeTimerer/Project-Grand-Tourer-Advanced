#include "gt6_vehicle_trace.h"

#include <atomic>
#include <cinttypes>
#include <cstring>
#include <new>

struct alignas(64) TraceCursor86 {
    std::atomic<uint64_t> position{0};
};

struct Gt6VehicleTrace86 {
    TraceCursor86 write;
    TraceCursor86 read;
    alignas(64) std::atomic<uint64_t> lost{0};
    uint32_t capacity = 0;
    uint32_t stride = 0;
    TraceEvent86 *events = nullptr;
    uint32_t *sizes = nullptr;
    unsigned char *payloads = nullptr;
};

Gt6VehicleTrace86 *gt6_trace86_create(int enabled, uint32_t capacity,
                                      uint32_t payload_stride) {
    if (!enabled)
        return nullptr;
    if (!capacity)
        capacity = 4096;
    constexpr uint64_t budget = 256ull * 1024 * 1024;
    const uint64_t bytes_per_slot = sizeof(TraceEvent86) + sizeof(uint32_t) +
                                    static_cast<uint64_t>(payload_stride);
    if (capacity > budget / bytes_per_slot)
        return nullptr;
    auto *ring = new (std::nothrow) Gt6VehicleTrace86;
    if (!ring)
        return nullptr;
    ring->capacity = capacity;
    ring->stride = payload_stride;
    ring->events = new (std::nothrow) TraceEvent86[capacity];
    ring->sizes = new (std::nothrow) uint32_t[capacity];
    if (payload_stride)
        ring->payloads =
            new (std::nothrow) unsigned char[static_cast<size_t>(capacity) * payload_stride];
    if (!ring->events || !ring->sizes || (payload_stride && !ring->payloads)) {
        gt6_trace86_destroy(ring);
        return nullptr;
    }
    return ring;
}

void gt6_trace86_destroy(Gt6VehicleTrace86 *ring) {
    if (!ring)
        return;
    delete[] ring->payloads;
    delete[] ring->sizes;
    delete[] ring->events;
    delete ring;
}

int gt6_trace86_push(Gt6VehicleTrace86 *ring, const TraceEvent86 *event,
                     const void *payload, uint32_t payload_size) {
    if (!ring)
        return 0;
    const uint64_t tail = ring->write.position.load(std::memory_order_relaxed);
    const uint64_t head = ring->read.position.load(std::memory_order_acquire);
    if (!event || (payload_size && !payload) || payload_size > ring->stride ||
        tail - head >= ring->capacity || tail == UINT64_MAX) {
        ring->lost.fetch_add(1, std::memory_order_relaxed);
        return 0;
    }
    const auto slot = static_cast<uint32_t>(tail % ring->capacity);
    ring->events[slot] = *event;
    ring->events[slot].payload_ref = payload_size ? tail + 1 : 0;
    ring->sizes[slot] = payload_size;
    if (payload_size)
        std::memcpy(ring->payloads + static_cast<size_t>(slot) * ring->stride,
                    payload, payload_size);
    ring->write.position.store(tail + 1, std::memory_order_release);
    return 1;
}

int gt6_trace86_pop(Gt6VehicleTrace86 *ring, TraceEvent86 *event,
                    void *payload, uint32_t capacity, uint32_t *payload_size) {
    if (!ring)
        return 0;
    const uint64_t head = ring->read.position.load(std::memory_order_relaxed);
    if (head == ring->write.position.load(std::memory_order_acquire))
        return 0;
    const auto slot = static_cast<uint32_t>(head % ring->capacity);
    const uint32_t size = ring->sizes[slot];
    if (payload_size)
        *payload_size = size;
    if (!event || size > capacity || (size && !payload))
        return -1;
    *event = ring->events[slot];
    if (size)
        std::memcpy(payload, ring->payloads + static_cast<size_t>(slot) * ring->stride,
                    size);
    ring->read.position.store(head + 1, std::memory_order_release);
    return 1;
}

uint64_t gt6_trace86_lost(const Gt6VehicleTrace86 *ring) {
    return ring ? ring->lost.load(std::memory_order_relaxed) : 0;
}

int gt6_trace86_export_begin(FILE *file, uint64_t qpc_hz) {
    return file && qpc_hz && fprintf(file, "GT6TRACE86,1,%" PRIu64 "\n", qpc_hz) >= 0;
}

int gt6_trace86_export_ring(FILE *file, uint32_t producer_id,
                            Gt6VehicleTrace86 *ring) {
    if (!file || !ring)
        return 0;
    uint64_t head = ring->read.position.load(std::memory_order_relaxed);
    const uint64_t tail = ring->write.position.load(std::memory_order_acquire);
    for (; head < tail; ++head) {
        const auto slot = static_cast<uint32_t>(head % ring->capacity);
        const auto &event = ring->events[slot];
        if (fprintf(file, "E,%" PRIu32 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
                    ",%" PRIu64 ",%" PRIu64 ",%" PRIu32 ",%" PRIu32 ",%" PRIu32
                    ",%" PRIu32 ",%" PRIu32 ",%" PRIu32 ",%u,%u,%u,%u,",
                    producer_id, head + 1, event.qpc, event.job_seq, event.subject_id,
                    event.payload_ref, event.render_seq, event.scene_epoch,
                    event.producer_seq, event.work_units, event.bytes, event.content_gen,
                    static_cast<unsigned>(event.stage), static_cast<unsigned>(event.kernel),
                    static_cast<unsigned>(event.flags), static_cast<unsigned>(event.lane)) < 0)
            return 0;
        const uint32_t size = ring->sizes[slot];
        if (size) {
            constexpr char hex[] = "0123456789abcdef";
            char encoded[512];
            const auto *payload = ring->payloads + static_cast<size_t>(slot) * ring->stride;
            for (uint32_t offset = 0; offset < size;) {
                const uint32_t remaining = size - offset;
                const uint32_t count = remaining < 256 ? remaining : 256;
                for (uint32_t index = 0; index < count; ++index) {
                    const unsigned byte = payload[offset + index];
                    encoded[index * 2] = hex[byte >> 4];
                    encoded[index * 2 + 1] = hex[byte & 15u];
                }
                const size_t encoded_size = static_cast<size_t>(count) * 2;
                if (fwrite(encoded, 1, encoded_size, file) != encoded_size)
                    return 0;
                offset += count;
            }
        }
        if (fputc('\n', file) == EOF)
            return 0;
        ring->read.position.store(head + 1, std::memory_order_release);
    }
    return fprintf(file, "L,%" PRIu32 ",%" PRIu64 ",%" PRIu64 "\n",
                   producer_id, head, gt6_trace86_lost(ring)) >= 0;
}

int gt6_trace86_export_end(FILE *file) {
    return file && fputs("END\n", file) >= 0 && fflush(file) == 0;
}
