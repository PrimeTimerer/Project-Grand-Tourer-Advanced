/* gt6_upscale_dlss_stub.c — [GT6 0281] Minimal MIT-licensed reference template for external
 * NVIDIA DLSS / DLAA / Frame Generation (Streamline) plugin DLLs targeting include/rsx_upscale_plugin.h.
 *
 * Inspired by Project Tourline 5 (github.com/mathewdouglas/Project-Tourline-5, MIT License).
 * Build this file directly as a smoke-test plugin, or link it with NVIDIA Streamline SDK (sl.interposer.lib)
 * to produce gt6_upscale_dlss.dll and place it beside GT6Recomp.exe.
 */
#include "../../include/rsx_upscale_plugin.h"
#include <stddef.h>

static int stub_init(void* d3d12_device, void* d3d12_cmd_queue, void* hwnd) {
    (void)d3d12_device;
    (void)d3d12_cmd_queue;
    (void)hwnd;
    return 0;
}

static void stub_shutdown(void) {}

static int stub_recommend_size(uint32_t mode, uint32_t display_w, uint32_t display_h,
                               uint32_t* out_w, uint32_t* out_h) {
    if (!out_w || !out_h) return -1;
    double div = 1.0;
    switch (mode) {
    case RSX_UPSCALE_QUALITY:    div = 1.5;   break;
    case RSX_UPSCALE_BALANCED:   div = 1.724; break;
    case RSX_UPSCALE_PERF:       div = 2.0;   break;
    case RSX_UPSCALE_ULTRA_PERF: div = 3.0;   break;
    default:                     div = 1.0;   break;
    }
    uint32_t rw = (uint32_t)((double)display_w / div + 0.5);
    uint32_t rh = (uint32_t)((double)display_h / div + 0.5);
    *out_w = (rw + 1u) & ~1u;
    *out_h = (rh + 1u) & ~1u;
    return 0;
}

static int stub_configure(const rsx_upscale_config_v1* cfg) {
    return (cfg && cfg->struct_size >= sizeof(*cfg)) ? 0 : -1;
}

static int stub_evaluate(void* d3d12_cmd_list, const rsx_upscale_frame_params_v1* params) {
    (void)d3d12_cmd_list;
    return (params && params->struct_size >= sizeof(*params)) ? 0 : -1;
}

static void stub_on_present(void* dxgi_swapchain, uint64_t frame_index, uint32_t fg_enable) {
    (void)dxgi_swapchain;
    (void)frame_index;
    (void)fg_enable;
}

#ifdef _WIN32
__declspec(dllexport)
#endif
int rsx_upscale_plugin_query_v1(rsx_upscale_plugin_v1* out_plugin) {
    if (!out_plugin || out_plugin->struct_size < sizeof(rsx_upscale_plugin_v1))
        return -1;
    out_plugin->abi_version = RSX_UPSCALE_ABI_VERSION;
    out_plugin->struct_size = (uint32_t)sizeof(rsx_upscale_plugin_v1);
    out_plugin->name        = "GT6 Upscale Reference Stub (ABI v1)";
    out_plugin->vendor      = "Open ABI";
    out_plugin->caps        = RSX_UPSCALE_CAP_SR | RSX_UPSCALE_CAP_DLAA | RSX_UPSCALE_CAP_FG;
    out_plugin->reserved    = 0u;
    out_plugin->init                  = stub_init;
    out_plugin->shutdown              = stub_shutdown;
    out_plugin->recommend_render_size = stub_recommend_size;
    out_plugin->configure             = stub_configure;
    out_plugin->evaluate              = stub_evaluate;
    out_plugin->on_present            = stub_on_present;
    return 0;
}
