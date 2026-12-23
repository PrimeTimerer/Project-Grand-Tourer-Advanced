#ifndef GT6_SPU_PRODUCER_0187_H
#define GT6_SPU_PRODUCER_0187_H

#include "gt6_wave2_0186.h"

#ifdef __cplusplus
extern "C" {
#endif

int gt6_batch187_mode(void);
/* issue copies all input bytes before returning. */
uint64_t gt6_batch187_issue(uint32_t pc, w2_compute fn, const void* const* inputs,
    const uint32_t* sizes, uint32_t n, uint32_t cost_us);
uint32_t gt6_batch187_take(uint64_t id, uint32_t index, void* out, uint32_t cap);
void gt6_batch187_finish(uint64_t id, uint32_t status);

#ifdef __cplusplus
}
#endif
#endif
