/* gt6_carkeep_0222.h - Persistent VRAM Car-Batch Cache for GT6 PC port (Phase 2).
 *
 * Adapts gt5-recomp's GT5_CAR_KEEP (native_carkeep.h) design to GT6's SmoothMesh
 * car vertex/cull job (jobmod_9039b3cc346b_e0030, image 249, 0x13D20):
 *   - 2nd-hit promotion prevents 1-frame transient geometry from polluting the slab.
 *   - SmoothMesh LOD divisor `y` is quantized: y <= 1.0f (GT6_SMOOTH_LOD=full)
 *     maps to exact bucket 0 for 100% cache-hit stability; y > 1.0f maps to
 *     log2 buckets 1..15 so small frame-to-frame distance drift never thrashes.
 *   - Persistent guest-aligned VRAM range [kept_base_ea, kept_base_ea + kept_size)
 *     exposes O(1) gt6_ck_is_kept_ea() so GetWriteWatch / dirty-bitmap scanners
 *     can exclude immutable kept geometry.
 *   - Pure ASCII, C11 and C++17 compatible, zero warnings under /W4 /WX.
 *
 * Environment controls:
 *   GT6_CAR_KEEP_0222 = 0 (OFF, default until live golden-replay verified)
 *                     | 1 (ON, active cache)
 *                     | 2 (SHADOW/PARITY, run both SPU and cache, count mismatches)
 *   GT6_CAR_KEEP_MB   = 32..512 (default 256)
 */
#ifndef GT6_CARKEEP_0222_H
#define GT6_CARKEEP_0222_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef GT6_CK_RSX_KEPT_FACING
#define GT6_CK_RSX_KEPT_FACING 0x80000000u
#endif

#define GT6_CK_DEFAULT_MB       256u
#define GT6_CK_MIN_MB           32u
#define GT6_CK_MAX_MB           512u
#define GT6_CK_ALIGN            128u
#define GT6_CK_TABLE_DEFAULT    32768u /* power of two; handles 16 cars x 1024+ batches */

typedef enum gt6_ck_mode_t {
    GT6_CK_MODE_OFF    = 0,
    GT6_CK_MODE_ON     = 1,
    GT6_CK_MODE_PARITY = 2
} gt6_ck_mode_t;

typedef enum gt6_ck_bbox_result_t {
    GT6_CK_SKIP         = 0,
    GT6_CK_DRAW_KEPT    = 1,
    GT6_CK_FALLBACK_SPU = 2
} gt6_ck_bbox_result_t;

typedef enum gt6_ck_entry_state_t {
    GT6_CK_ENTRY_EMPTY = 0,
    GT6_CK_ENTRY_SEEN  = 1,
    GT6_CK_ENTRY_KEPT  = 2
} gt6_ck_entry_state_t;

typedef struct gt6_ck_key128_t {
    uint64_t lo;
    uint64_t hi;
} gt6_ck_key128_t;

/* Exact input/output mirror of jobmod_9039b3cc346b_e0030 (image 249, 0x13D20).
 * Caller at LS 0x7B60 consumes r3_result_ls (output index buffer end, grown down
 * by 6 bytes per kept triangle). */
typedef struct gt6_ck_9039_desc_t {
    uint32_t r3_out_end_ls;
    uint32_t r5_verts_ls;
    uint32_t r8_groups;
    uint32_t bit_pos;       /* r4 * 8 + r7 */
    uint32_t r6_offsets_ls; /* 12 per-index bit offsets; [1]=width w, [12]=group bits */
    float    lod_y;         /* SmoothMesh divisor (0x016D1340 / Q+0x344) */
    uint32_t r3_result_ls;
    uint32_t kept_vb_ea;
    uint32_t kept_ib_ea;
    uint32_t kept_idx_count;
    uint32_t kept_facing_flags; /* includes GT6_CK_RSX_KEPT_FACING when GPU-culled */
} gt6_ck_9039_desc_t;

typedef struct gt6_ck_entry_t {
    gt6_ck_key128_t key;
    uint32_t        vb_ea;
    uint32_t        ib_ea;
    uint32_t        idx_count;
    uint32_t        size_bytes;
    uint32_t        facing_flags;
    uint32_t        epoch;
    uint8_t         state;      /* gt6_ck_entry_state_t */
    uint8_t         lod_bucket;
    uint8_t         reserved[2];
} gt6_ck_entry_t;

typedef struct gt6_ck_stats_t {
    uint64_t hits;
    uint64_t misses;
    uint64_t promotions;
    uint64_t skips_frustum;
    uint64_t fallbacks_near;
    uint64_t evictions;
    uint64_t parity_checks;
    uint64_t parity_mismatches;
    uint64_t bytes_used;
} gt6_ck_stats_t;

typedef struct gt6_ck_cache_t {
    gt6_ck_entry_t* table;
    uint32_t        table_cap;   /* power of two */
    uint32_t        table_mask;
    uint32_t        kept_base_ea;
    uint32_t        kept_size;   /* bytes */
    uint32_t        slab_offset; /* next free offset */
    uint32_t        epoch;       /* incremented on slab wrap/eviction */
    int             mode;        /* gt6_ck_mode_t */
    gt6_ck_stats_t  stats;
} gt6_ck_cache_t;

#if defined(__clang__) || defined(__GNUC__)
#define GT6_CK_INC(p)       __atomic_fetch_add((p), 1ULL, __ATOMIC_RELAXED)
#define GT6_CK_ADD(p, v)    __atomic_fetch_add((p), (uint64_t)(v), __ATOMIC_RELAXED)
#define GT6_CK_STORE(p, v)  __atomic_store_n((p), (uint64_t)(v), __ATOMIC_RELAXED)
#define GT6_CK_LOAD(p)      __atomic_load_n((p), __ATOMIC_RELAXED)
#else
#define GT6_CK_INC(p)       (++(*(p)))
#define GT6_CK_ADD(p, v)    ((*(p)) += (uint64_t)(v))
#define GT6_CK_STORE(p, v)  ((*(p)) = (uint64_t)(v))
#define GT6_CK_LOAD(p)      (*(p))
#endif

static inline int gt6_ck_mode_from_env(void)
{
    const char* e = getenv("GT6_CAR_KEEP_0222");
    if (!e || !e[0]) return GT6_CK_MODE_OFF;
    if (e[0] == '1' && e[1] == '\0') return GT6_CK_MODE_ON;
    if (e[0] == '2' && e[1] == '\0') return GT6_CK_MODE_PARITY;
    return GT6_CK_MODE_OFF;
}

static inline uint32_t gt6_ck_mb_from_env(void)
{
    const char* e = getenv("GT6_CAR_KEEP_MB");
    if (!e || !e[0]) return GT6_CK_DEFAULT_MB;
    long v = strtol(e, NULL, 10);
    if (v < (long)GT6_CK_MIN_MB) return GT6_CK_MIN_MB;
    if (v > (long)GT6_CK_MAX_MB) return GT6_CK_MAX_MB;
    return (uint32_t)v;
}

static inline uint64_t gt6_ck_mix64(uint64_t x)
{
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

static inline uint64_t gt6_ck_hash_bytes(const void* data, size_t len, uint64_t seed)
{
    const uint8_t* p = (const uint8_t*)data;
    uint64_t h = gt6_ck_mix64(seed ^ (uint64_t)len);
    size_t i = 0;
    while (i + 8u <= len) {
        uint64_t w;
        memcpy(&w, p + i, 8u);
        h = gt6_ck_mix64(h ^ w);
        i += 8u;
    }
    if (i < len) {
        uint64_t tail = 0;
        memcpy(&tail, p + i, len - i);
        h = gt6_ck_mix64(h ^ tail);
    }
    return h;
}

/* SmoothMesh LOD divisor quantizer:
 *   - !isfinite(y) or y <= 1.0f -> bucket 0 (GT6_SMOOTH_LOD=full stability)
 *   - y > 1.0f -> log2 bucket 1..15 extracted from IEEE-754 exponent bits. */
static inline uint8_t gt6_ck_lod_bucket(float y)
{
    if (!isfinite(y) || y <= 1.0f) return 0u;
    uint32_t bits = 0;
    memcpy(&bits, &y, 4u);
    int exp = (int)((bits >> 23) & 0xFFu) - 127;
    if (exp < 0) return 0u;
    int bucket = 1 + exp;
    if (bucket > 15) bucket = 15;
    return (uint8_t)bucket;
}

static inline gt6_ck_key128_t gt6_ck_make_key(uint32_t program_id,
                                              uint32_t attr_sig,
                                              uint32_t car_data_ea,
                                              uint64_t car_data_hash,
                                              uint64_t pose_hash,
                                              uint8_t  lod_bucket)
{
    gt6_ck_key128_t k;
    uint64_t a = ((uint64_t)program_id << 32) | (uint64_t)attr_sig;
    uint64_t b = ((uint64_t)car_data_ea << 8) | (uint64_t)lod_bucket;
    k.lo = gt6_ck_mix64(a ^ car_data_hash);
    k.hi = gt6_ck_mix64(b ^ pose_hash ^ (k.lo >> 17));
    k.lo ^= gt6_ck_mix64(k.hi ^ a);
    return k;
}

static inline int gt6_ck_key_eq(gt6_ck_key128_t a, gt6_ck_key128_t b)
{
    return a.lo == b.lo && a.hi == b.hi;
}

static inline int gt6_ck_is_kept_ea(const gt6_ck_cache_t* ck, uint32_t ea, uint32_t len)
{
    if (!ck || len == 0u || ck->kept_size == 0u) return 0;
    if (ea < ck->kept_base_ea) return 0;
    uint64_t rel = (uint64_t)(ea - ck->kept_base_ea);
    return (rel + (uint64_t)len) <= (uint64_t)ck->kept_size;
}

static inline gt6_ck_bbox_result_t gt6_ck_classify_bbox(float z_min,
                                                        float z_max,
                                                        float near_z,
                                                        float far_z,
                                                        uint32_t outside_planes_mask)
{
    if (outside_planes_mask != 0u || z_max < near_z || z_min > far_z)
        return GT6_CK_SKIP;
    if (z_min < near_z && z_max >= near_z)
        return GT6_CK_FALLBACK_SPU;
    return GT6_CK_DRAW_KEPT;
}

static inline int gt6_ck_init(gt6_ck_cache_t* ck,
                              uint32_t kept_base_ea,
                              uint32_t kept_size_bytes,
                              uint32_t table_cap,
                              int mode)
{
    if (!ck) return 0;
    memset(ck, 0, sizeof(*ck));
    if (table_cap == 0u) table_cap = GT6_CK_TABLE_DEFAULT;
    /* Round up to power of two if needed. */
    uint32_t cap = 64u;
    while (cap < table_cap && cap < (1u << 24)) cap <<= 1;
    ck->table = (gt6_ck_entry_t*)calloc(cap, sizeof(gt6_ck_entry_t));
    if (!ck->table) return 0;
    ck->table_cap = cap;
    ck->table_mask = cap - 1u;
    ck->kept_base_ea = kept_base_ea;
    ck->kept_size = kept_size_bytes;
    ck->slab_offset = 0u;
    ck->epoch = 1u;
    ck->mode = mode;
    return 1;
}

static inline void gt6_ck_destroy(gt6_ck_cache_t* ck)
{
    if (!ck) return;
    free(ck->table);
    ck->table = NULL;
    ck->table_cap = 0u;
    ck->table_mask = 0u;
}

static inline void gt6_ck_reset_epoch(gt6_ck_cache_t* ck)
{
    memset(ck->table, 0, (size_t)ck->table_cap * sizeof(gt6_ck_entry_t));
    ck->slab_offset = 0u;
    ck->epoch++;
    if (ck->epoch == 0u) ck->epoch = 1u;
    GT6_CK_STORE(&ck->stats.bytes_used, 0u);
    GT6_CK_INC(&ck->stats.evictions);
}

static inline gt6_ck_entry_t* gt6_ck_find_slot(gt6_ck_cache_t* ck,
                                               gt6_ck_key128_t key,
                                               int* out_found)
{
    uint32_t idx = (uint32_t)(key.lo) & ck->table_mask;
    gt6_ck_entry_t* first_empty = NULL;
    for (uint32_t probe = 0; probe < ck->table_cap; ++probe) {
        gt6_ck_entry_t* e = &ck->table[(idx + probe) & ck->table_mask];
        if (e->state == GT6_CK_ENTRY_EMPTY || e->epoch != ck->epoch) {
            if (!first_empty) first_empty = e;
            break;
        }
        if (gt6_ck_key_eq(e->key, key)) {
            if (out_found) *out_found = 1;
            return e;
        }
    }
    if (out_found) *out_found = 0;
    return first_empty;
}

/* Lookup a key:
 *   - Returns KEPT entry (and increments hits) if promoted.
 *   - On 1st sight: records SEEN entry (does NOT allocate slab), increments misses.
 *   - On 2nd sight (SEEN): returns NULL with *out_should_promote = 1 so caller
 *     can invoke gt6_ck_promote() after producing the vertex/index batch. */
static inline const gt6_ck_entry_t* gt6_ck_lookup(gt6_ck_cache_t* ck,
                                                  gt6_ck_key128_t key,
                                                  uint8_t lod_bucket,
                                                  int* out_should_promote)
{
    if (out_should_promote) *out_should_promote = 0;
    if (!ck || !ck->table || ck->mode == GT6_CK_MODE_OFF) return NULL;

    int found = 0;
    gt6_ck_entry_t* e = gt6_ck_find_slot(ck, key, &found);
    if (found && e) {
        if (e->state == GT6_CK_ENTRY_KEPT) {
            GT6_CK_INC(&ck->stats.hits);
            return e;
        }
        if (e->state == GT6_CK_ENTRY_SEEN) {
            GT6_CK_INC(&ck->stats.misses);
            if (out_should_promote) *out_should_promote = 1;
            return NULL;
        }
    }

    GT6_CK_INC(&ck->stats.misses);
    if (!e) {
        gt6_ck_reset_epoch(ck);
        e = gt6_ck_find_slot(ck, key, &found);
    }
    if (e) {
        memset(e, 0, sizeof(*e));
        e->key = key;
        e->epoch = ck->epoch;
        e->state = GT6_CK_ENTRY_SEEN;
        e->lod_bucket = lod_bucket;
    }
    return NULL;
}

static inline uint32_t gt6_ck_align_up(uint32_t v, uint32_t align)
{
    return (v + (align - 1u)) & ~(align - 1u);
}

/* Promote a seen batch into the persistent VRAM slab.
 * Returns pointer to the promoted entry, or NULL if size exceeds slab. */
static inline const gt6_ck_entry_t* gt6_ck_promote(gt6_ck_cache_t* ck,
                                                   gt6_ck_key128_t key,
                                                   uint8_t lod_bucket,
                                                   uint32_t vb_size,
                                                   uint32_t ib_size,
                                                   uint32_t idx_count,
                                                   uint32_t facing_flags)
{
    if (!ck || !ck->table || ck->mode == GT6_CK_MODE_OFF) return NULL;
    uint32_t vb_aligned = gt6_ck_align_up(vb_size, GT6_CK_ALIGN);
    uint32_t total = gt6_ck_align_up(vb_aligned + ib_size, GT6_CK_ALIGN);
    if (total == 0u || total > ck->kept_size) return NULL;

    if (ck->slab_offset + total > ck->kept_size)
        gt6_ck_reset_epoch(ck);

    int found = 0;
    gt6_ck_entry_t* e = gt6_ck_find_slot(ck, key, &found);
    if (!e) {
        gt6_ck_reset_epoch(ck);
        e = gt6_ck_find_slot(ck, key, &found);
        if (!e) return NULL;
    }

    uint32_t base = ck->kept_base_ea + ck->slab_offset;
    ck->slab_offset += total;
    GT6_CK_ADD(&ck->stats.bytes_used, total);
    GT6_CK_INC(&ck->stats.promotions);

    e->key = key;
    e->vb_ea = base;
    e->ib_ea = base + vb_aligned;
    e->idx_count = idx_count;
    e->size_bytes = total;
    e->facing_flags = facing_flags | GT6_CK_RSX_KEPT_FACING;
    e->epoch = ck->epoch;
    e->state = GT6_CK_ENTRY_KEPT;
    e->lod_bucket = lod_bucket;
    return e;
}

static inline int gt6_ck_parity_compare(gt6_ck_cache_t* ck,
                                        const void* spu_buf,
                                        const void* kept_buf,
                                        size_t len)
{
    if (!ck) return 0;
    GT6_CK_INC(&ck->stats.parity_checks);
    if (!spu_buf || !kept_buf || memcmp(spu_buf, kept_buf, len) != 0) {
        GT6_CK_INC(&ck->stats.parity_mismatches);
        return 0;
    }
    return 1;
}

static inline void gt6_ck_note_skip(gt6_ck_cache_t* ck)
{
    if (ck) GT6_CK_INC(&ck->stats.skips_frustum);
}

static inline void gt6_ck_note_fallback_near(gt6_ck_cache_t* ck)
{
    if (ck) GT6_CK_INC(&ck->stats.fallbacks_near);
}

#ifdef __cplusplus
}
#endif

#endif /* GT6_CARKEEP_0222_H */
