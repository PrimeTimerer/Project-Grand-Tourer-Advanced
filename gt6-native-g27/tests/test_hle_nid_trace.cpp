/* Restore the small trace smoke test referenced by the source Makefile.
 * Only exercises local formatting/filtering; no PS3 runtime required. */
#include <cassert>
#include <cstdint>
#include <cstdlib>

struct ppu_context {
    uint64_t gpr[32]{};
    uint64_t thread_id = 7;
    uint32_t lr = 0x10203040u;
};

extern "C" int ps3_hle_has(uint32_t nid)
{
    return nid == 0xD0E766FEu;
}

#include "../integration/gt6_usb_hle_trace.h"

int main()
{
    assert(setenv("GT6_USB_HLE_TRACE", "1", 1) == 0);
    ppu_context guest;
    guest.gpr[3] = 0x12345678u;
    for (unsigned n = 0; n < 5000; ++n)
        gt6_usb_hle_trace(0xD0E766FEu, &guest);
    gt6_usb_hle_trace(0xFFFFFFFFu, &guest);
    gt6_usb_hle_trace(0xD0E766FEu, nullptr);
    return 0;
}
