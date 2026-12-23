/* Production owner matching joined to the native entry and real DMA GET. */
#include "gt6_owner_trace_0190.cpp"
#include "gt6_job_0189.h"
#define main lsa_other_owner205
#include "test_owner_0190.cpp"
#undef main

extern "C" void lsa_enter205(gt6_job189_enter_obs_fn callback, uint32_t spu, uint32_t image,
                             uint32_t overlay, uint32_t lsa, int interrupt);
extern "C" int lsa_dma_get205(spu_dma_get_hook_fn callback, uint32_t spu, uint32_t image,
                              uint32_t overlay, uint32_t ea, uint32_t lsa,
                              const uint8_t* payload, uint32_t size);

namespace {
constexpr uint32_t kSpu205 = 1u, kImage205 = 0x15b62b86u, kOverlay205 = 0u;
constexpr uint32_t kCollision205 = 0x12000u, kPacket205 = 0x51000u, kTransferLs205 = 0x2100u;
constexpr uint32_t kUnrelated205 = 0x52000u, kCollisionPart205 = 11u, kRealPart205 = 22u;
unsigned enters205, gets205;
uint32_t observed_ea205;
uint8_t payload205[64];

void observe_enter205(uint32_t spu, uint32_t image, uint32_t overlay, uint32_t pc, uint32_t ea)
{
    CHECK(spu == kSpu205 && image == kImage205 && overlay == kOverlay205 && pc == 0x4030u);
    ++enters205;
    observed_ea205 = ea;
    gt6_owner190_note_spu_job_begin(spu, image, overlay, pc, ea, 0, 1, 1, host_qpc_now());
}

void observe_get205(uint32_t spu, uint32_t image, uint32_t overlay, uint32_t pc,
                    uint32_t lsa, uint32_t ea, uint32_t size, const uint8_t* bytes)
{
    CHECK(spu == kSpu205 && image == kImage205 && overlay == kOverlay205 && pc == 0x4a54u);
    CHECK(lsa == kTransferLs205 && (ea == kPacket205 || ea == kUnrelated205));
    CHECK(size == sizeof payload205 && bytes && !std::memcmp(bytes, payload205, sizeof payload205));
    ++gets205;
    gt6_owner190_note_spu_get(spu, image, overlay, pc, lsa, ea, size, bytes);
}
} // namespace

int main()
{
    gt6_owner190_reset_for_test(nullptr, 1024, 64, 1);
    gt6_owner190_note_modelset_submit(kCollision205, kCollisionPart205, 0, 0x008eb400u,
                                     nullptr, 1, 1, host_qpc_now());
    gt6_owner190_note_modelset_submit(kPacket205, kRealPart205, 0, 0x008eb400u,
                                     nullptr, 1, 1, host_qpc_now());
    auto& job = g_spu_jobs[spu_slot_index(kSpu205)];
    gt6_owner191_job_scope(kSpu205, kImage205, kOverlay205, 249, 1);
    lsa_enter205(observe_enter205, kSpu205, kImage205, kOverlay205, kCollision205, 1);
    CHECK(!enters205 && !job.valid);
    lsa_enter205(observe_enter205, kSpu205, kImage205, kOverlay205, kCollision205, 0);
    CHECK(enters205 == 1 && job.valid && job.packet_ea == observed_ea205);
    const bool collision = job.matched_submit != 0;
    if (collision) CHECK(observed_ea205 == kCollision205 && job.snap.part_id == kCollisionPart205);
    else CHECK(!observed_ea205 && !job.snap.part_id);
    const uint64_t before = job.job_seq;

    for (unsigned i = 0; i < sizeof payload205; ++i) payload205[i] = static_cast<uint8_t>(i * 13u + 7u);
    CHECK(!lsa_dma_get205(observe_get205, kSpu205, kImage205, kOverlay205, kUnrelated205,
                         kTransferLs205, payload205, sizeof payload205));
    CHECK(gets205 == 1 && job.job_seq == before && (job.matched_submit != 0) == collision);
    CHECK(!lsa_dma_get205(observe_get205, kSpu205, kImage205, kOverlay205, kPacket205,
                         kTransferLs205, payload205, sizeof payload205));
    CHECK(gets205 == 2 && enters205 == 1 && job.valid && job.matched_submit && job.job_seq != before);
    CHECK(job.packet_ea == kPacket205 && job.snap.part_id == kRealPart205 && job.pc == 0x4a54u);
    gt6_owner191_job_scope(kSpu205, kImage205, kOverlay205, 249, 0);
    CHECK(!job.valid);
    std::printf("LSA_0205 FALSE_ENTRY_MATCH=%u OBSERVED_EA=%08x REAL_GET_MATCH=1 UNRELATED_GET=1 IRQ_SKIPPED=1\n",
                static_cast<unsigned>(collision), observed_ea205);
    return collision ? 3 : 0;
}
