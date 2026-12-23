#ifndef GT6_OWNER_TRACE_0190_H
#define GT6_OWNER_TRACE_0190_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct spu_context;
extern int gcm_trace192;
extern int gt6_graph_active210;
static inline int gt6_owner_scope210(void)
{
    return gcm_trace192 || __atomic_load_n(&gt6_graph_active210,__ATOMIC_ACQUIRE);
}
extern int gt6_eval_trace192;
int gt6_owner194_bind_unique(uint32_t race_gen, uint32_t entry_index, uint32_t render_instance_id);
#ifdef _MSC_VER
extern __declspec(thread) int gt6_eval_ready194;
#else
extern __thread int gt6_eval_ready194;
#endif
void gt6_owner192_eval(const struct spu_context* ctx, int entering);
void gt6_owner192_stage(const struct spu_context* ctx, uint32_t point);
enum Gt6Owner190Role {
    OWNER_ROLE_UNKNOWN = 0,
    OWNER_ROLE_PLAYER_HUMAN = 1,
    OWNER_ROLE_BSPEC_PLAYER = 2,
    OWNER_ROLE_AI = 3
};

enum Gt6Owner190PassKind {
    GT6_PASS_MAIN = 0,
    GT6_PASS_MIRROR = 1,
    GT6_PASS_SHADOW = 2,
    GT6_PASS_ENV = 3,
    GT6_PASS_REPLAY = 4,
    GT6_PASS_OTHER = 5,
    GT6_PASS_ALT_1703 = 6,
    GT6_PASS_UI = 7
};

enum Gt6Owner190PreRejectReason {
    GT6_PRE_REJECT_NONE = 0,
    GT6_PRE_REJECT_MODE_OFF = 1,
    GT6_PRE_REJECT_SCENE_NOT_LIVE = 2,
    GT6_PRE_REJECT_SCENE_RACE_UPDATE = 3,
    GT6_PRE_REJECT_BAD_ALIGNMENT = 4,
    GT6_PRE_REJECT_R16_NOT_BROADCAST = 5,
    GT6_PRE_REJECT_R16_J3C_MISMATCH = 6,
    GT6_PRE_REJECT_NO_PROVIDER = 7
};

enum Gt6Owner190Producer {
    GT6_OWNER_PRODUCER_UNKNOWN = 0,
    GT6_OWNER_PRODUCER_PPU_DIRECT = 1,
    GT6_OWNER_PRODUCER_SPU_IMG236 = 2
};

#define GT6_OWNER_VT_HUMAN      0x01591DD8u
#define GT6_OWNER_VT_GROVE      0x015920B8u
#define GT6_OWNER_VT_ENTRY      0x015982A0u
#define GT6_OWNER_VT_DRIVER_CTL 0x01592228u

typedef struct Gt6Owner190Stats {
    uint64_t run_id;
    uint64_t qpc_hz;
    uint64_t attempted;
    uint64_t recorded;
    uint64_t dropped;
    uint64_t overflow;
    uint64_t unmatched;
    uint64_t ambiguous;
    uint64_t invalid;
    uint64_t sampled;
    uint64_t matched;
    uint64_t owner_verified;
    uint64_t ai_owner_verified;
    uint64_t dist_size_passed;
    uint64_t quality_certified;
    uint64_t applied;
    uint64_t pre_provider_rejected;
    uint64_t ppu_direct_links;
    uint64_t spu_img236_links;
    uint32_t last_role;
    uint32_t last_owner_id;
    uint32_t last_owner_gen;
    uint32_t last_matched;
    uint32_t last_ai_owner_verified;
    uint32_t last_live_unfocused;
    uint32_t last_dist_size_pass;
    uint32_t last_quality_certified;
    uint32_t last_applied;
    int provider_registered;
    char last_reject_reason[64];
} Gt6Owner190Stats;

typedef struct Gt6Owner190SampleReplay {
    uint32_t num_control_points;
    const float* control_points_xyz;
    int original_bin;
    uint32_t output_capacity;
    const char* patch_type;
    int unchanged_edges;
    int shared_subdiv_consistent;
    int subdiv_full;
    int subdiv_scaled;
    const uint8_t* raw_patch_bytes;
    uint32_t raw_patch_size;
} Gt6Owner190SampleReplay;

/* Lifecycle & test configuration. */
int gt6_owner190_init(void);
void gt6_owner190_shutdown(void);
int gt6_owner190_is_active(void);
uint64_t gt6_owner190_qpc_now_host(void);
uint32_t gt6_owner190_current_race_gen(void);
uint32_t gt6_owner190_bump_race_gen(void);
uint32_t gt6_owner190_current_view_gen(void);
uint32_t gt6_owner190_bump_view_gen(void);
int gt6_owner190_vm_readable(const uint8_t* base, uint32_t ea, uint32_t len);
typedef void (*gt6_owner190_job_put_sink_fn)(uint32_t image_id, uint32_t overlay_id, uint32_t pc,
                                             uint64_t job_start_qpc, uint64_t put_qpc, int matched);
/* Whole-image-verified 4030 and 40DC staging sites only. */
void gt6_owner191_job_scope(uint32_t id, uint32_t image, uint32_t overlay, uint32_t module, int enter);
void gt6_owner190_set_job_put_sink(gt6_owner190_job_put_sink_fn sink);
void gt6_owner190_window(uint64_t qpc_now, uint32_t present, uint32_t guest_frame);
/* Provider completions since the last read, independent of the link recording cap. */
typedef struct Gt6Owner191WindowStats {
    uint64_t source_s_zero;
    uint64_t source_s_nonzero;
    uint64_t source_s_zero_dist_size_pass;
    uint64_t source_s_nonzero_dist_size_pass;
    uint64_t project_hits;
    uint64_t project_misses;
    uint64_t thinned;
} Gt6Owner191WindowStats;
void gt6_owner191_take_window_stats(Gt6Owner191WindowStats* out_stats);
void gt6_owner190_reset_for_test(const char* out_dir, uint32_t max_links,
                                 uint32_t max_samples, uint32_t sample_stride);

/* Race & vehicle entry ownership synchronization (host-side only). */
void gt6_owner190_sync_entry(uint32_t race_gen,
                             uint32_t entry_ea,
                             uint32_t car_slot_ea,
                             uint32_t entry_index,
                             uint32_t sim_obj_ea,
                             uint32_t render_instance_id,
                             uint32_t driver_ea,
                             uint32_t driver_vt,
                             uint32_t ctl_ea,
                             uint32_t ctl_ai_flag,
                             uint32_t bspec_active,
                             uint32_t player_owned_hint,
                             int alive);
void gt6_owner190_bind_render_instance(uint32_t race_gen,
                                       uint32_t entry_index,
                                       uint32_t render_instance_id);

/* Camera / view generation and global view state. */
void gt6_owner190_set_view_state(uint32_t race_gen,
                                 uint32_t view_gen,
                                 uint32_t focused_render_instance_id,
                                 uint32_t is_replay,
                                 uint32_t is_pit,
                                 uint32_t zoom_or_transition);

/* Per-car draw/job submission bracket on the PPU submitting thread. */
uint64_t gt6_owner190_begin_car_submit(uint32_t race_gen,
                                       uint32_t view_gen,
                                       uint32_t render_instance_id,
                                       uint32_t modelset_id,
                                       uint32_t view_id,
                                       uint32_t pass_kind,
                                       uint32_t focus_flag,
                                       uint32_t is_replay,
                                       uint32_t is_pit,
                                       uint32_t zoom_or_transition,
                                       float viewport_w,
                                       float viewport_h,
                                       float render_scale_x,
                                       float render_scale_y,
                                       int sphere_is_world_space,
                                       float sphere_x,
                                       float sphere_y,
                                       float sphere_z,
                                       float sphere_radius_m,
                                       uint32_t guest_frame,
                                       uint32_t present);
void gt6_owner190_end_car_submit(void);

/* Producer hooks (never mutate guest memory). */
void gt6_owner190_note_ppu_j(uint32_t j_ea,
                             uint32_t prev_j_ea,
                             uint32_t part_id,
                             uint32_t patch_group_id,
                             uint32_t ctx_pc,
                             const uint8_t* j_bytes_96,
                             const uint8_t* m_bytes_48,
                             const uint8_t* k_bytes_80,
                             const uint8_t* e_bytes_8,
                             uint32_t guest_frame,
                             uint32_t present,
                             uint64_t qpc);

void gt6_owner190_note_modelset_submit(uint32_t packet_ea,
                                       uint32_t part_id,
                                       uint32_t patch_group_id,
                                       uint32_t ctx_pc,
                                       const uint8_t* k_bytes_80,
                                       uint32_t guest_frame,
                                       uint32_t present,
                                       uint64_t qpc);

void gt6_owner190_note_spu_job_begin(uint32_t spu_id,
                                     uint32_t image_id,
                                     uint32_t overlay_id,
                                     uint32_t pc,
                                     uint32_t packet_ea,
                                     uint64_t job_seq,
                                     uint32_t guest_frame,
                                     uint32_t present,
                                     uint64_t qpc);

void gt6_owner190_note_spu_put(uint32_t spu_id,
                               uint32_t image_id,
                               uint32_t overlay_id,
                               uint32_t pc,
                               uint32_t lsa,
                               uint32_t ea,
                               uint32_t size,
                               const uint8_t* data);

/* Matches spu_dma_get_hook_fn in ps3recomp/runtime/spu/spu_dma.h. */
void gt6_owner190_note_spu_get(uint32_t spu_id,
                               uint32_t image_id,
                               uint32_t overlay_id,
                               uint32_t pc,
                               uint32_t lsa,
                               uint32_t ea,
                               uint32_t size,
                               const uint8_t* data);

void gt6_owner190_note_pre_provider_reject(uint32_t reason);

/* Test-only / offline-certified mesh proof attachment (never fabricated on live path). */
void gt6_owner190_set_test_geom_proof(uint32_t j_ea, int unchanged_edges, float error_m);
void gt6_owner190_clear_test_geom_proofs(void);
void gt6_owner190_attach_sample_replay(uint32_t j_ea, const Gt6Owner190SampleReplay* replay);
void gt6_owner190_get_stats(Gt6Owner190Stats* out_stats);

#ifdef __cplusplus
}
#endif

#endif
