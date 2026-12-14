/* Two complete interpolation leaves. The hook owns SPU_RET and preserves the
 * original path on every refusal. Q words in the LS are big-endian per dword. */
#include "spu_context.h"
#include "spu_helpers.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__AVX2__) && defined(__FMA__) && defined(SPU_MXCSR_RZFZ) && \
    defined(SPU_DIRECT_TAILCALLS) && SPU_DIRECT_TAILCALLS && !defined(SPU_SCALAR_HELPERS)
#include <immintrin.h>
#ifndef GT6_SM_UNROLL
#define GT6_SM_UNROLL 2
#endif

typedef struct {
    uint64_t native, fallback, verts, attrs, count[5], stride[5];
} sm_stats;
static sm_stats sm_counts[2];
static int sm_mode = -1;

#define SM_GET(x) ((unsigned long long)__atomic_load_n(&(x), __ATOMIC_RELAXED))
static void sm_report(void)
{
    for (int i = 0; i != 2; ++i) {
        const sm_stats* p = &sm_counts[i];
        fprintf(stderr, "[smoothmesh-native] pc=%s native_calls=%llu fallback_calls=%llu total_verts=%llu "
            "total_attr_vecs=%llu N[1-4/5-16/17-64/65-256/>256]=%llu/%llu/%llu/%llu/%llu "
            "S[32/48/64/96/other]=%llu/%llu/%llu/%llu/%llu\n",
            i ? "11698" : "11590", SM_GET(p->native), SM_GET(p->fallback), SM_GET(p->verts),
            SM_GET(p->attrs), SM_GET(p->count[0]), SM_GET(p->count[1]), SM_GET(p->count[2]),
            SM_GET(p->count[3]), SM_GET(p->count[4]), SM_GET(p->stride[0]), SM_GET(p->stride[1]),
            SM_GET(p->stride[2]), SM_GET(p->stride[3]), SM_GET(p->stride[4]));
    }
}
#undef SM_GET
static int sm_options(void)
{
    int mode = __atomic_load_n(&sm_mode, __ATOMIC_ACQUIRE);
    if (mode >= 0) return mode;
    const char* enable = getenv("GT6_NATIVE_SMOOTHMESH");
    const char* stats = getenv("GT6_SMOOTHMESH_STATS");
    const int value = (!enable || strcmp(enable, "0") != 0) | ((stats && !strcmp(stats, "1")) << 1);
    if (!__atomic_compare_exchange_n(&sm_mode, &mode, value, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return mode;
    if (value & 2) atexit(sm_report);
    return value;
}
static __attribute__((noinline)) void sm_record(int quad, int ok, uint32_t n, uint32_t s)
{
    sm_stats* p = &sm_counts[quad];
    if (!ok) {
        __atomic_fetch_add(&p->fallback, 1, __ATOMIC_RELAXED);
        return;
    }
    __atomic_fetch_add(&p->native, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&p->verts, n, __ATOMIC_RELAXED);
    __atomic_fetch_add(&p->attrs, n * (s / 16 - 1), __ATOMIC_RELAXED);
    __atomic_fetch_add(&p->count[(n>4)+(n>16)+(n>64)+(n>256)], 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&p->stride[s==32?0:s==48?1:s==64?2:s==96?3:4], 1, __ATOMIC_RELAXED);
}

static inline int sm_safe(const spu_context* ctx, int quad, uint32_t b, uint32_t n, uint32_t s)
{
    if (!spu__x8_rz() || (_mm_getcsr() & 0xffc0u) != SPU_MXCSR_RZFZ ||
        g_spu_ls_rdiag || g_spu_ls_wdiag || !ctx->ls || g_spu_direct <= 0 ||
        !ctx->steps || (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
        ctx->irq_frame) return 0;
#define SM_HINT(pc) g_spu_stack_reset_hint[((pc) >> 2) & 1023u]
    if (quad ? (SM_HINT(0x11698) || SM_HINT(0x116C0) || SM_HINT(0x11738) ||
                SM_HINT(0x11750) || SM_HINT(0x117A8)) :
               (SM_HINT(0x11590) || SM_HINT(0x115C0) || SM_HINT(0x11628) || SM_HINT(0x11690)))
        return 0;
#undef SM_HINT
    /* The last preload is the header of vertex (n-1)+3. Check in wide
     * arithmetic before any address is added to ls, even for one vertex. */
    if (!n || n > 65536u || s < 32u || s > 4096u || (s & 15u) ||
        (uint64_t)b + (uint64_t)(n + 2u) * s + 16u > SPU_LS_SIZE) return 0;
    const uint32_t end = b + n * s;
    for (int i = 0; i < 3 + quad; ++i) {
        const uint32_t p = ctx->gpr[6]._u32[i];
        if (p > SPU_LS_SIZE - s || (p + 16 < end && p + s > (b & ~15u))) return 0;
    }
    for (uint32_t page = (b + 16) >> SPU_CODE_PAGE_SHIFT; page <= (end - 1) >> SPU_CODE_PAGE_SHIFT; ++page)
        if (ctx->resident_code_pages[page >> 6] & (UINT64_C(1) << (page & 63))) return 0;
    return 1;
}

static inline __m128i sm_swap(__m128i v)
{
    return _mm_shuffle_epi8(v, _mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12));
}
static inline u128 sm_load(const uint8_t* p)
{
    return spu__x8_st(sm_swap(_mm_loadu_si128((const __m128i*)p)));
}
static inline void sm_save(uint8_t* p, u128 v)
{
    _mm_storeu_si128((__m128i*)p, sm_swap(spu__x8_ld(v)));
}
static inline u128 sm_weight(u128 v, int lane)
{
    return spu__x8_st(_mm_set1_epi32((int)v._u32[lane]));
}
typedef struct { u128 a, b, c, d, da, dc; } sm_attr;
static __attribute__((noinline)) u128 sm_exact(const sm_attr* v, u128 w, int quad)
{
    const u128 x = sm_weight(w, 0), y = sm_weight(w, 1);
    if (quad) {
        const u128 l = spu_fma(v->da, x, v->a);
        const u128 h = spu_fma(v->dc, x, v->d);
        return spu_fma(spu_fs(h, l), y, l);
    }
    const u128 ax = spu_fm(v->a, x);
    return spu_fma(v->c, sm_weight(w, 2), spu_fma(v->b, y, ax));
}

static inline __m256 sm_dup(u128 x)
{
    return _mm256_castsi256_ps(_mm256_broadcastsi128_si256(spu__x8_ld(x)));
}
static inline __m256i sm_abs(__m256 x)
{
    return _mm256_and_si256(_mm256_castps_si256(x), _mm256_set1_epi32(0x7fffffff));
}
/* Reject extended encodings, FLT_MAX and nonzero subnormals. Exact
 * helpers handle the affected pair; the native leaf never bails mid-store. */
static inline __m256i sm_bad(__m256 x)
{
    const __m256i m = sm_abs(x);
    const __m256i tiny = _mm256_and_si256(_mm256_cmpgt_epi32(_mm256_set1_epi32(0x800000), m),
                                         _mm256_cmpgt_epi32(m, _mm256_setzero_si256()));
    return _mm256_or_si256(tiny, _mm256_cmpgt_epi32(m, _mm256_set1_epi32(0x7f7ffffe)));
}
static inline int sm_any(__m256i mask)
{
    return _mm256_movemask_ps(_mm256_castsi256_ps(mask)) != 0;
}
static inline __m256 sm_pos0(__m256 x)
{
    const __m256i bits = _mm256_castps_si256(x);
    return _mm256_castsi256_ps(_mm256_andnot_si256(_mm256_cmpeq_epi32(bits, _mm256_set1_epi32(INT32_MIN)), bits));
}

static inline void sm_pair(const sm_attr* v, uint8_t* p, uint32_t s, uint32_t k, int quad)
{
    const u128 w0 = sm_load(p), w1 = sm_load(p+s);
    const __m256 w = _mm256_castsi256_ps(_mm256_set_m128i(spu__x8_ld(w1), spu__x8_ld(w0)));
    const __m256 x = _mm256_permute_ps(w, 0x00), y = _mm256_permute_ps(w, 0x55);
    __m256 a, b, result;
    __m256i peak;
    if (__builtin_expect(sm_any(sm_bad(w)), 0)) goto exact;
    if (quad) {
        a = _mm256_fmadd_ps(sm_dup(v->da), x, sm_dup(v->a));
        b = _mm256_fmadd_ps(sm_dup(v->dc), x, sm_dup(v->d));
        const __m256 d = _mm256_sub_ps(b, a);
        peak = _mm256_max_epi32(_mm256_max_epi32(sm_abs(a), sm_abs(b)), sm_abs(d));
        result = _mm256_fmadd_ps(d, y, a);
    } else {
        a = _mm256_mul_ps(sm_dup(v->a), x);
        b = _mm256_fmadd_ps(sm_dup(v->b), y, a);
        peak = _mm256_max_epi32(sm_abs(a), sm_abs(b));
        result = _mm256_fmadd_ps(sm_dup(v->c), _mm256_permute_ps(w, 0xaa), b);
    }
    /* RZ+FTZ makes overflow saturate at FLT_MAX and underflow zero. Only
     * the sign of exact zero can propagate, so clear it before publication. */
    peak = _mm256_max_epi32(peak, sm_abs(result));
    if (__builtin_expect(sm_any(_mm256_cmpgt_epi32(peak, _mm256_set1_epi32(0x7f7ffffe))), 0)) goto exact;
    result = sm_pos0(result);
    sm_save(p+k, spu__x8_st(_mm256_castsi256_si128(_mm256_castps_si256(result))));
    sm_save(p+s+k, spu__x8_st(_mm256_extracti128_si256(_mm256_castps_si256(result), 1)));
    return;
exact:
    sm_save(p+k, sm_exact(v, w0, quad));
    sm_save(p+s+k, sm_exact(v, w1, quad));
}

/* Reconstruct even the speculative pipeline registers of the final attribute.
 * Headers are immutable. The prologue reads vertex 0 and 1, the last
 * iteration leaves n, n+1 and n+2 in flight. Use all four address lanes. */
static void sm_exit_regs(spu_context* ctx, const sm_attr* v, const uint8_t* base,
                         uint32_t n, uint32_t s, int quad)
{
    u128* r = ctx->gpr;
    const u128 p = r[6], last = spu_ai(p, (int)s - 16);
    const u128 u = sm_load(base + n*s), next = sm_load(base + (n+1)*s);
    const u128 look = sm_load(base + (n+2)*s), first = sm_load(base), second = sm_load(base+s);
    const u128 final = sm_load(base+n*s-16);
    const u128 x0=sm_weight(first,0), x1=sm_weight(second,0);
    const u128 x=sm_weight(u,0), y=sm_weight(u,1), xn=sm_weight(next,0);
    u128 after, cursor;
    for (int i=0; i<4; ++i) {
        after._u32[i] = r[3]._u32[i] + r[4]._u32[i]*(n+2);
        cursor._u32[i] = r[3]._u32[i] + s-16 + r[4]._u32[i]*n;
    }
    r[33] = spu_a(r[3],r[4]);
    if (quad) {
        r[2]=next; r[6]=spu_fma(v->da,xn,v->a); r[7]=look;
        r[8]=spu_fma(v->da,x,v->a); r[9]=spu_ai(r[5],-(int)n);
        r[10]=cursor; r[11]=spu_ai(r[3],(int)s); r[12]=u; r[13]=first;
        r[14]=spu_fma(v->da,x0,v->a); r[16]=spu_ai(r[4],-(int)s);
        r[17]=v->a; r[18]=spu_ila(0x10203); r[19]=spu_il(0x04050607);
        r[20]=spu_ai(p,(int)s); r[21]=v->d; r[22]=v->da; r[23]=v->dc;
        r[24]=after; r[25]=spu_fs(spu_fma(v->dc,x,v->d),r[8]);
        r[26]=spu_fma(v->dc,xn,v->d); r[27]=final; r[28]=xn; r[29]=x1;
        r[30]=y; r[31]=spu_fma(v->dc,x0,v->d); r[32]=x0;
        r[34]=v->c; r[35]=v->b; r[36]=spu_rotqbyi(last,12);
        r[37]=spu_rotqbyi(last,8); r[38]=spu_rotqbyi(last,4);
    } else {
        r[2]=second; r[6]=spu_ai(r[5],-(int)n); r[7]=cursor;
        r[8]=spu_ai(r[3],(int)s); r[10]=next; r[11]=first; r[12]=look;
        r[14]=spu_ai(r[4],-(int)s); r[15]=spu_ila(0x10203);
        r[16]=spu_il(0x08090a0b); r[17]=spu_il(0x04050607); r[18]=spu_ai(p,(int)s);
        r[19]=v->a; r[20]=v->b; r[21]=v->c; r[22]=after; r[23]=sm_weight(u,2);
        r[24]=spu_fma(v->b,y,spu_fm(v->a,x)); r[25]=xn; r[26]=spu_fm(v->a,xn);
        r[27]=sm_weight(next,1); r[28]=final; r[29]=x1; r[30]=sm_weight(first,1);
        r[31]=x0; r[32]=spu_fm(v->a,x0);
        r[34]=spu_rotqbyi(last,4); r[35]=spu_rotqbyi(last,8);
    }
}

static inline __attribute__((always_inline)) int sm_run(spu_context* ctx, int quad)
{
    const int mode = sm_options();
    const uint32_t b=ctx->gpr[3]._u32[0], s=ctx->gpr[4]._u32[0], n=ctx->gpr[5]._u32[0];
    const int ok = (mode & 1) && sm_safe(ctx,quad,b,n,s);
    if (mode & 2) sm_record(quad,ok,n,s);
    if (!ok) return 0;
    { static volatile int told[2];
      if (!__atomic_exchange_n(&told[quad], 1, __ATOMIC_RELAXED))
          fprintf(stderr, "[smoothmesh-native] %s native: first call (N=%u S=%u interrupts %s)\n",
                  quad ? "11698" : "11590", n, s, ctx->int_enable ? "enabled" : "disabled"); }
    uint8_t* const base = ctx->ls + (b & ~15u);
    const uint32_t* src = ctx->gpr[6]._u32;
    sm_attr v = {0};
    for (uint32_t k=16; k<s; k+=16) {
        v.a=sm_load(ctx->ls+(src[0]&~15u)+k);
        v.b=sm_load(ctx->ls+(src[1]&~15u)+k);
        v.c=sm_load(ctx->ls+(src[2]&~15u)+k);
        __m256i bad = _mm256_or_si256(sm_bad(sm_dup(v.a)),sm_bad(sm_dup(v.b)));
        bad=_mm256_or_si256(bad,sm_bad(sm_dup(v.c)));
        if (quad) {
            v.d=sm_load(ctx->ls+(src[3]&~15u)+k);
            v.da=spu_fs(v.b,v.a);
            v.dc=spu_fs(v.c,v.d);
            bad=_mm256_or_si256(bad,sm_bad(sm_dup(v.d)));
            bad=_mm256_or_si256(bad,_mm256_or_si256(sm_bad(sm_dup(v.da)),sm_bad(sm_dup(v.dc))));
        }
        uint32_t j=0;
        if (!sm_any(bad)) {
#if GT6_SM_UNROLL == 4
            for (; j+3<n; j+=4) {
                sm_pair(&v,base+j*s,s,k,quad);
                sm_pair(&v,base+(j+2)*s,s,k,quad);
            }
#endif
            for (; j+1<n; j+=2) sm_pair(&v,base+j*s,s,k,quad);
        }
        for (; j<n; ++j) sm_save(base+j*s+k,sm_exact(&v,sm_load(base+j*s),quad));
    }
    sm_exit_regs(ctx,&v,base,n,s,quad);
    return 1;
}
int gt6_native_smoothmesh_11590(spu_context* ctx) { return sm_run(ctx,0); }
int gt6_native_smoothmesh_11698(spu_context* ctx) { return sm_run(ctx,1); }
#else
int gt6_native_smoothmesh_11590(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_11698(spu_context* ctx) { (void)ctx; return 0; }
#endif
