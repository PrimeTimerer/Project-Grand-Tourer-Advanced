#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdint.h>

struct spu_context {
    struct { uint32_t _u32[4]; } gpr[128];
    uint8_t* ls;
    int image_id;
};

#define SPU_LS_MASK 0x3ffffu
#define GT6_LOD_0190_SPU_ADAPTER
#include "gt6_lod_0190.h"

namespace {
constexpr uint32_t source = 0x3f800000u;
constexpr uint32_t address = 0x100u;
unsigned calls = 0;
spu_context ctx{};
uint8_t ls[0x200]{};

#define CHECK210(expression) do { if (!(expression)) { \
    std::fprintf(stderr, "LOD0210 line=%d failed: %s\n", __LINE__, #expression); \
    std::abort(); \
} } while (0)

int provider(const Gt6Lod0190Link* request, Gt6Lod0190View* view)
{
    ++calls;
    CHECK210(request->context == &ctx && request->image_id == 249);
    CHECK210(request->ls_address == address && request->source_s_bits == source);
    CHECK210(!std::memcmp(ls + address, request->link, 96));
    *view = {1, 1, 1, 1, 0, 0, 102, 2, 900, 900, 0.013f};
    return 1;
}

void expect_scalar(uint32_t bits)
{
    for (auto lane : ctx.gpr[16]._u32) CHECK210(lane == bits);
}

void reset_scalar()
{
    for (auto& lane : ctx.gpr[16]._u32) lane = source;
}
}

int main()
{
    const int mode = gt6_lod_0190_mode();
    ctx.image_id = 249;
    ctx.ls = ls;
    ctx.gpr[85]._u32[0] = address;
    ls[address] = 0xA5;
    ls[address + 95u] = 0x5A;
    ls[address + 0x3cu] = 0x3F;
    ls[address + 0x3du] = 0x80;
    reset_scalar();
    CHECK210(!gt6_lod_0190_graph210_enabled());
    gt6_lod_0190_set_provider(provider);
    gt6_lod_link190(&ctx);
    CHECK210(calls == 0);

    gt6_lod_0190_set_graph210(1);
    gt6_lod_link190(&ctx);
    const unsigned early = mode == GT6_LOD_0190_OFF;
    CHECK210(calls == early);
    expect_scalar(source);

    gt6_lod_0190_observe_scene_divisor(1, 1);
    gt6_lod_link190(&ctx);
    CHECK210(calls == early + 1u);
    const float reduced = 0.8f;
    uint32_t reduced_bits;
    std::memcpy(&reduced_bits, &reduced, sizeof reduced_bits);
    expect_scalar(mode == GT6_LOD_0190_APPLY ? reduced_bits : source);
    reset_scalar();

    ctx.gpr[16]._u32[3] ^= 1u;
    gt6_lod_link190(&ctx);
    CHECK210(ctx.gpr[16]._u32[3] == (source ^ 1u));
    reset_scalar();
    ctx.gpr[85]._u32[0] = address + 4u;
    gt6_lod_link190(&ctx);
    ctx.gpr[85]._u32[0] = SPU_LS_MASK & ~15u;
    gt6_lod_link190(&ctx);
    ctx.gpr[85]._u32[0] = address;
    ls[address + 0x3fu] ^= 1u;
    gt6_lod_link190(&ctx);
    ls[address + 0x3fu] ^= 1u;
    CHECK210(calls == early + 1u);
    expect_scalar(source);

    gt6_lod_0190_set_graph210(0);
    CHECK210(!gt6_lod_0190_graph210_enabled());
    gt6_lod_link190(&ctx);
    CHECK210(calls == early + 1u + (mode != GT6_LOD_0190_OFF));
    gt6_lod_0190_set_provider(nullptr);
    std::printf("LOD0210 MODE=%d EARLY=%u CALLS=%u GUARDS=4 DIFF=0\n", mode, early, calls);
    return 0;
}
