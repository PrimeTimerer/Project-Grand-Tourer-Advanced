#ifndef GT6_BATCH_0204_H
#define GT6_BATCH_0204_H
#include <stdint.h>

enum { GT6_BATCH204_VERTICES = 128 };
/* These callbacks run synchronously on the owner during one try-lock.
 * They must be bounded and must not re-enter the pool. The executor retains
 * only the bytes written by seal; neither the owner nor live LS escapes. */
typedef uint32_t (*gt6_batch204_seal)(const void* owner, void* packet, uint32_t cap);
typedef int (*gt6_batch204_match)(const void* owner, const void* packet, uint32_t bytes);
#endif
