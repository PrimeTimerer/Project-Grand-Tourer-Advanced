/* SPDX-License-Identifier: MIT
 * Context-aware firmware NID mapping, exact PPC GPR ABI, compile gate.
 * No native GT6, PPU execution, SDL, USB or motor backend is linked.
 */
#include "../integration/gt6_hle_registration.h"
#include "../integration/gt6_native_runtime.h"
#include "ppu_context.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t nid;
    void (*fn)(ppu_context *);
    const char *name;
} Registered;
static Registered registered[16];
static unsigned nregistered;
static unsigned called;
static unsigned pumped;
static Gt6HleUsbOp called_op;
static uint64_t called_args[8];
static int32_t fake_dispatch_result = (int32_t)0x80110006u;

void ps3_hle_register_ctx(uint32_t nid, const char *name,
                          void (*function)(ppu_context *))
{
    assert(nregistered < sizeof registered/sizeof registered[0]);
    registered[nregistered].nid = nid;
    registered[nregistered].name = name;
    registered[nregistered].fn = function;
    ++nregistered;
}

int32_t gt6_native_g27_hle_dispatch(Gt6HleUsbOp op, const uint64_t args[8])
{
    ++called;
    called_op = op;
    memcpy(called_args, args, sizeof called_args);
    return fake_dispatch_result; /* specific error; no fake CELL_OK */
}

unsigned gt6_native_g27_hle_pump_ppu_callbacks(unsigned max_jobs)
{
    assert(max_jobs == 2);
    ++pumped;
    return 0;
}

int main(void)
{
    gt6_hle_register_handlers();
#if !defined(GT6_NATIVE_G27_HLE_ABI_COMPLETE)
    assert(nregistered == 0 && called == 0);
    assert(pumped == 0);
    puts("GT6 PS3 HLE registration: INERT without COMPLETE gate PASS");
#else
    static const struct { uint32_t nid; Gt6HleUsbOp op; } expected[] = {
        {0xD0E766FEu, GT6_HLE_USB_INIT},
        {0x35F22AC3u, GT6_HLE_USB_END},
        {0x7FE92C54u, GT6_HLE_USB_LDD_ADD},
        {0xBD554BCBu, GT6_HLE_USB_LDD_ADD2},
        {0x90460081u, GT6_HLE_USB_LDD_REMOVE},
        {0x2FB08E1Eu, GT6_HLE_USB_SCAN_STATIC_DESCRIPTOR},
        {0x254289ACu, GT6_HLE_USB_OPEN},
        {0x9763E962u, GT6_HLE_USB_CLOSE},
        {0x0F411262u, GT6_HLE_USB_INTERRUPT},
        {0x97CF128Eu, GT6_HLE_USB_CONTROL},
        {0xAC77EB78u, GT6_HLE_USB_BULK},
        {0x5DE3AF36u, GT6_HLE_USB_GET_PRIVATE_DATA},
        {0x63BFDB97u, GT6_HLE_USB_SET_PRIVATE_DATA},
        {0xBDBD2428u, GT6_HLE_USB_GET_DEVICE_SPEED},
        {0xDB819E03u, GT6_HLE_USB_GET_DEVICE_LOCATION},
        {0x5C832BD7u, GT6_HLE_USB_SET_THREAD_PRIORITY2},
    };
    assert(nregistered == sizeof expected/sizeof expected[0]);
    for (unsigned n = 0; n < nregistered; ++n) {
        assert(registered[n].nid == expected[n].nid);
        assert(registered[n].name && registered[n].fn);
        ppu_context ctx = {0};
        for (unsigned i = 0; i < 8; ++i) ctx.gpr[i+3] =
            UINT64_C(0x1234000000000000) + 0x100*n + i;
        ctx.gpr[2] = 0xCAFE;
        const unsigned before=called;
        registered[n].fn(&ctx);
        assert(called == before+1 && called_op == expected[n].op);
        assert(ctx.gpr[3] == 0x80110006u);
        assert(ctx.gpr[2] == 0xCAFE); /* TOC unchanged */
        for (unsigned i=0;i<8;++i)
            assert(called_args[i] == UINT64_C(0x1234000000000000) + 0x100*n + i);
    }
    assert(pumped == 0); /* no PPU callbacks if firmware returns an error */
    fake_dispatch_result = 0;
    const unsigned chosen[] = { 2, 3, 4 }; /* extra LDD add, add2, remove */
    for (unsigned k = 0; k < sizeof chosen / sizeof chosen[0]; ++k) {
        ppu_context ctx = {0};
        const unsigned before = pumped;
        registered[chosen[k]].fn(&ctx);
        assert(ctx.gpr[3] == 0 && pumped == before);
    }
    ppu_context ctx = {0};
    registered[6].fn(&ctx); /* OpenPipe is not a callback-safe-point source */
    assert(pumped == 0); /* USB callback worker is independent of HLE stack */
    puts("GT6 PS3 HLE registration: 16 real NIDs/GPR argument layouts PASS");
#endif
    return 0;
}
