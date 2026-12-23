#ifndef GT6_LOD_0190_H
#define GT6_LOD_0190_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum Gt6Lod0190Mode {
    GT6_LOD_0190_OFF,
    GT6_LOD_0190_APPLY,
    GT6_LOD_0190_SHADOW
};

/* All bounds apply to the complete vehicle and the same render view and sample.
 * unchanged_edges must include every shared boundary and its subdivision.
 * A producer can certify these flags only after validating ownership, camera
 * focus, current view, and the complete affected geometry. */
typedef struct Gt6Lod0190Proof {
    int ai_owner_verified;
    int live_unfocused_view_verified;
    int unchanged_edges;
    float distance_lower_bound_m;
    float diameter_upper_bound_px;
    float geometric_error_upper_bound_px;
} Gt6Lod0190Proof;

/* Orthogonal camera axes, positive depth in metres, no lens distortion.
 * The sphere contains both full and reduced geometry. error_m bounds the
 * object-space displacement of corresponding surface points after S*0.8.
 * Reject other projections or unaudited geometry at the provider. */
typedef struct Gt6Lod0190View {
    int ai_owner_verified;
    int live_unfocused_view_verified;
    int unchanged_edges;
    int perspective_verified;
    float x_m, y_m, depth_m, radius_m;
    float focal_x_px, focal_y_px, error_m;
} Gt6Lod0190View;

int gt6_lod_0190_project(const Gt6Lod0190View*, Gt6Lod0190Proof*);
struct spu_context;
typedef struct Gt6Lod0190Link {
    const struct spu_context* context;
    uint32_t image_id;
    uint32_t ls_address;
    uint32_t source_s_bits;
    uint8_t link[96];
} Gt6Lod0190Link;

/* Called synchronously on the owning SPU thread at 5BA0. Register a callback
 * with process lifetime. It must establish identity and full-quality input
 * for this invocation and current render sample. Context and LS addresses
 * are reused. A cached proof keyed by either address or J bytes is unsafe.
 * The request and proof pointers expire on return. Returning anything other
 * than 1 declines certification. NULL detaches the provider. */
typedef int (*Gt6Lod0190ProofProvider)(const Gt6Lod0190Link*, Gt6Lod0190View*);
void gt6_lod_0190_set_provider(Gt6Lod0190ProofProvider provider);
/* With LOD off, allow the provider to collect graph provenance at 5BA0. */
void gt6_lod_0190_set_graph210(int enabled);
int gt6_lod_0190_graph210_enabled(void);
typedef void (*Gt6Lod0190PreRejectSink)(uint32_t reason);
void gt6_lod_0190_set_pre_reject_sink(Gt6Lod0190PreRejectSink sink);
uint32_t gt6_lod_0190_link_bits(const struct spu_context* context, uint32_t image_id,
                                uint32_t address, uint32_t source_bits,
                                const uint8_t* record);

int gt6_lod_0190_mode(void);
/* Transform the per-link J+0x3C scalar S carried in img249 r16 at 5BA0.
 * The geometric and seam bounds must certify the S*0.8 result specifically.
 * Pass full_selected only for an independently verified full-quality input. */
float gt6_lod_0190_scale_s(int mode, int full_selected, float source_s,
                           const Gt6Lod0190Proof* proof, int* eligible);
float gt6_lod_0190_runtime_scale_s(int full_selected, float source_s,
                                   const Gt6Lod0190Proof* proof);
void gt6_lod_0190_observe_scene_divisor(int full_selected, int live_race_interval);

#ifdef __cplusplus
}
#endif

#ifdef GT6_LOD_0190_SPU_ADAPTER
#include <stddef.h>

/* Include after the SPU context definition. Call only at img249 5BA0. */
static inline void gt6_lod_link190(struct spu_context* ctx)
{
    if (!ctx || (gt6_lod_0190_mode() == GT6_LOD_0190_OFF && !gt6_lod_0190_graph210_enabled()))
        return;
    const uint32_t address = ctx->gpr[85]._u32[0];
    const uint32_t source = ctx->gpr[16]._u32[0];
    const int broadcast = source == ctx->gpr[16]._u32[1] &&
                          source == ctx->gpr[16]._u32[2] &&
                          source == ctx->gpr[16]._u32[3];
    const uint8_t* record = NULL;
    if (ctx->ls && broadcast && !(address & 15u) && address <= SPU_LS_MASK - 95u)
        record = &ctx->ls[address];
    const uint32_t candidate = gt6_lod_0190_link_bits(ctx, (uint32_t)ctx->image_id,
                                                      address, source, record);
    if (candidate != source) {
        for (unsigned lane = 0; lane < 4; ++lane)
            ctx->gpr[16]._u32[lane] = candidate;
    }
}
#endif
#endif
