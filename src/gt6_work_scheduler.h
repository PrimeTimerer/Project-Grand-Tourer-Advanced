#ifndef GT6_WORK_SCHEDULER_H
#define GT6_WORK_SCHEDULER_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* The caller serializes each small, sealed graph. Times are monotonic microseconds.
 * No node runs guest code. A bit denotes the original, zero-based node index. */
enum { GT6_W86_LIMIT = 32, GT6_W86_FIFO = 0, GT6_W86_OBSERVE = 1, GT6_W86_DEADLINE = 2 };
typedef struct gt6_w86_node {
    uint32_t parents;
    uint32_t cost_us;       /* includes copying/delivery; zero means unmeasured */
    uint64_t need_us;       /* UINT64_MAX if unconstrained */
} gt6_w86_node;
typedef struct gt6_w86_plan {
    uint64_t generation, latest[GT6_W86_LIMIT];
    uint32_t count, mode, urgent, ready, running, done, failed;
    uint32_t parents[GT6_W86_LIMIT], children[GT6_W86_LIMIT], order[GT6_W86_LIMIT];
    uint32_t serial;
} gt6_w86_plan;

/* Build off to the side, so invalid/cyclic input cannot replace a live graph.
 * Pass fresh storage or a retired graph and a fresh generation. */
int gt6_w86_build(gt6_w86_plan*, uint64_t generation, const gt6_w86_node* nodes,
                  uint32_t count, uint32_t mode, uint32_t blocked);
int gt6_w86_urgent(gt6_w86_plan*, uint64_t generation, uint32_t blocked);
int gt6_w86_cancel(gt6_w86_plan*, uint64_t generation, uint32_t mask);
int gt6_w86_next(gt6_w86_plan*, uint64_t generation, uint64_t now_us); /* peek; expires late work */
int gt6_w86_claim(gt6_w86_plan*, uint64_t generation, uint32_t id, uint64_t now_us);
/* finish returns 1 on publication, -1 on discarded output, 0 on invalid event. */
int gt6_w86_finish(gt6_w86_plan*, uint64_t generation, uint32_t id, int success);

/* Pure attribution only. No polling, no memory reads and no wakeups. */
typedef struct gt6_w86_wait {
    uint64_t watch_generation, write_generation, start, published, resume;
    uint32_t kind, watched_word, written_word, verified_writer;
} gt6_w86_wait;
int gt6_w86_split_wait(const gt6_w86_wait*, uint64_t* producer, uint64_t* wake);

#ifdef __cplusplus
}
#endif
#endif
