/* gt6_upscale_cam_0220.h -- [GT6 0220] Live 3D View/Proj camera matrix snapshot
 * for external upscaler / DLSS depth-reprojection motion vectors (Issue #102).
 *
 * Public-safe host helper: shared identically by Private and Public builds.
 */
#ifndef GT6_UPSCALE_CAM_0220_H
#define GT6_UPSCALE_CAM_0220_H

#include <stdint.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif
int  rsx_live_draw_upscale_wants_camera_0220(void);
void rsx_live_draw_upscale_set_camera_0220(const float view_col[16], const float proj_col[16]);
void rsx_live_draw_upscale_set_camera_prio_0220(const float view_col[16], const float proj_col[16], int prio);
#ifdef __cplusplus
}
#endif

static inline uint32_t gt6_upscale_bswap32_0220(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  |
            (uint32_t)p[3];
}

static inline int gt6_upscale_read_guest_0220(const uint8_t* guest_vm_base, uint64_t limit,
                                              uint32_t ea, void* out, size_t len) {
    if (!guest_vm_base || !len || ea < 0x10000u || (uint64_t)ea + len > limit) return 0;
#ifdef _WIN32
    SIZE_T got = 0;
    return (ReadProcessMemory(GetCurrentProcess(), guest_vm_base + ea, out, len, &got) && got == len) ? 1 : 0;
#else
    memcpy(out, guest_vm_base + ea, len);
    return 1;
#endif
}

static inline void gt6_upscale_capture_camera_prio_0220(const uint8_t* guest_vm_base, uint64_t vm_size, int prio) {
    if (!guest_vm_base || !rsx_live_draw_upscale_wants_camera_0220()) return;

    /* PGLUT manager at 0x017E6700:
     *   +0x0C00 (0x017E7300): 0x1706 World-to-Camera View matrix (16x BE f32)
     *   +0x11D8 (0x017E78D8): BE u32 pointer to 0x1701 Proj matrix (16x BE f32)
     * Live GT6 sets ppu_vm_size=0 for the 4 GB VirtualAlloc arena (bound at 0xE0000000).
     */
    const uint32_t VIEW_EA = 0x017E7300u;
    const uint32_t PROJ_PTR_EA = 0x017E78D8u;
    const uint64_t limit = (vm_size != 0 && vm_size < 0xE0000000ull) ? vm_size : 0xE0000000ull;

    uint8_t view_raw[64];
    uint8_t proj_ptr_raw[4];
    if (!gt6_upscale_read_guest_0220(guest_vm_base, limit, VIEW_EA, view_raw, sizeof(view_raw))) return;
    if (!gt6_upscale_read_guest_0220(guest_vm_base, limit, PROJ_PTR_EA, proj_ptr_raw, sizeof(proj_ptr_raw))) return;

    const uint32_t proj_ea = gt6_upscale_bswap32_0220(proj_ptr_raw);
    uint8_t proj_raw[64];
    if (!gt6_upscale_read_guest_0220(guest_vm_base, limit, proj_ea, proj_raw, sizeof(proj_raw))) return;

    float view[16];
    float proj[16];
    for (int i = 0; i < 16; ++i) {
        const uint32_t vw = gt6_upscale_bswap32_0220(view_raw + i * 4);
        const uint32_t pw = gt6_upscale_bswap32_0220(proj_raw + i * 4);
        memcpy(&view[i], &vw, 4);
        memcpy(&proj[i], &pw, 4);
    }

    rsx_live_draw_upscale_set_camera_prio_0220(view, proj, prio);
}

static inline void gt6_upscale_capture_camera_0220(const uint8_t* guest_vm_base, uint64_t vm_size) {
    gt6_upscale_capture_camera_prio_0220(guest_vm_base, vm_size, 0);
}

#endif /* GT6_UPSCALE_CAM_0220_H */
