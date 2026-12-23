#ifndef GT6_UPPER_0188_H
#define GT6_UPPER_0188_H

#include <stdint.h>
struct spu_context;

#ifdef __cplusplus
extern "C" {
#endif

void gt6_native_smoothmesh_upper_0188(struct spu_context* ctx);
int gt6_upper188_mode(void);
void gt6_upper188_skipped(void);
int gt6_upper188_collect(uint64_t id, void* out, uint32_t pitch,
    const uint32_t* expected_bytes, uint32_t tiles);

#ifdef __cplusplus
}
#endif
#endif
