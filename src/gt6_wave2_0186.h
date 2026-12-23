#ifndef GT6_WAVE2_0186_H
#define GT6_WAVE2_0186_H
#include "ps3recomp/include/rsx_wave2.h"
#include "gt6_batch_0204.h"
#ifdef __cplusplus
extern "C" {
#endif
uint32_t gt6_wave2_flags(void);
struct spu_context;
int gt6_job208_offer(struct spu_context* ctx,uint32_t vertices,unsigned pair,
    w2_compute compute,gt6_batch204_seal seal,const void* owner,uint32_t cost);
uint64_t gt6_job208_detach(struct spu_context* ctx,uint32_t vertices,unsigned pair,int* early);
uint64_t gt6_job208_startup_us(uint64_t ticket);
void gt6_wave2_count(uint32_t pc,uint32_t n);
int gt6_wave2_eligible(uint32_t tag,uint32_t amount);
int gt6_wave2_sample(uint32_t pc);
int gt6_wave2_observe(uint32_t pc,const void* input,uint32_t bytes);
uint64_t gt6_wave2_issue(uint32_t pc,w2_compute fn,const void* input,uint32_t bytes,uint32_t cost_us);
uint32_t gt6_wave2_take(uint64_t ticket,void* output,uint32_t capacity);
void gt6_wave2_compare(uint32_t pc,int equal);
void gt6_wave2_start(void);
void gt6_wave2_report(uint32_t flips,uint64_t busy_us,uint64_t halt_us);
void gt6_wave2_stop(void);
typedef void (*gt6_wave2_0190_window_fn)(uint64_t qpc_start,uint64_t qpc_end,uint64_t qpc_hz,
                                         uint32_t flips,uint64_t busy_us,uint64_t halt_us,
                                         uint64_t k1_n,uint64_t k1_us,uint64_t k2_n,uint64_t k2_us,
                                         uint64_t k2_to,uint64_t k2_ovl);
void gt6_wave2_register_0190_window(gt6_wave2_0190_window_fn sink);
#ifdef __cplusplus
}
#endif
#endif
