#ifndef GT6_PPU_HOOKS_0190_H
#define GT6_PPU_HOOKS_0190_H

/*
 * Thin inline host hooks included ONLY by CMake-staged PPU copies
 * (ppu_recomp_011.cpp, ppu_recomp_026.cpp, ppu_recomp_036.cpp).
 * Zero overhead when GT6_OWNER_TRACE_0190_DIR / GT6_ADAPTIVE_LOD_0190 are off.
 * Never mutates any guest memory, J record, LS, DMA, or RSX label.
 */
#include <stdint.h>
#include <string.h>
#include <limits>
#include "gt6_owner_trace_0190.h"
#include "gt6_pass_0192.h"
#include "gt6_post_0208.h"

#ifdef __cplusplus
extern "C" {
#endif
extern uint32_t cellGcm_flip_request_count(void);
extern uint32_t rsx_live_draw_get_frames(void);
extern int gt6_scene_interval_game(void);
extern uint32_t gt6_owner190_current_race_gen(void);
extern uint32_t gt6_owner190_current_view_gen(void);
extern uint64_t gt6_owner190_qpc_now_host(void);
#ifdef __cplusplus
}
#endif

static inline int gt6_ppu190_vm_ok(uint32_t ea, uint32_t len)
{
    return gt6_owner190_vm_readable(vm_base, ea, len);
}

static inline float gt6_ppu190_rf32(uint32_t ea)
{
    const uint32_t u = vm_read32(ea);
    float f = 0.0f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static inline uint32_t gt6_ppu190_detect_pass_kind(uint32_t pass_slot, uint32_t vw, uint32_t vh, int is_replay)
{
    if (is_replay) return GT6_PASS_REPLAY;
    if (pass_slot == 0x1703u) return GT6_PASS_ALT_1703;
    const uint16_t submode = gt6_ppu190_vm_ok(0x01710824u, 2) ? vm_read16(0x01710824u) : 0u;
    if (submode == 1u) return GT6_PASS_SHADOW;
    if (vw > 0u && vh > 0u && vw < 700u) return GT6_PASS_MIRROR;
    return GT6_PASS_MAIN;
}

struct Gt6CarSubmitGuard190 {
    bool active;
    Gt6CarSubmitGuard190(uint32_t im_ea, uint32_t view_ea, uint32_t is_wrapper) : active(false)
    {
        if (__builtin_expect(!gt6_owner190_is_active(), 1))
            return;
        if (gt6_pass_view_0192_on()) {
            auto read = [](uint32_t address, uint32_t size, uint32_t& value) {
                if (!gt6_ppu190_vm_ok(address, size)) return false;
                if (size == 1u) value = vm_read8(address);
                else if (size == 2u) value = vm_read16(address);
                else value = vm_read32(address);
                return true;
            };
            const uint32_t rg = gt6_owner190_current_race_gen();
            const uint32_t vg = gt6_owner190_current_view_gen();
            const int scene = gt6_scene_interval_game();
            Gt6Viewport192 view{};
            Gt6SubmitModel192 model{};
            const bool select = gt6_owner_select194_on();
            Gt6Submit194 result = select ? gt6_submit_read194(read, im_ea, is_wrapper != 0, view, model)
                : (gt6_submit_read192(read, im_ea, is_wrapper != 0, view, model) ? SUBMIT194_VIEW : SUBMIT194_UNKNOWN);
            if (rg != gt6_owner190_current_race_gen() || vg != gt6_owner190_current_view_gen() ||
                scene != gt6_scene_interval_game() || (select && !rg)) result = SUBMIT194_UNKNOWN;
            // A duplicate slot must not inherit a formerly valid binding.
            if (select && result != SUBMIT194_UNKNOWN &&
                !gt6_owner194_bind_unique(rg, model.owner_slot, model.im))
                result = SUBMIT194_UNKNOWN;
            const bool stable = result == SUBMIT194_VIEW;
            const bool identified = result != SUBMIT194_UNKNOWN;
            if (select) {
                auto& s = gt6_submit_stats194;
                auto& bin = !identified ? s.rejected : !stable ? s.id_only : !is_wrapper ? s.direct :
                    model.selector ? s.alternate : s.primary;
                bin.fetch_add(1, std::memory_order_relaxed);
            }
            const uint32_t pass = gt6_pass_kind192(stable, view, scene == 2);
            if (!select && identified && model.owner_slot < 32u)
                gt6_owner190_bind_render_instance(rg, model.owner_slot, model.im);

            // Protect nested or unsupported submits as well. A fallback to
            // the outer owner's metadata could associate this car with it.
            const float missing = std::numeric_limits<float>::quiet_NaN();
            gt6_owner190_begin_car_submit(rg, vg, identified ? model.im : 0u,
                stable ? model.modelset_id : 0u, view_ea, pass,
                !stable || model.focus != 0u, scene == 2, 0u, 0u,
                stable ? float(view.width) : 0.0f, stable ? float(view.height) : 0.0f,
                1.0f, 1.0f, 1, missing, missing, missing, missing,
                cellGcm_flip_request_count(), rsx_live_draw_get_frames());
            active = true;
            return;
        }
        uint32_t im = im_ea;
        if (is_wrapper && gt6_ppu190_vm_ok(im_ea + 4u, 4u))
            im = vm_read32(im_ea + 4u);
        if (!im || !gt6_ppu190_vm_ok(im + 0x1900u, 4u))
            return;

        const uint32_t focus = (vm_read32(im + 0x1900u) >> 24) != 0u ? 1u : 0u;
        const int is_replay = (gt6_scene_interval_game() == 2) ? 1 : 0;
        const uint32_t vw = gt6_ppu190_vm_ok(0x017E7A14u, 4u) ? vm_read32(0x017E7A14u) : 0u;
        const uint32_t vh = gt6_ppu190_vm_ok(0x017E7A18u, 4u) ? vm_read32(0x017E7A18u) : 0u;
        const uint16_t slot16 = gt6_ppu190_vm_ok(0x01710830u, 2u) ? vm_read16(0x01710830u) : 0x1700u;
        const uint32_t pass_kind = gt6_ppu190_detect_pass_kind(slot16, vw, vh, is_replay);

        uint32_t modelset_id = 0u;
        const float missing = std::numeric_limits<float>::quiet_NaN();
        float sx = missing, sy = missing, sz = missing, rad = missing;
        int world_space = 1;
        if (gt6_ppu190_vm_ok(im + 0xCD0u, 12u)) {
            sx = gt6_ppu190_rf32(im + 0xCD0u);
            sy = gt6_ppu190_rf32(im + 0xCD4u);
            sz = gt6_ppu190_rf32(im + 0xCD8u);
        }
        if (gt6_ppu190_vm_ok(im + 0x48u, 4u)) {
            const uint32_t p48 = vm_read32(im + 0x48u);
            if (p48 && gt6_ppu190_vm_ok(p48 + 8u, 4u)) {
                const uint32_t mdl = vm_read32(p48 + 8u);
                if (mdl && gt6_ppu190_vm_ok(mdl + 0x68u, 4u)) {
                    if (gt6_ppu190_vm_ok(mdl + 0xD0u, 4u))
                        modelset_id = vm_read32(mdl + 0xD0u);
                    const uint32_t inst = vm_read32(mdl + 0x68u);
                    if (inst && gt6_ppu190_vm_ok(inst + 0x18u, 4u)) {
                        const float r = gt6_ppu190_rf32(inst + 0x18u);
                        if (r > 0.25f && r < 25.0f) rad = r;
                    }
                }
            }
        }
        const uint32_t rg = gt6_owner190_current_race_gen();
        if (gt6_ppu190_vm_ok(im + 0x1B6Cu, 4u)) {
            const int32_t slot_idx = (int32_t)vm_read32(im + 0x1B6Cu);
            if (slot_idx >= 0 && slot_idx < 32)
                gt6_owner190_bind_render_instance(rg, (uint32_t)slot_idx, im);
        }
        gt6_owner190_begin_car_submit(
            rg,
            gt6_owner190_current_view_gen(),
            im,
            modelset_id,
            view_ea,
            pass_kind,
            focus,
            (uint32_t)is_replay,
            0u,
            0u,
            (float)vw,
            (float)vh,
            1.0f,
            1.0f,
            world_space,
            sx, sy, sz, rad,
            cellGcm_flip_request_count(),
            rsx_live_draw_get_frames());
        active = true;
    }
    ~Gt6CarSubmitGuard190()
    {
        if (active)
            gt6_owner190_end_car_submit();
    }
};

static inline void gt6_owner190_ppu_modelset_submit(ppu_context* ctx)
{
    if (__builtin_expect(!gt6_owner190_is_active(), 1))
        return;
    /* In func_008EB1E0 before func_008EB160:
     *   sp+0x70 (u64 BE) = CELL_SPURS_JOB_COMMAND_JOB -> low 32 bits at sp+0x74 = job descriptor EA.
     *   sp+0x80 (u32 BE) = *(r23 + 0) = modelset/payload EA copied into job descriptor. */
    const uint32_t sp74 = (uint32_t)(ctx->gpr[1] + 0x74u);
    const uint32_t sp80 = (uint32_t)(ctx->gpr[1] + 0x80u);
    const uint32_t job_ea = gt6_ppu190_vm_ok(sp74, 4u) ? vm_read32(sp74) : 0u;
    const uint32_t payload_ea = gt6_ppu190_vm_ok(sp80, 4u) ? vm_read32(sp80) : 0u;
    const uint32_t part_id = (uint32_t)ctx->gpr[24];
    const uint32_t patch_grp = (uint32_t)ctx->gpr[23];
    const uint32_t k_ea = gt6_ppu190_vm_ok(0x017C1470u, 4u) ? vm_read32(0x017C1470u) : 0u;
    const uint8_t* k80 = (k_ea && gt6_ppu190_vm_ok(k_ea, 80u)) ? (vm_base + k_ea) : nullptr;
    const uint32_t gf = cellGcm_flip_request_count();
    const uint32_t pr = rsx_live_draw_get_frames();
    const uint64_t qpc = gt6_owner190_qpc_now_host();
    gt6_post208::begin(ctx, job_ea, payload_ea, qpc);
    if (job_ea >= 0x10000u)
        gt6_owner190_note_modelset_submit(job_ea, part_id, patch_grp, 0x008EB400u, k80, gf, pr, qpc);
    if (payload_ea >= 0x10000u && payload_ea != job_ea)
        gt6_owner190_note_modelset_submit(payload_ea, part_id, patch_grp, 0x008EB400u, k80, gf, pr, qpc);
}

static inline void gt6_owner190_ppu_j_complete(ppu_context* ctx)
{
    if (__builtin_expect(!gt6_owner190_is_active(), 1))
        return;
    const uint32_t j_ea = (uint32_t)ctx->gpr[29];
    if (!gt6_ppu190_vm_ok(j_ea, 96u))
        return;
    const uint8_t* j96 = vm_base + j_ea;
    const uint32_t k_ea = vm_read32(j_ea + 0x04u);
    const uint32_t m_ea = vm_read32(j_ea + 0x24u);
    const uint16_t idx = vm_read16(j_ea + 0x3Au);
    const uint8_t* k80 = (k_ea && gt6_ppu190_vm_ok(k_ea, 80u)) ? (vm_base + k_ea) : nullptr;
    const uint8_t* m48 = (m_ea && gt6_ppu190_vm_ok(m_ea, 48u)) ? (vm_base + m_ea) : nullptr;
    const uint8_t* e8 = nullptr;
    if (m48) {
        const uint32_t e_base = vm_read32(m_ea + 0x08u);
        const uint64_t e_ea = uint64_t(e_base) + uint64_t(idx) * 8u;
        if (e_base && e_ea <= UINT32_MAX - 7u && gt6_ppu190_vm_ok((uint32_t)e_ea, 8u))
            e8 = vm_base + (uint32_t)e_ea;
    }
    const uint32_t part_id = (uint32_t)ctx->gpr[16];
    const uint32_t patch_grp = (uint32_t)idx;
    gt6_owner190_note_ppu_j(
        j_ea, 0u, part_id, patch_grp, 0x00C2F9ECu,
        j96, m48, k80, e8,
        cellGcm_flip_request_count(), rsx_live_draw_get_frames(),
        gt6_owner190_qpc_now_host());
}

#endif /* GT6_PPU_HOOKS_0190_H */
