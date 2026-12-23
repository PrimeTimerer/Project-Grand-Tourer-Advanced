#include "gt6_work_scheduler.h"

namespace {
uint32_t bit(uint32_t i) { return UINT32_C(1) << i; }
uint32_t all(uint32_t n) { return n == 32 ? UINT32_MAX : bit(n) - 1u; }
bool live(const gt6_w86_plan* p, uint64_t g) {
    return p && g && p->generation == g && p->count && p->count <= GT6_W86_LIMIT;
}
uint32_t closure(const gt6_w86_plan& p, uint32_t todo, const uint32_t* edges) {
    uint32_t seen = 0;
    while (todo) {
        uint32_t more = 0;
        for (uint32_t i=0; i<p.count; ++i) if (todo & bit(i)) more |= edges[i];
        seen |= todo;
        todo = more & ~seen;
    }
    return seen;
}
void enqueue(gt6_w86_plan& p, uint32_t i) {
    p.order[i] = ++p.serial;
    p.ready |= bit(i);
}
}

int gt6_w86_build(gt6_w86_plan* out, uint64_t g, const gt6_w86_node* nodes,
                  uint32_t n, uint32_t mode, uint32_t blocked) {
    if (!out || !nodes || !g || !n || n > GT6_W86_LIMIT ||
        mode > GT6_W86_DEADLINE || (blocked & ~all(n))) return 0;
    gt6_w86_plan p{};
    p.generation=g; p.count=n; p.mode=mode;
    uint32_t topo[GT6_W86_LIMIT]{}, used=0, seen=0;
    for (uint32_t i=0; i<n; ++i) {
        const uint32_t mask = nodes[i].parents;
        if ((mask & (~all(n) | bit(i))) || !nodes[i].need_us || !nodes[i].cost_us) return 0;
        p.parents[i] = mask;
        p.latest[i] = nodes[i].need_us;
        if (!mask) enqueue(p,i);
        for (uint32_t j=0; j<n; ++j) if (mask & bit(j)) p.children[j] |= bit(i);
    }
    while (used < n) {
        const uint32_t before=seen;
        for (uint32_t i=0; i<n; ++i) {
            if ((seen & bit(i)) || (p.parents[i] & ~seen)) continue;
            topo[used++] = i;
            seen |= bit(i);
        }
        if (before == seen) return 0;
    }
    /* A shared producer inherits the tightest child deadline, even when the
     * consumer was described first. Keep the original execution order for FIFO. */
    while (used) {
        const uint32_t i = topo[--used];
        if (p.latest[i] != UINT64_MAX) {
            if (p.latest[i] <= nodes[i].cost_us) return 0;
            p.latest[i] -= nodes[i].cost_us;
        }
        for (uint32_t j=0; j<n; ++j)
            if ((p.parents[i] & bit(j)) && p.latest[j] > p.latest[i]) p.latest[j] = p.latest[i];
    }
    p.urgent = closure(p,blocked,p.parents);
    *out = p;
    return 1;
}

int gt6_w86_urgent(gt6_w86_plan* p, uint64_t g, uint32_t blocked) {
    if (!live(p,g) || (blocked & ~all(p->count))) return 0;
    p->urgent = closure(*p,blocked,p->parents);
    return 1;
}

int gt6_w86_cancel(gt6_w86_plan* p, uint64_t g, uint32_t mask) {
    if (!live(p,g) || !mask || (mask & ~all(p->count))) return 0;
    const uint32_t affected = closure(*p,mask,p->children) & ~p->done;
    p->failed |= affected;
    p->ready &= ~affected;
    /* Running owners still hold their buffers until finish(). */
    return 1;
}

int gt6_w86_next(gt6_w86_plan* p, uint64_t g, uint64_t now) {
    if (!live(p,g)) return -1;
    uint32_t best=p->count;
    for (uint32_t i=0; i<p->count; ++i) {
        if (!(p->ready & bit(i))) continue;
        if (now > p->latest[i]) { gt6_w86_cancel(p,g,bit(i)); continue; }
        if (best == p->count) { best=i; continue; }
        const bool priority = p->mode == GT6_W86_DEADLINE;
        const bool a=(p->urgent & bit(i))!=0, b=(p->urgent & bit(best))!=0;
        if (priority && a!=b) { if (a) best=i; }
        else if (priority && p->latest[i]!=p->latest[best]) {
            if (p->latest[i] < p->latest[best]) best=i;
        } else if (p->order[i]<p->order[best]) best=i;
    }
    return best==p->count ? -1 : (int)best;
}

int gt6_w86_claim(gt6_w86_plan* p, uint64_t g, uint32_t i, uint64_t now) {
    if (!live(p,g) || i>=p->count || !(p->ready & bit(i))) return 0;
    if (now > p->latest[i]) { gt6_w86_cancel(p,g,bit(i)); return 0; }
    p->ready &= ~bit(i);
    p->running |= bit(i);
    return 1;
}

int gt6_w86_finish(gt6_w86_plan* p, uint64_t g, uint32_t i, int ok) {
    if (!live(p,g) || i>=p->count || !(p->running & bit(i))) return 0;
    p->running &= ~bit(i);
    if (!ok || (p->failed & bit(i))) {
        gt6_w86_cancel(p,g,bit(i));
        return -1;
    }
    p->done |= bit(i);
    for (uint32_t j=0; j<p->count; ++j) {
        if ((p->children[i] & bit(j)) && !(p->failed & bit(j)) &&
            !(p->parents[j] & ~p->done)) enqueue(*p,j);
    }
    return 1;
}

int gt6_w86_split_wait(const gt6_w86_wait* w, uint64_t* producer, uint64_t* wake) {
    if (!w || !producer || !wake || producer==wake || !w->watch_generation ||
        w->watch_generation!=w->write_generation || w->verified_writer!=1u ||
        w->resume<w->start || w->resume<w->published ||
        !(w->kind==1 ? w->written_word==w->watched_word :
          w->kind==2 && w->written_word!=w->watched_word)) return 0;
    const uint64_t ready = w->published > w->start ? w->published : w->start;
    *producer=ready-w->start;
    *wake=w->resume-ready;
    return 1;
}
