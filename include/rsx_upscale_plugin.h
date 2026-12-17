/* rsx_upscale_plugin.h — [GT6 0281] Open pure-C external upscaler / DLSS / Frame Generation plugin ABI (v1).
 *
 * Inspired by Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5, MIT License, docs/plan-dlss.md).
 * Designed cleanly for GT6Recomp (Private & Public): zero proprietary SDK headers or binaries are bundled
 * with the port. An optional user-supplied DLL (e.g. gt6_upscale_dlss.dll built against NVIDIA Streamline
 * or another upscaler SDK) implements rsx_upscale_plugin_query_v1() and drops next to GT6Recomp.exe.
 *
 * MIT License (matching Project Tourline 5 / GT6 PC port open plugin boundary).
 */
#ifndef RSX_UPSCALE_PLUGIN_H
#define RSX_UPSCALE_PLUGIN_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RSX_UPSCALE_ABI_VERSION 1u

typedef enum rsx_upscale_mode {
    RSX_UPSCALE_OFF        = 0,
    RSX_UPSCALE_DLAA       = 1,
    RSX_UPSCALE_QUALITY    = 2,
    RSX_UPSCALE_BALANCED   = 3,
    RSX_UPSCALE_PERF       = 4,
    RSX_UPSCALE_ULTRA_PERF = 5
} rsx_upscale_mode;

enum rsx_upscale_caps {
    RSX_UPSCALE_CAP_SR     = 1u << 0, /* Super Resolution (DLSS / FSR / XeSS) */
    RSX_UPSCALE_CAP_DLAA   = 1u << 1, /* Native-res anti-aliasing */
    RSX_UPSCALE_CAP_FG     = 1u << 2, /* Frame Generation (DLSS-G / optical flow) */
    RSX_UPSCALE_CAP_REFLEX = 1u << 3  /* Low-latency pacing (Reflex) */
};

typedef struct rsx_upscale_config_v1 {
    uint32_t struct_size;
    uint32_t mode;          /* rsx_upscale_mode */
    uint32_t fg_enable;     /* 0 = off, 1 = Frame Generation requested */
    uint32_t render_w;
    uint32_t render_h;
    uint32_t display_w;
    uint32_t display_h;
    float    sharpness;     /* 0.0 .. 1.0 */
    uint32_t hdr_color;     /* 0 = UNORM/sRGB, 1 = FP16 HDR */
    uint32_t reserved[3];
} rsx_upscale_config_v1;

typedef struct rsx_upscale_frame_params_v1 {
    uint32_t struct_size;
    uint32_t flags;         /* bit 0 = reset_history, bit 1 = camera_cut, bit 2 = inverted_depth */
    void*    color_in;      /* ID3D12Resource* (render_w x render_h) */
    void*    depth_in;      /* ID3D12Resource* (R24G8_TYPELESS / D24S8 / R32_FLOAT) */
    void*    motion_in;     /* ID3D12Resource* (R16G16_FLOAT screen-space motion vectors; may be NULL if unavailable) */
    void*    output_out;    /* ID3D12Resource* (display_w x display_h UAV/RT target) */
    void*    exposure_in;   /* ID3D12Resource* (optional 1x1 exposure texture; may be NULL) */
    uint32_t render_w;
    uint32_t render_h;
    uint32_t display_w;
    uint32_t display_h;
    float    jitter_x;      /* Subpixel Halton jitter in pixels, [-0.5, +0.5] */
    float    jitter_y;
    float    mv_scale_x;    /* Motion-vector multiplier into pixel units */
    float    mv_scale_y;
    float    fov_y_rad;     /* Vertical FOV in radians */
    float    near_plane;
    float    far_plane;
    float    delta_ms;
    uint64_t frame_index;
} rsx_upscale_frame_params_v1;

typedef struct rsx_upscale_plugin_v1 {
    uint32_t    abi_version;   /* Must equal RSX_UPSCALE_ABI_VERSION */
    uint32_t    struct_size;   /* sizeof(rsx_upscale_plugin_v1) */
    const char* name;          /* e.g. "NVIDIA DLSS / Streamline" */
    const char* vendor;        /* e.g. "NVIDIA" */
    uint32_t    caps;          /* bitmask of rsx_upscale_caps */
    uint32_t    reserved;

    /* Lifecycle: called on D3D12 device setup/teardown. Return 0 on success, non-zero on failure. */
    int  (*init)(void* d3d12_device, void* d3d12_cmd_queue, void* hwnd);
    void (*shutdown)(void);

    /* Query recommended internal render resolution for a mode + display target. Return 0 on success. */
    int  (*recommend_render_size)(uint32_t mode, uint32_t display_w, uint32_t display_h,
                                  uint32_t* out_render_w, uint32_t* out_render_h);

    /* Apply resolution/mode/FG configuration (may reallocate internal plugin resources). Return 0 on success. */
    int  (*configure)(const rsx_upscale_config_v1* cfg);

    /* Record upscaling dispatch onto d3d12_cmd_list (ID3D12GraphicsCommandList*). Return 0 on success. */
    int  (*evaluate)(void* d3d12_cmd_list, const rsx_upscale_frame_params_v1* params);

    /* Optional hook invoked right before IDXGISwapChain::Present (e.g. Reflex / FG tag). May be NULL. */
    void (*on_present)(void* dxgi_swapchain, uint64_t frame_index, uint32_t fg_enable);
} rsx_upscale_plugin_v1;

/* Mandatory DLL export symbol name. */
#define RSX_UPSCALE_QUERY_EXPORT "rsx_upscale_plugin_query_v1"
typedef int (*rsx_upscale_plugin_query_v1_fn)(rsx_upscale_plugin_v1* out_plugin);

#ifdef __cplusplus
}
#endif

#endif /* RSX_UPSCALE_PLUGIN_H */
