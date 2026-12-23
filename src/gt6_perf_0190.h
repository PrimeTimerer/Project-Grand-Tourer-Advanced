#ifndef GT6_PERF_0190_H
#define GT6_PERF_0190_H

#include <stdint.h>

enum gt6_perf190_fill_reject {
    GT6_FILL_DISABLED = 1,
    GT6_FILL_GUARD,
    GT6_FILL_UNALIGNED,
    GT6_FILL_CODE_PAGE,
    GT6_FILL_BOUNDS,
    GT6_FILL_SHORT_COUNT,
    GT6_FILL_REJECT_COUNT
};

#ifdef __cplusplus
extern "C" {
#endif

void gt6_perf190_init(void);

void gt6_perf190_window(
    uint64_t qpc_start,
    uint64_t qpc_end,
    uint64_t qpc_hz,
    uint32_t flips,
    uint64_t busy_us,
    uint64_t halt_us,
    uint64_t halt_k1_n,
    uint64_t halt_k1_us,
    uint64_t halt_k2_n,
    uint64_t halt_k2_us,
    uint64_t halt_k2_to,
    uint64_t halt_k2_put_ovl);

void gt6_perf190_note_spu_job_put(
    uint32_t image_id,
    uint32_t overlay_id,
    uint32_t pc,
    uint64_t job_start_qpc,
    uint64_t put_qpc,
    int matched);

void gt6_perf190_note_halt_phase(
    uint64_t paired,
    uint64_t unpaired,
    uint64_t put_before_wait,
    uint64_t prepark_skips,
    uint64_t wait_to_put_n,
    uint64_t wait_to_put_qpc,
    uint64_t put_to_ret_n,
    uint64_t put_to_ret_qpc,
    uint64_t ret_to_read_n,
    uint64_t ret_to_read_qpc,
    uint64_t unchanged);

void gt6_perf190_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* GT6_PERF_0190_H */
