/* SPDX-License-Identifier: MIT
 * Optional read-only trace of ALL GT6 cellUsbd import NIDs, including those
 * missing from ps3recomp's HLE registration table. No guest/host mutations.
 * Must be included AFTER ppu_context is defined (ppu_hle.cpp).
 */
#ifndef GT6_USB_HLE_TRACE_H
#define GT6_USB_HLE_TRACE_H

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

extern "C" int ps3_hle_has(uint32_t nid);

static inline void gt6_usb_hle_trace(uint32_t nid, const ppu_context *ctx)
{
    static const int active = std::getenv("GT6_USB_HLE_TRACE") != nullptr;
    if (!active || !ctx) return;
    struct Entry { uint32_t nid; const char *name; };
    static const Entry entries[] = {
        {0xD0E766FEu, "Init"},
        {0x35F22AC3u, "End"},
        {0x7FE92C54u, "RegisterExtraLdd"},
        {0xBD554BCBu, "RegisterExtraLdd2"},
        {0x90460081u, "UnregisterExtraLdd"},
        {0x359BEFBAu, "RegisterLdd"},
        {0x254289ACu, "OpenPipe"},
        {0x9763E962u, "ClosePipe"},
        {0x97CF128Eu, "ControlTransfer"},
        {0x0F411262u, "InterruptTransfer"},
        {0xAC77EB78u, "BulkTransfer"},
        {0x2FB08E1Eu, "ScanStaticDescriptor"},
        {0xDB819E03u, "GetDeviceLocation"},
        {0x5DE3AF36u, "GetPrivateData"},
        {0x63BFDB97u, "SetPrivateData"},
        {0x5C832BD7u, "SetThreadPriority2"},
    };
    static std::atomic<uint32_t> counts[sizeof(entries) / sizeof(entries[0])];
    for (unsigned i = 0; i < sizeof(entries) / sizeof(entries[0]); ++i) {
        if (nid != entries[i].nid) continue;
        const uint32_t n = counts[i].fetch_add(1, std::memory_order_relaxed);
        if (n < 32 || (n % 4096u) == 0) {
            std::fprintf(stderr,
                "[gt6-usb/hle-nid] #%u %s nid=%08X resolved=%u "
                "tid=%llu lr=%08X r3..r8=%08X %08X %08X %08X %08X %08X\n",
                n + 1, entries[i].name, nid, (unsigned)ps3_hle_has(nid),
                (unsigned long long)ctx->thread_id, (unsigned)ctx->lr,
                (unsigned)ctx->gpr[3], (unsigned)ctx->gpr[4],
                (unsigned)ctx->gpr[5], (unsigned)ctx->gpr[6],
                (unsigned)ctx->gpr[7], (unsigned)ctx->gpr[8]);
        }
        return;
    }
}

#endif
