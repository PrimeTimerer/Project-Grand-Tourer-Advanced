/* The C MFC fixture and the FIFO fixture have independent translation
 * units. Keep the synchronous publish and tag completion in the real MFC. */
#define PRODUCER_BRIDGE199 1
#include "test_put_bridge_0199.c"
#include "gt6_img224_scope_0200.h"

static void start224(spu_context* ctx)
{
    ctx->host_depth = 2;
    ctx->gpr[3] = spu_make_preferred_u32(0x800u);
    ctx->gpr[1] = spu_make_preferred_u32(0x3f200u);
    gt6_img224_begin200(ctx);
    ctx->gpr[1] = spu_make_preferred_u32(0x3f1a0u);
    ctx->gpr[2] = spu_make_preferred_u32(0x880u);
    gt6_img224_args200(ctx);
}

static int get224(spu_context* ctx, uint32_t index, int last, int lost)
{
    ctx->gpr[103] = spu_make_preferred_u32(index);
    ctx->gpr[108] = spu_make_preferred_u32(337);
    gt6_img224_request200(ctx, last ? 0x69c8u : 0x6488u);
    ctx->pc = 0x7624u;
    ctx->gpr[0] = spu_make_preferred_u32(0x45e0u);
    ctx->gpr[7] = spu_make_preferred_u32(MFC_GET_CMD);
    ctx->mfc_lsa = PUT_LSA199;
    ctx->mfc_eah = 0;
    ctx->mfc_eal = 0x10000u;
    ctx->mfc_size = 4;
    ctx->mfc_tag = PUT_TAG199;
    const uint32_t word = 0x12830000u + index;
    memcpy(vm_base + 0x10000u, &word, 4);
    gt6_img224_issue200(ctx);
    if (mfc_submit(&engine199, ctx, MFC_GET_CMD)) return 0;
    gt6_img224_sent200(ctx);
    ctx->pc = 0x7630u;
    const uint32_t mask = 1u << PUT_TAG199;
    const uint32_t status = mfc_read_tag_status(&engine199, mask);
    ctx->gpr[3] = spu_make_preferred_u32(lost ? 0u : status);
    gt6_img224_observed200(ctx);
    return status == mask && !memcmp(ctx->ls + PUT_LSA199, &word, 4) && callbacks199 == 0;
}

int send_scoped200(uint32_t ea, uint32_t word)
{
    spu_context* ctx = &producer199;
    const int scope = gcm_img224_enabled200;
    callbacks199 = 0;
    start224(ctx);
    if (!get224(ctx, 0, 0, 1) || gcm_live224.span.id) return 2;
    start224(ctx);
    ctx->irq_frame = ctx;
    gt6_img224_request200(ctx, 0x6488u);
    ctx->irq_frame = NULL;
    if (gcm_live224.span.id) return 3;
    start224(ctx);
    const uint64_t first = gcm_live224.span.id;
    ctx->spu_id++;
    gt6_img224_request200(ctx, 0x6488u);
    ctx->spu_id--;
    if (gcm_live224.span.id) return 4;
    start224(ctx);
    if (scope && (!first || gcm_live224.span.id == first)) return 5;
    for (unsigned i = 0; i < 338u; ++i)
        if (!get224(ctx, i, i == 337, 0)) return 6;
    ctx->pc = 0x7624u;
    ctx->gpr[7] = spu_make_preferred_u32(34);
    ctx->gpr[0] = spu_make_preferred_u32(0x6ea8u);
    ctx->mfc_eal = ea;
    gt6_img224_issue200(ctx);
    if (!!gcm_live224.armed != !!scope) return 7;
    const int result = send_put199(ea, word, 0x7624u, 34u);
    gt6_img224_sent200(ctx);
    if (gcm_live224.armed) return 8;
    gt6_img224_end200(ctx);
    return result || gcm_live224.span.id ? 9 : 0;
}
