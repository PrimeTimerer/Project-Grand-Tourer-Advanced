/* Guarded, read-only 0x14480 input reuse sample. No draw or output substitution.
 * A slot is a candidate, never evidence of the same car or the same frame. */
#pragma once
#include "gt6_carkeep_0222.h"
#include <stdio.h>
enum { CK225_N = 512, CK225_SLOTS = 8 };
typedef struct {
    uint32_t n, stride;
    uint8_t data[CK225_N * 16], matrix[64];
} ck225_slot;
typedef struct {
    gt6_ck_cache_t parity;
    ck225_slot slots[CK225_SLOTS];
    uint64_t valid, rejected, equal, changed_view, bytes, equal_bytes;
} ck225_probe;

static inline int ck225_observe(ck225_probe* p, int mode, const uint8_t* ls, uint32_t addr,
                                 uint32_t stride, uint32_t n, const void* matrix)
{
    if (mode != GT6_CK_MODE_PARITY) return 0;
    const uint32_t a = addr & 0x3ffffu;
    if (!ls || !matrix || !n || n > CK225_N || stride < 16u || stride > 4096u ||
        (uint64_t)a + (uint64_t)(n + 2u) * stride + 16u > 0x40000u) {
        ++p->rejected;
        return 0;
    }
    uint8_t local[CK225_N * 16];
    for (uint32_t i = 0; i < n; ++i)
        memcpy(local + 16u*i, ls + ((a + i*stride) & 0x3fff0u), 16u);
    /* Use the first vertex to find candidates. Check every byte on a candidate
     * even when the same LS address or prefix has since been reused. */
    const uint64_t key = gt6_ck_hash_bytes(local,16u,((uint64_t)stride << 32) | n);
    ck225_slot* s = &p->slots[key & (CK225_SLOTS-1u)];
    const uint32_t size = 16u*n;
    ++p->valid;
    p->bytes += size;
    int equal = 0;
    if (s->n == n && s->stride == stride) {
        equal = gt6_ck_parity_compare(&p->parity, local, s->data, size);
        if (equal) {
            ++p->equal;
            p->equal_bytes += size;
            if (memcmp(matrix,s->matrix,64u)) ++p->changed_view;
        }
    }
    memcpy(s->data,local,size);
    memcpy(s->matrix,matrix,64u);
    s->n = n;
    s->stride = stride;
    return equal;
}
