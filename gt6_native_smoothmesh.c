/* Interpolation leaves and guarded vertex loops. The hook owns SPU_RET and preserves the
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
static uint64_t sm_pack_calls[2];
static uint64_t sm_be38_calls[2];
static uint64_t sm_14480_calls[2];
static uint64_t sm_14480_exact;
static uint64_t sm_14480_n[5];
static uint64_t sm_c250_calls[2];
static uint64_t sm_11b30_calls[2];
static uint64_t sm_11b30_exact;
static uint64_t sm_11b30_n[5];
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
    fprintf(stderr,"[smoothmesh-native] pc=11C38 native_calls=%llu fallback_calls=%llu\n",
        SM_GET(sm_pack_calls[1]),SM_GET(sm_pack_calls[0]));
    fprintf(stderr,"[smoothmesh-native] pc=0BE38 native_calls=%llu fallback_calls=%llu\n",
        SM_GET(sm_be38_calls[1]),SM_GET(sm_be38_calls[0]));
    fprintf(stderr,"[smoothmesh-native] pc=14480 native_calls=%llu fallback_calls=%llu exact_slow=%llu "
        "N[1-4/5-16/17-64/65-256/>256]=%llu/%llu/%llu/%llu/%llu\n",
        SM_GET(sm_14480_calls[1]),SM_GET(sm_14480_calls[0]),SM_GET(sm_14480_exact),
        SM_GET(sm_14480_n[0]),SM_GET(sm_14480_n[1]),SM_GET(sm_14480_n[2]),
        SM_GET(sm_14480_n[3]),SM_GET(sm_14480_n[4]));
    fprintf(stderr,"[smoothmesh-native] pc=0C250 native_calls=%llu fallback_calls=%llu\n",
        SM_GET(sm_c250_calls[1]),SM_GET(sm_c250_calls[0]));
    fprintf(stderr,"[smoothmesh-native] pc=11B30 native_calls=%llu fallback_calls=%llu exact_slow=%llu "
        "N[1-4/5-16/17-64/65-256/>256]=%llu/%llu/%llu/%llu/%llu\n",
        SM_GET(sm_11b30_calls[1]),SM_GET(sm_11b30_calls[0]),SM_GET(sm_11b30_exact),
        SM_GET(sm_11b30_n[0]),SM_GET(sm_11b30_n[1]),SM_GET(sm_11b30_n[2]),
        SM_GET(sm_11b30_n[3]),SM_GET(sm_11b30_n[4]));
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

static inline int sm_ls_diag_on(void)
{
#if defined(SPU_NO_LS_DIAG) && SPU_NO_LS_DIAG
    return 0;
#else
    return g_spu_ls_rdiag || g_spu_ls_wdiag;
#endif
}

static inline int sm_safe(const spu_context* ctx, int quad, uint32_t b, uint32_t n, uint32_t s)
{
    if (!spu__x8_rz() || (_mm_getcsr() & 0xffc0u) != SPU_MXCSR_RZFZ ||
        sm_ls_diag_on() || !ctx->ls || g_spu_direct <= 0 ||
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

/* Both new entries are after their original prologues. Never speculate
 * across SPU_DIRECT. Each writes one aligned Q per vertex. */
static int sm_stream_ok(const spu_context* ctx, unsigned pc, uint32_t base, uint32_t n,
                        uint32_t s, unsigned ahead)
{
    if (!(sm_options() & 1) || !ctx->ls || g_spu_direct <= 0 || !ctx->steps ||
        (ctx->int_enable && (ctx->event_status & ctx->event_mask)) || ctx->irq_frame ||
        sm_ls_diag_on() || g_spu_stack_reset_hint[(pc >> 2) & 1023u] ||
        !spu__x8_rz() || (_mm_getcsr() & 0xffc0u) != SPU_MXCSR_RZFZ ||
        !n || n > SPU_LS_SIZE/16 || s < 16 || s > 4096 || ((s|base)&15) ||
        (uint64_t)base + (uint64_t)(n-1+ahead)*s + 16 > SPU_LS_SIZE) return 0;
    const unsigned last=(base+(n-1)*s) >> SPU_CODE_PAGE_SHIFT;
    for (unsigned i=base >> SPU_CODE_PAGE_SHIFT; i<=last; ++i)
        if (ctx->resident_code_pages[i>>6] & (UINT64_C(1)<<(i&63))) return 0;
    return 1;
}

static void sm_first(const spu_context* ctx, int which, unsigned n, unsigned s)
{
    static int seen[2];
    if (!__atomic_load_n(&seen[which],__ATOMIC_RELAXED) &&
        !__atomic_exchange_n(&seen[which],1,__ATOMIC_RELAXED))
        fprintf(stderr,"[smoothmesh-native] %s native: first call (N=%u S=%u interrupts %s)\n",
                which?"11548":"11298",n,s,ctx->int_enable?"enabled":"disabled");
}

/* The same lane test as spu__xr_inrange, reduced once per vertex.
 * Keep positive-zero normalization before every shuffle or estimate.
 * No LS or GPR publication until the check succeeds. */
static inline u128 sm_check(__m128 v, __m128i* peak)
{
    const __m128i b=_mm_castps_si128(v);
    *peak=_mm_max_epi32(*peak,_mm_and_si128(b,_mm_set1_epi32(INT32_MAX)));
    return spu__x8_st(b);
}
static inline u128 sm_positive_zero(u128 v)
{
    return spu__x8_st(spu__xr_pos0(spu__x8_ld(v)));
}

static inline __attribute__((always_inline)) int sm_normal_step(u128* g, u128 ahead, int exact)
{
    __m128i products=_mm_setzero_si128(), sums=products, fused=products;
#define SM_PS(v) _mm_castsi128_ps(spu__x8_ld(v))
#define SM_FMA(a,b,c) (exact ? spu_fma(a,b,c) : sm_check(_mm_fmadd_ps(SM_PS(a),SM_PS(b),SM_PS(c)),&fused))
#define SM_FNMS(a,b,c) (exact ? spu_fnms(a,b,c) : sm_check(_mm_fnmadd_ps(SM_PS(a),SM_PS(b),SM_PS(c)),&products))
#define SM_FM(a,b) (exact ? spu_fm(a,b) : sm_check(_mm_mul_ps(SM_PS(a),SM_PS(b)),&products))
#define SM_FS(a,b) (exact ? spu_fs(a,b) : sm_check(_mm_sub_ps(SM_PS(a),SM_PS(b)),&sums))
#define SM_FA(a,b) (exact ? spu_fa(a,b) : sm_check(_mm_add_ps(SM_PS(a),SM_PS(b)),&sums))
    /* Keep the software pipeline in guest order. g[] denotes an incoming
     * lane group, rN denotes a value produced during this iteration. */
    u128 r10 = SM_FMA(g[54], g[11], g[34]);
    u128 r65 = spu_shufb(g[72], g[72], g[14]);
    u128 r70 = SM_FMA(g[70], g[62], g[62]);
    u128 r3 = SM_FMA(g[63], g[2], g[64]);
    u128 r75 = spu_shufb(g[63], g[63], g[14]);
    u128 r73 = SM_FMA(g[29], g[11], g[12]);
    u128 r77 = SM_FM(r65, g[63]);
    u128 r12 = SM_FMA(g[47], g[11], g[31]);
    u128 r68 = SM_FS(g[53], g[4]);
    u128 r61 = SM_FMA(g[38], g[78], g[55]);
    r70 = sm_positive_zero(r70);
    u128 r74 = spu_shufb(r70, r70, g[20]);
    u128 r69 = SM_FMA(g[40], g[11], g[56]);
    u128 r76 = spu_shufb(r70, r70, g[22]);
    u128 r66 = SM_FMA(g[49], g[11], g[32]);
    u128 r71 = spu_shufb(r70, r70, g[15]);
    u128 r50 = SM_FNMS(g[72], r75, r77);
    u128 r67 = spu_shufb(r70, r70, g[17]);
    r65 = SM_FM(r73, r74);
    u128 r64 = SM_FM(g[60], r76);
    u128 r51 = SM_FMA(r68, g[11], g[4]);
    u128 r63 = SM_FM(r69, r71);
    u128 r62 = SM_FS(r66, g[8]);
    r61 = SM_FM(r61, r67);
    u128 r60 = SM_FM(r50, r50);
    r68 = SM_FS(r65, g[36]);
    u128 r59 = SM_FS(r64, r65);
    u128 r58 = SM_FS(g[37], r64);
    u128 r57 = SM_FS(r63, g[33]);
    u128 r56 = SM_FS(g[30], r61);
    u128 r55 = SM_FS(r61, r63);
    r60 = sm_positive_zero(r60);
    u128 r53 = spu_shufb(r60, r60, g[14]);
    r67 = SM_FMA(r68, g[11], g[36]);
    u128 r52 = spu_shufb(r60, r60, g[19]);
    r76 = SM_FMA(r59, g[11], r65);
    r58 = SM_FMA(r58, g[11], r64);
    r60 = SM_FA(r60, r53);
    r64 = SM_FMA(r57, g[11], g[33]);
    r59 = ahead;
    r65 = SM_FMA(r55, g[11], r63);
    r68 = SM_FMA(r56, g[11], r61);
    r69 = SM_FS(r76, r67);
    r70 = SM_FS(r12, r66);
    u128 r72 = SM_FS(r58, r76);
    r71 = SM_FA(r60, r52);
    r73 = SM_FS(r65, r64);
    r74 = SM_FS(g[4], r10);
    r75 = SM_FMA(r69, g[11], r67);
    r53 = SM_FS(r68, r65);
    r63 = SM_FMA(r72, g[11], r76);
    r66 = SM_FMA(r70, g[11], r66);
    r71 = sm_positive_zero(r71);
    r67 = spu_frsqest(r71);
    r68 = SM_FMA(r62, g[11], g[8]);
    r69 = SM_FMA(r73, g[11], r64);
    r73 = SM_FMA(r74, g[11], r10);
    u128 r2 = g[9];
    r72 = spu_fi(r71, r67);
    u128 r9 = spu_shufb(r59, r59, g[17]);
    u128 r6 = spu_ai(g[6], -1);
    r52 = SM_FMA(r53, g[11], r65);
    r74 = SM_FS(r63, r75);
    r70 = SM_FS(g[13], r9);
    r77 = SM_FS(r51, r73);
    r76 = SM_FS(r66, r68);
    u128 r8 = SM_FM(r72, r72);
    u128 r79 = SM_FS(r52, r69);
    r12 = g[11];
    u128 r4 = SM_FMA(r74, g[11], r75);
    r10 = SM_FM(r72, g[39]);
    r51 = SM_FS(r77, r74);
    r65 = SM_FMA(r77, r12, r73);
    u128 r11 = spu_shufb(r59, r59, g[15]);
    r66 = SM_FMA(r76, r12, r68);
    r56 = SM_FNMS(r71, r8, g[13]);
    r55 = SM_FS(r74, r79);
    r57 = SM_FS(r79, r76);
    r58 = SM_FMA(r79, r12, r69);
    r67 = SM_FMA(r51, r2, r74);
    r68 = SM_FS(r65, r4);
    u128 r78 = SM_FS(g[13], r11);
    r69 = SM_FMA(r56, r10, r72);
    r71 = SM_FMA(r55, r2, r79);
    r75 = SM_FMA(r57, r2, r76);
    r74 = SM_FS(r58, r66);
    r50 = sm_positive_zero(r50);
    r59 = spu_shufb(r50, r50, g[14]);
    r77 = SM_FS(r4, r58);
    r76 = SM_FMA(r68, r2, r4);
    r78 = sm_positive_zero(r78);
    r4 = spu_shufb(r11, r78, g[18]);
    r56 = SM_FM(g[26], r9);
    r79 = SM_FM(r59, r69);
    r70 = sm_positive_zero(r70);
    r50 = spu_shufb(r9, r70, g[16]);
    r12 = SM_FS(r67, r71);
    r51 = SM_FS(r71, r75);
    r10 = SM_FMA(r77, r2, r58);
    r73 = SM_FA(r4, r50);
    r69 = SM_FMA(r74, r2, r66);
    r79 = sm_positive_zero(r79);
    r8 = spu_cflts(r79, 142);
    u128 r44 = spu_a(g[44], g[5]);
    r50 = SM_FMA(r12, r2, r71);
    r77 = SM_FMA(r51, r2, r75);
    r55 = SM_FM(g[25], r9);
    r12 = SM_FS(r10, r69);
    r51 = SM_FS(r76, r10);
    r73 = sm_positive_zero(r73);
    r57 = spu_frest(r73);
    r53 = spu_rotma(r8, g[23]);
    r8 = SM_FMA(g[42], r11, g[35]);
    r4 = SM_FS(r50, r77);
    r62 = spu_fi(r73, r57);
    r52 = spu_and(r53, g[21]);
    r74 = SM_FMA(r51, r2, r10);
    r64 = SM_FMA(r12, r2, r69);
    r79 = spu_orx(r52);
    r71 = SM_FM(g[24], r70);
    r72 = SM_FMA(r4, r2, r77);
    r12 = SM_FM(g[27], r70);
    r53 = SM_FMA(g[45], r11, g[41]);
    r3 = sm_positive_zero(r3);
    r75 = spu_shufb(r3, r79, g[48]);
    r70 = SM_FNMS(r62, r73, g[13]);
    r63 = SM_FS(r74, r64);
    r4 = SM_FMA(g[46], r11, g[43]);
    r60 = SM_FMA(g[28], r78, r71);
    u128 r7 = spu_a(g[7], g[5]);
#undef SM_PS
#undef SM_FMA
#undef SM_FNMS
#undef SM_FM
#undef SM_FS
#undef SM_FA
    const __m128i peak=_mm_max_epi32(fused,_mm_max_epi32(products,sums));
    if (!exact && !spu__x8_all4(spu__xr_inrange(peak))) return 0;
    /* Carry only live values across the back edge. Complete the register
     * file on the final iteration, including all discarded pipeline stages. */
    g[2]=r2;
    g[4]=sm_positive_zero(r4);
    g[6]=r6;
    g[7]=r7;
    g[8]=sm_positive_zero(r8);
    g[9]=r9;
    g[11]=r11;
    g[12]=sm_positive_zero(r12);
    g[44]=r44;
    g[53]=sm_positive_zero(r53);
    g[55]=sm_positive_zero(r55);
    g[56]=sm_positive_zero(r56);
    g[60]=sm_positive_zero(r60);
    g[62]=r62;
    g[63]=sm_positive_zero(r63);
    g[64]=sm_positive_zero(r64);
    g[70]=sm_positive_zero(r70);
    g[72]=sm_positive_zero(r72);
    g[75]=r75;
    g[78]=r78;
    if (!r6._u32[0]) {
        g[3]=r3;
        g[10]=sm_positive_zero(r10);
        g[50]=sm_positive_zero(r50);
        g[51]=sm_positive_zero(r51);
        g[52]=r52;
        g[57]=r57;
        g[58]=sm_positive_zero(r58);
        g[59]=r59;
        g[61]=sm_positive_zero(r61);
        g[65]=sm_positive_zero(r65);
        g[66]=sm_positive_zero(r66);
        g[67]=sm_positive_zero(r67);
        g[68]=sm_positive_zero(r68);
        g[69]=sm_positive_zero(r69);
        g[71]=sm_positive_zero(r71);
        g[73]=r73;
        g[74]=sm_positive_zero(r74);
        g[76]=sm_positive_zero(r76);
        g[77]=sm_positive_zero(r77);
        g[79]=r79;
    }
    return 1;
}
static __attribute__((noinline)) void sm_normal_exact(u128* g, u128 ahead)
{
    (void)sm_normal_step(g,ahead,1);
}
int gt6_native_smoothmesh_11298(spu_context* ctx)
{
    u128* g=ctx->gpr;
    const uint32_t b=g[7]._u32[0], n=g[6]._u32[0], s=g[5]._u32[0];
    if (!sm_stream_ok(ctx,0x11298,b,n,s,2) || g[44]._u32[0]!=b+2*s) return 0;
    sm_first(ctx,0,n,s);
    for (unsigned i=0; i<n; ++i) {
        uint8_t* p=ctx->ls+b+i*s;
        const u128 ahead=sm_load(p+2*s);
        if (__builtin_expect(!sm_normal_step(g,ahead,0),0)) sm_normal_exact(g,ahead);
        sm_save(p,g[75]);
    }
    return 1;
}

static inline u128 sm_affine(const u128* g, u128 q)
{
    const u128 x=spu_fma(g[13],sm_weight(q,0),g[14]);
    const u128 y=spu_fma(g[15],sm_weight(q,1),x);
    return spu_fma(g[17],sm_weight(q,2),y);
}

static inline int sm_splat_mask(u128 v, unsigned value)
{
    return spu__x8_all4(_mm_cmpeq_epi32(spu__x8_ld(v),_mm_set1_epi32((int)value)));
}

int gt6_native_smoothmesh_11548(spu_context* ctx)
{
    u128* g=ctx->gpr;
    const uint32_t s=g[8]._u32[0], bytes=g[18]._u32[0], src3=g[25]._u32[0];
    if (!s || bytes%s || bytes/s<2 || src3<3ull*s || g[19]._u32[0]>SPU_LS_SIZE) return 0;
    const uint32_t b=src3-3*s, dst=(g[19]._u32[0]+s)&~15u, n=bytes/s;
    /* Destination must be a single Q within the same record. The shuffles
     * in the prologue broadcast x/y/z. Validate these for direct re-entry. */
    if (!sm_stream_ok(ctx,0x11548,b,n,s,3) || dst<b || dst-b>s-16 ||
        !sm_splat_mask(g[16],0x00010203) || !sm_splat_mask(g[12],0x04050607) ||
        !sm_splat_mask(g[20],0x08090a0b) || !sm_splat_mask(g[27],g[4]._u32[0])) return 0;
    const uint8_t* src=ctx->ls+b;
    const u128 third=sm_load(src+2*s);
    if (memcmp(&third,&g[4],sizeof third)) return 0;
    sm_first(ctx,1,n,s);
    uint8_t* d=ctx->ls+dst;
    sm_save(d,spu_shufb(g[23],g[28],g[6]));
    u128 last=spu_shufb(sm_load(d+s),spu_fma(g[17],g[3],g[30]),g[6]);
    sm_save(d+s,last);
    unsigned i=2;
    for (; i+1<n; i+=2) {
        const u128 p=sm_load(src+i*s), q=sm_load(src+(i+1)*s);
        const __m256 pair=_mm256_castsi256_ps(_mm256_set_m128i(spu__x8_ld(q),spu__x8_ld(p)));
        const __m256 x=_mm256_fmadd_ps(sm_dup(g[13]),_mm256_permute_ps(pair,0),sm_dup(g[14]));
        const __m256 y=_mm256_fmadd_ps(sm_dup(g[15]),_mm256_permute_ps(pair,0x55),x);
        const __m256 z=_mm256_fmadd_ps(sm_dup(g[17]),_mm256_permute_ps(pair,0xaa),y);
        const __m256i peak=_mm256_max_epi32(sm_abs(z),_mm256_max_epi32(sm_abs(x),sm_abs(y)));
        u128 a,b2;
        if (__builtin_expect(sm_any(_mm256_cmpgt_epi32(peak,_mm256_set1_epi32(0x7f7ffffe))),0)) {
            a=sm_affine(g,p); b2=sm_affine(g,q);
        } else {
            const __m256i v=_mm256_castps_si256(sm_pos0(z));
            a=spu__x8_st(_mm256_castsi256_si128(v));
            b2=spu__x8_st(_mm256_extracti128_si256(v,1));
        }
        sm_save(d+i*s,spu_shufb(sm_load(d+i*s),a,g[6]));
        last=spu_shufb(sm_load(d+(i+1)*s),b2,g[6]);
        sm_save(d+(i+1)*s,last);
    }
    if (i<n) {
        last=spu_shufb(sm_load(d+i*s),sm_affine(g,sm_load(src+i*s)),g[6]);
        sm_save(d+i*s,last);
    }
    /* Rebuild the two pending affine stages and the complete vector cursors. */
    const u128 next=sm_load(src+bytes), after=sm_load(src+bytes+s);
    const u128 inc=spu__x8_st(_mm_mullo_epi32(spu__x8_ld(g[8]),_mm_set1_epi32((int)n)));
    g[2]=after; g[3]=sm_weight(after,2); g[4]=sm_load(src+bytes+2*s);
    g[5]=sm_weight(next,2); g[18]=spu_sf(inc,g[18]); g[19]=spu_a(g[19],inc);
    g[23]=sm_load(d+bytes); g[25]=spu_a(g[25],inc);
    g[27]=sm_weight(g[4],0); g[28]=sm_affine(g,next); g[29]=sm_weight(after,1);
    g[31]=spu_fma(g[13],sm_weight(after,0),g[14]); g[30]=spu_fma(g[15],g[29],g[31]);
    g[32]=last;
    return 1;
}

/* Entry 11C38 packs byte offsets and shift counts. The aligned-stack
 * controls are constructed by 11B30/11B58. Check the full controls,
 * since entry by an indirect branch need not have executed that path.
 * r14 comes from LS and remains an arbitrary SPU byte selector. */
static inline __m128i sm_same158(__m128i x, __m128i idx, __m128i fill)
{
    return _mm_or_si128(_mm_shuffle_epi8(x,idx),fill);
}
static inline int sm_pack_offsets(spu_context* ctx, int options)
{
    u128* const g=ctx->gpr;
    if (!(options&1) || !ctx->ls || !ctx->steps || g_spu_direct<=0 || ctx->irq_frame ||
        (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
        g_spu_stack_reset_hint[(0x11C38u>>2)&1023u] ||
        sm_ls_diag_on() || (g[1]._u32[0]&15u)) return 0;
#define R158(i) spu__x8_ld(g[i])
#define M158(i,mask) _mm_xor_si128(R158(i),spu__x8_ld(mask))
    const __m128i m0=_mm_or_si128(M158(11,spu_ilh(0x303)),M158(16,spu_cwd_pos(4)));
    const __m128i m1=_mm_or_si128(M158(22,spu_cwd_pos(8)),M158(28,spu_cwd_pos(12)));
    const __m128i m2=_mm_or_si128(M158(30,spu_cdd_pos(0)),M158(41,spu_cbd_pos(9)));
    const __m128i bad=_mm_or_si128(m0,_mm_or_si128(m1,m2));
    if (!_mm_testz_si128(bad,bad)) return 0;
#undef M158
    const __m128i index=_mm_xor_si128(R158(14),_mm_set1_epi8(3));
    const __m128i fill=spu__x8_ld(spu_shufb(spu_il(0),spu_il(0),g[14]));
    const __m128i a=R158(4), step=R158(21), base=R158(9);
    const __m128i b=_mm_add_epi32(a,step), twice=_mm_add_epi32(step,step);
    const __m128i c=_mm_add_epi32(a,twice), d=_mm_add_epi32(b,twice), e=_mm_add_epi32(c,twice);
#define OFFSET158(x) _mm_add_epi32(_mm_and_si128(x,_mm_set1_epi32(127)),base)
#define SHIFT158(x) _mm_srli_epi32(x,3)
#define LOW158(x) spu__x8_st(_mm_and_si128(x,_mm_set1_epi32(7)))
#define BYTE158(x) sm_same158(SHIFT158(x),index,fill)
    const __m128i u=OFFSET158(a), v=OFFSET158(b), w=OFFSET158(c), t=OFFSET158(d);
    const __m128i h=BYTE158(R158(39)), i=BYTE158(u), j=BYTE158(v), k=BYTE158(w);
    const __m128i p=_mm_unpacklo_epi32(R158(40),SHIFT158(a));

    g[36]=spu__x8_st(_mm_unpacklo_epi64(R158(36),p));
    const __m128i word1=_mm_blend_epi32(SHIFT158(b),_mm_shuffle_epi32(SHIFT158(c),0),2);
    g[22]=spu__x8_st(_mm_blend_epi32(word1,_mm_shuffle_epi32(SHIFT158(d),0),4));
    g[31]=spu__x8_st(_mm_blend_epi32(R158(23),R158(31),3));
    /* CBD inserts guest bytes 9..13. LS/GPR byte order within each
     * word maps those to host indices 10, 9, 8, 15 and 14. */
    const __m128i hi=_mm_unpacklo_epi8(R158(38),h);
    const __m128i lo=_mm_unpacklo_epi8(i,j);
    const __m128i bytes=_mm_unpacklo_epi16(hi,lo);
    const __m128i pair=_mm_unpacklo_epi32(bytes,k);
    const __m128i rotate=_mm_setr_epi8(-1,-1,-1,-1,-1,-1,-1,-1,2,1,0,-1,-1,-1,4,3);
    const __m128i mask=_mm_setr_epi8(0,0,0,0,0,0,0,0,-1,-1,-1,0,0,0,-1,-1);
    g[37]=spu__x8_st(_mm_blendv_epi8(R158(37),_mm_shuffle_epi8(pair,rotate),mask));
    g[43]=spu__x8_st(h); g[46]=spu__x8_st(i); g[48]=spu__x8_st(j); g[52]=spu__x8_st(k);
    g[44]=spu_rotqbyi(g[26],12);
    g[51]=spu__x8_st(_mm_shuffle_epi8(R158(32),_mm_setzero_si128()));
    g[53]=spu__x8_st(_mm_shuffle_epi8(R158(38),_mm_setzero_si128()));
    g[55]=spu__x8_st(_mm_shuffle_epi8(h,_mm_setzero_si128()));
    g[57]=spu__x8_st(_mm_shuffle_epi8(i,_mm_setzero_si128()));
    g[54]=spu_cbd_pos(13); g[50]=spu_cbd_pos(14);
    g[39]=LOW158(R158(39)); g[40]=LOW158(u); g[41]=LOW158(v);
    g[49]=LOW158(w); g[47]=LOW158(t); g[56]=spu__x8_st(SHIFT158(t));
    g[45]=spu__x8_st(BYTE158(t)); g[4]=spu__x8_st(SHIFT158(e)); g[9]=spu__x8_st(OFFSET158(e));
#undef BYTE158
#undef LOW158
#undef SHIFT158
#undef OFFSET158
#undef R158
    return 1;
}
int gt6_native_smoothmesh_11C38(spu_context* ctx)
{
    const int options=sm_options();
    const int done=sm_pack_offsets(ctx,options);
    if (options&2) __atomic_fetch_add(&sm_pack_calls[done],1,__ATOMIC_RELAXED);
    return done;
}

/* Entry 0BE38 evaluates 20 Catmull-Clark control points (X,Y,Z = 60 accumulators)
 * over r30 iterations. The SPU lift executes 39 LS writes to [r26, r26+0x270) inside
 * the loop; hoisting them out (guarded by full non-overlap checks) and pairing (X,Y)
 * and (Z_even,Z_odd) into 30 branchless 256-bit AVX2 FMAs with a single deferred
 * extended-range check preserves exact SPU RZ+FTZ+DAZ bits and falls back atomically
 * without mutating ctx on any edge case. */
static inline __m128i sm_be_load_i(const uint8_t* ls, uint32_t addr)
{
    return sm_swap(_mm_loadu_si128((const __m128i*)(ls + (addr & 0x3FFF0u))));
}
static inline __m128 sm_be_load_f(const uint8_t* ls, uint32_t addr)
{
    return _mm_castsi128_ps(sm_be_load_i(ls, addr));
}
static inline void sm_be_store_f(uint8_t* ls, uint32_t addr, __m128 v)
{
    _mm_storeu_si128((__m128i*)(ls + (addr & 0x3FFF0u)), sm_swap(_mm_castps_si128(v)));
}
static inline u128 sm_be_f2u(__m128 v) { return spu__x8_st(_mm_castps_si128(v)); }
static inline __m128 sm_be_u2f(u128 v) { return _mm_castsi128_ps(spu__x8_ld(v)); }

static inline int sm_patch_eval_0be38(spu_context* ctx, int options)
{
    u128* const g = ctx->gpr;
    uint8_t* const ls = ctx->ls;
    if (!(options & 1) || !spu__x8_rz() || (_mm_getcsr() & 0xffc0u) != SPU_MXCSR_RZFZ ||
        sm_ls_diag_on() || !ls || g_spu_direct <= 0 ||
        !ctx->steps || (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
        ctx->irq_frame || g_spu_stack_reset_hint[(0x0BE38u >> 2) & 1023u])
        return 0;

    const uint32_t n = g[30]._u32[0];
    if (!n || n > 64u) return 0;

    const __m128i exp32 = _mm_setr_epi32(0x00010203, 0x10111213, 0x04050607, 0x14151617);
    const __m128i exp38 = _mm_setr_epi32(0x08090a0b, 0x18191a1b, 0x0c0d0e0f, 0x1c1d1e1f);
    const __m128i exp33 = _mm_set1_epi32(0x00010203);
    const __m128i exp36 = _mm_set1_epi32(0x04050607);
    const __m128i exp35 = _mm_set1_epi32(0x08090a0b);
    const __m128i exp34 = _mm_set1_epi32(0x0c0d0e0f);
    const __m128i bad = _mm_or_si128(
        _mm_or_si128(_mm_xor_si128(spu__x8_ld(g[32]), exp32), _mm_xor_si128(spu__x8_ld(g[38]), exp38)),
        _mm_or_si128(
            _mm_or_si128(_mm_xor_si128(spu__x8_ld(g[33]), exp33), _mm_xor_si128(spu__x8_ld(g[36]), exp36)),
            _mm_or_si128(_mm_xor_si128(spu__x8_ld(g[35]), exp35), _mm_xor_si128(spu__x8_ld(g[34]), exp34))));
    if (!_mm_testz_si128(bad, bad)) return 0;

    const uint32_t out_raw = g[26]._u32[0];
    const uint32_t out_base = out_raw & 0x3FFF0u;
    if ((out_raw & 15u) || out_base > SPU_LS_SIZE - 0x3C0u) return 0;
    if (0x16250u >= out_base && 0x16250u < out_base + 0x3C0u) return 0;

    const uint32_t p105 = g[105]._u32[0] & 0x3FFF0u;
    for (uint32_t pg = out_base >> SPU_CODE_PAGE_SHIFT; pg <= (out_base + 0x3BFu) >> SPU_CODE_PAGE_SHIFT; ++pg)
        if (ctx->resident_code_pages[pg >> 6] & (UINT64_C(1) << (pg & 63))) return 0;
    {
        const uint32_t pg = p105 >> SPU_CODE_PAGE_SHIFT;
        if (ctx->resident_code_pages[pg >> 6] & (UINT64_C(1) << (pg & 63))) return 0;
    }

    const uint32_t r39_0 = g[39]._u32[0];
    const uint32_t r29_0 = g[29]._u32[0];
    const uint32_t r28_0 = g[28]._u32[0];
    const uint32_t r37_0 = g[37]._u32[0];
    if (n > 1u) {
        const uint32_t r39_a = r39_0 & 0x3FFF0u;
        const uint32_t r29_a = r29_0 & 0x3FFF0u;
        const uint32_t r28_a = r28_0 & 0x3FFF0u;
        const uint32_t span16 = n * 16u;
        const uint32_t span64 = n * 64u;
        if (r39_a > SPU_LS_SIZE - span16 || r29_a > SPU_LS_SIZE - span16 || r28_a > SPU_LS_SIZE - span64)
            return 0;
        if (r39_a < out_base + 0x270u && r39_a + span16 > out_base) return 0;
        if (r29_a < out_base + 0x270u && r29_a + span16 > out_base) return 0;
        if (r28_a < out_base + 0x270u && r28_a + span64 > out_base) return 0;
    }

    static const uint8_t reg_x[20] = {78,77,76,75, 74,73,72,71, 70,69,68,67, 66,96,95,94, 93,92,91,98};
    static const uint8_t reg_y[20] = {65,64,63,62, 61,60,59,58, 57,56,55,54, 53,90,89,88, 87,86,85,97};
    static const uint8_t reg_z[20] = {52,51,50,49, 48,47,46,45, 44,43,42,41, 40,84,83,82, 81,80,79,27};

    __m256 axy[20];
    __m256 azp[10];
    for (int k = 0; k < 20; ++k)
        axy[k] = _mm256_insertf128_ps(_mm256_castps128_ps256(sm_be_u2f(g[reg_x[k]])), sm_be_u2f(g[reg_y[k]]), 1);
    for (int j = 0; j < 10; ++j)
        azp[j] = _mm256_insertf128_ps(_mm256_castps128_ps256(sm_be_u2f(g[reg_z[2 * j]])), sm_be_u2f(g[reg_z[2 * j + 1]]), 1);

    const __m256i abs_mask = _mm256_set1_epi32(0x7FFFFFFF);
    const __m256i neg0     = _mm256_set1_epi32((int)0x80000000u);
    __m256i max_abs = _mm256_setzero_si256();

    u128 r31 = g[31];
    uint32_t p39 = r39_0, p29 = r29_0, p28 = r28_0;
    __m128 last_vx = _mm_setzero_ps(), last_vy = _mm_setzero_ps(), last_vz = _mm_setzero_ps();
    float last_w[20];
    u128 last_r15 = {0};

    for (uint32_t it = 0; it < n; ++it) {
        const uint32_t bits = r31._u32[0] & 15u;
        r31 = spu_rotqbii(r31, 4);

        const __m128i idx_v = sm_be_load_i(ls, p39);
        p39 += 16u;
        const __m128 w0 = sm_be_load_f(ls, p29);
        p29 += 16u;

        const uint32_t a0 = (r37_0 + (uint32_t)_mm_extract_epi32(idx_v, 0)) & 0x3FFF0u;
        const uint32_t a1 = (r37_0 + (uint32_t)_mm_extract_epi32(idx_v, 1)) & 0x3FFF0u;
        const uint32_t a2 = (r37_0 + (uint32_t)_mm_extract_epi32(idx_v, 2)) & 0x3FFF0u;
        const uint32_t a3 = (r37_0 + (uint32_t)_mm_extract_epi32(idx_v, 3)) & 0x3FFF0u;
        if (n > 1u && it > 0u) {
            if ((uint32_t)(a0 - out_base) < 0x270u || (uint32_t)(a1 - out_base) < 0x270u ||
                (uint32_t)(a2 - out_base) < 0x270u || (uint32_t)(a3 - out_base) < 0x270u)
                return 0;
        }

        const __m128 v0 = sm_be_load_f(ls, a0);
        const __m128 v2 = sm_be_load_f(ls, a2);
        const __m128 v1 = sm_be_load_f(ls, a1);
        const __m128 v3 = sm_be_load_f(ls, a3);

        const __m128 lo02 = _mm_unpacklo_ps(v0, v2);
        const __m128 lo13 = _mm_unpacklo_ps(v1, v3);
        const __m128 hi02 = _mm_unpackhi_ps(v0, v2);
        const __m128 hi13 = _mm_unpackhi_ps(v1, v3);
        const __m128 vx = _mm_unpacklo_ps(lo02, lo13);
        const __m128 vy = _mm_unpackhi_ps(lo02, lo13);
        const __m128 vz = _mm_unpacklo_ps(hi02, hi13);

        const uint32_t b0 = (bits >> 3) & 1u;
        const uint32_t b1 = (bits >> 2) & 1u;
        const uint32_t b2 = (bits >> 1) & 1u;
        const uint32_t b3 = bits & 1u;
        const uint32_t o1 = b0 * 16u;
        const uint32_t o2 = o1 + b1 * 16u;
        const uint32_t o3 = o2 + b2 * 16u;
        const uint32_t o4 = o3 + b3 * 16u;

        const __m128 w1 = b0 ? sm_be_load_f(ls, p28)      : _mm_setzero_ps();
        const __m128 w2 = b1 ? sm_be_load_f(ls, p28 + o1) : _mm_setzero_ps();
        const __m128 w3 = b2 ? sm_be_load_f(ls, p28 + o2) : _mm_setzero_ps();
        const __m128 w4 = b3 ? sm_be_load_f(ls, p28 + o3) : _mm_setzero_ps();
        p28 += o4;

        const __m256 vxy = _mm256_insertf128_ps(_mm256_castps128_ps256(vx), vy, 1);
        const __m256 vzz = _mm256_insertf128_ps(_mm256_castps128_ps256(vz), vz, 1);

#define SM_BE_FMA(acc, wv, vv) do { \
    __m256 _s = _mm256_fmadd_ps((wv), (vv), (acc)); \
    __m256i _si = _mm256_castps_si256(_s); \
    max_abs = _mm256_max_epu32(max_abs, _mm256_and_si256(_si, abs_mask)); \
    (acc) = _mm256_castsi256_ps(_mm256_andnot_si256(_mm256_cmpeq_epi32(_si, neg0), _si)); \
} while (0)
#define SM_BE_GROUP(base, wvec) do { \
    const __m128 _s0 = _mm_permute_ps((wvec), _MM_SHUFFLE(0,0,0,0)); \
    const __m128 _s1 = _mm_permute_ps((wvec), _MM_SHUFFLE(1,1,1,1)); \
    const __m128 _s2 = _mm_permute_ps((wvec), _MM_SHUFFLE(2,2,2,2)); \
    const __m128 _s3 = _mm_permute_ps((wvec), _MM_SHUFFLE(3,3,3,3)); \
    SM_BE_FMA(axy[(base) + 0], _mm256_insertf128_ps(_mm256_castps128_ps256(_s0), _s0, 1), vxy); \
    SM_BE_FMA(axy[(base) + 1], _mm256_insertf128_ps(_mm256_castps128_ps256(_s1), _s1, 1), vxy); \
    SM_BE_FMA(axy[(base) + 2], _mm256_insertf128_ps(_mm256_castps128_ps256(_s2), _s2, 1), vxy); \
    SM_BE_FMA(axy[(base) + 3], _mm256_insertf128_ps(_mm256_castps128_ps256(_s3), _s3, 1), vxy); \
    SM_BE_FMA(azp[((base) >> 1) + 0], _mm256_insertf128_ps(_mm256_castps128_ps256(_s0), _s1, 1), vzz); \
    SM_BE_FMA(azp[((base) >> 1) + 1], _mm256_insertf128_ps(_mm256_castps128_ps256(_s2), _s3, 1), vzz); \
} while (0)

        if (it == 0u) {
            SM_BE_GROUP(0,  w0);
            SM_BE_GROUP(4,  w1);
            SM_BE_GROUP(8,  w2);
            SM_BE_GROUP(12, w3);
            SM_BE_GROUP(16, w4);
        } else {
            max_abs = _mm256_max_epu32(max_abs, _mm256_and_si256(_mm256_castps_si256(vxy), abs_mask));
            max_abs = _mm256_max_epu32(max_abs, _mm256_and_si256(_mm256_castps_si256(vzz), abs_mask));
            SM_BE_GROUP(0, w0);
            if (b0) SM_BE_GROUP(4,  w1);
            if (b1) SM_BE_GROUP(8,  w2);
            if (b2) SM_BE_GROUP(12, w3);
            if (b3) SM_BE_GROUP(16, w4);
        }
#undef SM_BE_GROUP
#undef SM_BE_FMA

        if (it + 1u == n) {
            last_vx = vx; last_vy = vy; last_vz = vz;
            _mm_storeu_ps(&last_w[0],  w0);
            _mm_storeu_ps(&last_w[4],  w1);
            _mm_storeu_ps(&last_w[8],  w2);
            _mm_storeu_ps(&last_w[12], w3);
            _mm_storeu_ps(&last_w[16], w4);
            last_r15._u32[0] = o4; last_r15._u32[1] = o1;
            last_r15._u32[2] = o2; last_r15._u32[3] = o3;
        }
    }

    if (_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(max_abs, _mm256_set1_epi32(0x7F7FFFFE)))) != 0)
        return 0;

    for (int k = 0; k < 20; ++k) {
        const __m128 vx = _mm256_castps256_ps128(axy[k]);
        const __m128 vy = _mm256_extractf128_ps(axy[k], 1);
        const __m128 vz = (k & 1) ? _mm256_extractf128_ps(azp[k >> 1], 1) : _mm256_castps256_ps128(azp[k >> 1]);
        sm_be_store_f(ls, out_base + (uint32_t)k * 48u + 0x00u, vx);
        sm_be_store_f(ls, out_base + (uint32_t)k * 48u + 0x10u, vy);
        sm_be_store_f(ls, out_base + (uint32_t)k * 48u + 0x20u, vz);
        g[reg_x[k]] = sm_be_f2u(vx);
        g[reg_y[k]] = sm_be_f2u(vy);
        g[reg_z[k]] = sm_be_f2u(vz);
    }

    g[5]  = sm_be_f2u(last_vx);
    g[2]  = sm_be_f2u(last_vy);
    g[4]  = sm_be_f2u(last_vz);
    g[11] = sm_be_f2u(_mm_broadcast_ss(&last_w[0]));
    g[3]  = sm_be_f2u(_mm_broadcast_ss(&last_w[1]));
    g[12] = sm_be_f2u(_mm_broadcast_ss(&last_w[2]));
    g[22] = sm_be_f2u(_mm_broadcast_ss(&last_w[3]));
    g[16] = sm_be_f2u(_mm_broadcast_ss(&last_w[4]));
    g[7]  = sm_be_f2u(_mm_broadcast_ss(&last_w[5]));
    g[18] = sm_be_f2u(_mm_broadcast_ss(&last_w[6]));
    g[20] = sm_be_f2u(_mm_broadcast_ss(&last_w[7]));
    g[13] = sm_be_f2u(_mm_broadcast_ss(&last_w[8]));
    g[14] = sm_be_f2u(_mm_broadcast_ss(&last_w[9]));
    g[8]  = sm_be_f2u(_mm_broadcast_ss(&last_w[10]));
    g[19] = sm_be_f2u(_mm_broadcast_ss(&last_w[11]));
    g[17] = sm_be_f2u(_mm_broadcast_ss(&last_w[12]));
    g[24] = sm_be_f2u(_mm_broadcast_ss(&last_w[13]));
    g[9]  = sm_be_f2u(_mm_broadcast_ss(&last_w[14]));
    g[25] = sm_be_f2u(_mm_broadcast_ss(&last_w[15]));
    g[23] = sm_be_f2u(_mm_broadcast_ss(&last_w[16]));
    g[21] = sm_be_f2u(_mm_broadcast_ss(&last_w[17]));
    g[6]  = sm_be_f2u(_mm_broadcast_ss(&last_w[18]));
    g[10] = sm_be_f2u(_mm_broadcast_ss(&last_w[19]));
    g[15] = last_r15;

    g[30] = spu__x8_st(_mm_sub_epi32(spu__x8_ld(g[30]), _mm_set1_epi32((int)n)));
    g[39] = spu__x8_st(_mm_add_epi32(spu__x8_ld(g[39]), _mm_set1_epi32((int)(n * 16u))));
    g[29] = spu__x8_st(_mm_add_epi32(spu__x8_ld(g[29]), _mm_set1_epi32((int)(n * 16u))));
    g[31] = r31;

    g[28] = g[107];
    g[114] = spu_ai(g[114], 1);
    g[27] = spu__x8_st(sm_be_load_i(ls, 0x16250u));
    g[26] = spu_shufb(g[109], g[28], g[27]);
    g[109] = spu_il(1008);
    _mm_storeu_si128((__m128i*)(ls + p105), sm_swap(spu__x8_ld(g[26])));
    g[105] = spu_a(g[105], g[109]);
    return 1;
}
int gt6_native_smoothmesh_0BE38(spu_context* ctx)
{
    const int options = sm_options();
    const int done = sm_patch_eval_0be38(ctx, options);
    if (options & 2) __atomic_fetch_add(&sm_be38_calls[done], 1, __ATOMIC_RELAXED);
    return done;
}

/* ============================================================================
 * 0x14480 -> 0x14548: 4x4 matrix vertex transform + 6-plane frustum clip code
 * ============================================================================
 * Replaces the 1-vertex software-pipelined loop (3x spu__xr_fma + 1x spu__xr_fm
 * + 6x generic spu_shufb + 2x spu_fcgt + spu_gbh per vertex) with a 2-vertex
 * 256-bit AVX2/FMA fast path, inline exact fallback on any extended-range lane,
 * and bit-exact final state for all 128 GPRs and all 262,144 LS bytes.
 */
static inline __m256 sm_clear_neg0_256(__m256 v, __m256i neg0)
{
    const __m256i vi = _mm256_castps_si256(v);
    return _mm256_castsi256_ps(_mm256_andnot_si256(_mm256_cmpeq_epi32(vi, neg0), vi));
}
static inline __m128 sm_clear_neg0_128(__m128 v, __m128i neg0)
{
    const __m128i vi = _mm_castps_si128(v);
    return _mm_castsi128_ps(_mm_andnot_si128(_mm_cmpeq_epi32(vi, neg0), vi));
}
static inline __m256 sm_bcast_u128_f(u128 v)
{
    const __m128 f = sm_be_u2f(v);
    return _mm256_insertf128_ps(_mm256_castps128_ps256(f), f, 1);
}
static inline uint32_t sm_read_le32(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
static inline uint32_t sm_read_be32(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return SPU_BSWAP32(v);
}
static inline void sm_write_be32(uint8_t* p, uint32_t v)
{
    const uint32_t b = SPU_BSWAP32(v);
    memcpy(p, &b, 4);
}
static inline uint32_t sm_f2u32(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}
static inline float sm_u322f(uint32_t u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}
static inline uint32_t sm_clear_neg0_u32(uint32_t u)
{
    return u == 0x80000000u ? 0u : u;
}
static inline int sm_overlap_u32(uint32_t a0, uint32_t a1, uint32_t b0, uint32_t b1)
{
    return a0 < b1 && b0 < a1;
}

static __attribute__((noinline)) void sm_14480_vertex_exact(
    uint8_t* ls, uint32_t in_addr, uint32_t out_addr,
    u128 m0, u128 m1, u128 m2, u128 m3, u128 scale)
{
    const u128 shuf_clip = sm_load(ls + 0x16A40u);
    const u128 shuf_pack1 = sm_load(ls + 0x16A50u);
    const u128 shuf_pack2 = sm_load(ls + 0x16A60u);
    const u128 v = sm_load(ls + (in_addr & 0x3FFF0u));
    const u128 vx = sm_weight(v, 0), vy = sm_weight(v, 1), vz = sm_weight(v, 2);
    const u128 t0 = spu_fma(m0, vx, m3);
    const u128 t1 = spu_fma(m1, vy, t0);
    const u128 clip = spu_fma(m2, vz, t1);
    const u128 scaled = spu_fm(clip, scale);
    const u128 w = sm_weight(clip, 3);
    const u128 nw = spu_xor(w, spu_splat_u32(0x80000000u));
    const u128 gt_pos = spu_fcgt(clip, w);
    const u128 gt_neg = spu_fcgt(nw, clip);
    const u128 cmask = spu_shufb(gt_pos, gt_neg, shuf_clip);
    const u128 ccode = spu_gbh(cmask);
    const u128 old_out = sm_load(ls + (out_addr & 0x3FFF0u));
    const u128 r33 = spu_shufb(old_out, ccode, shuf_pack1);
    const u128 r21 = spu_shufb(scaled, r33, shuf_pack2);
    sm_save(ls + (out_addr & 0x3FFF0u), r21);
}

static inline int sm_xform_14480(spu_context* ctx, int options)
{
    u128* const g = ctx->gpr;
    uint8_t* const ls = ctx->ls;
    if (!(options & 1) || !spu__x8_rz() || (_mm_getcsr() & 0xffc0u) != SPU_MXCSR_RZFZ ||
        sm_ls_diag_on() || !ls || g_spu_direct <= 0 ||
        !ctx->steps || (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
        ctx->irq_frame || g_spu_stack_reset_hint[(0x14480u >> 2) & 1023u] ||
        g_spu_stack_reset_hint[(0x14548u >> 2) & 1023u])
        return 0;

    const uint32_t n = g[8]._u32[0];
    const uint32_t stride = g[5]._u32[0];
    if (!n || n > 65536u || stride > 4096u) return 0;

    const uint32_t out_raw = g[3]._u32[0];
    const uint32_t in_raw = g[4]._u32[0];
    const uint32_t mat_raw = g[6]._u32[0];
    const uint32_t out_lo = out_raw & 0x3FFF0u;
    const uint32_t in_lo = in_raw & 0x3FFF0u;
    const uint32_t mat_lo = mat_raw & 0x3FFF0u;
    const uint64_t out_span = (uint64_t)(n + 1u) * 16u;
    const uint64_t in_span = (uint64_t)(n + 2u) * stride + 16u;
    if ((uint64_t)(out_raw & 0x3FFFFu) + out_span > SPU_LS_SIZE) return 0;
    if ((uint64_t)(in_raw & 0x3FFFFu) + in_span > SPU_LS_SIZE) return 0;
    if (mat_lo > SPU_LS_SIZE - 64u) return 0;

    const uint32_t out_hi = out_lo + (uint32_t)out_span;
    const uint32_t out_write_hi = out_lo + n * 16u;
    const uint32_t in_hi = ((in_raw + (n + 2u) * stride) & 0x3FFF0u) + 16u;
    if (sm_overlap_u32(out_lo, out_write_hi, in_lo, in_hi)) return 0;
    if (sm_overlap_u32(out_lo, out_write_hi, mat_lo, mat_lo + 64u)) return 0;
    if (sm_overlap_u32(out_lo, out_write_hi, 0x16A40u, 0x16A70u)) return 0;
    for (uint32_t pg = out_lo >> SPU_CODE_PAGE_SHIFT; pg <= (out_write_hi - 1u) >> SPU_CODE_PAGE_SHIFT; ++pg)
        if (ctx->resident_code_pages[pg >> 6] & (UINT64_C(1) << (pg & 63))) return 0;

    static const uint8_t exp_16a40[48] = {
        0x80,0x80,0x80,0x80, 0x00,0x01,0x10,0x11, 0x04,0x05,0x14,0x15, 0x08,0x09,0x18,0x19,
        0x02,0x03,0x12,0x13, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80,
        0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x0C,0x0D,0x0E,0x0F, 0x10,0x11,0x12,0x13,
    };
    if (memcmp(ls + 0x16A40u, exp_16a40, 48) != 0) return 0;

    const u128 m0_u = sm_load(ls + mat_lo + 0x00u);
    const u128 m1_u = sm_load(ls + mat_lo + 0x10u);
    const u128 m2_u = sm_load(ls + mat_lo + 0x20u);
    const u128 m3_u = sm_load(ls + mat_lo + 0x30u);
    const u128 sc_u = g[7];

    const __m128i abs128 = _mm_set1_epi32(0x7FFFFFFF);
    const __m128i lim128 = _mm_set1_epi32(0x7F7FFFFE);
    const __m128i mchk = _mm_max_epu32(
        _mm_max_epu32(_mm_and_si128(spu__x8_ld(m0_u), abs128), _mm_and_si128(spu__x8_ld(m1_u), abs128)),
        _mm_max_epu32(
            _mm_max_epu32(_mm_and_si128(spu__x8_ld(m2_u), abs128), _mm_and_si128(spu__x8_ld(m3_u), abs128)),
            _mm_and_si128(spu__x8_ld(sc_u), abs128)));
    if (_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(mchk, lim128))) != 0)
        return 0;

    /* Sole caller 0x9B68 -> 0x9B7C -> 0x9B98 -> 0x14D80 overwrites r3/r4 and reads no
     * volatile r2..r79; skip the 22-FMA prologue/epilogue reconstruction on that return PC. */
    const int dead_regs = ((g[0]._u32[0] & 0x3FFFCu) == 0x09B7Cu);
    const u128 old_out_last = dead_regs ? (u128){0} : sm_load(ls + ((out_raw + (n - 1u) * 16u) & 0x3FFF0u));
    (void)out_hi;
    if (options & 2) __atomic_fetch_add(&sm_14480_n[(n>4u)+(n>16u)+(n>64u)+(n>256u)], 1, __ATOMIC_RELAXED);

    const __m256 ym0 = sm_bcast_u128_f(m0_u);
    const __m256 ym1 = sm_bcast_u128_f(m1_u);
    const __m256 ym2 = sm_bcast_u128_f(m2_u);
    const __m256 ym3 = sm_bcast_u128_f(m3_u);
    const __m256 ysc = sm_bcast_u128_f(sc_u);
    const __m256i yabs = _mm256_set1_epi32(0x7FFFFFFF);
    const __m256i yabs_xyz = _mm256_setr_epi32(
        0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0,
        0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0);
    const __m256i ylim = _mm256_set1_epi32(0x7F7FFFFE);
    const __m256i yneg0 = _mm256_set1_epi32((int)0x80000000u);
    const __m256 ysign = _mm256_castsi256_ps(yneg0);
    const __m256i ybswap = _mm256_setr_epi8(
        3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12,
        3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    static const uint8_t pos_lut[8] = {0, 32, 8, 40, 2, 34, 10, 42};
    static const uint8_t neg_lut[8] = {0, 16, 4, 20, 1, 17, 5, 21};

    uint32_t i = 0;
    for (; i + 1u < n; i += 2u) {
        const uint32_t ia = (in_raw + i * stride) & 0x3FFF0u;
        const uint32_t ib = (in_raw + (i + 1u) * stride) & 0x3FFF0u;
        const uint32_t oa = (out_raw + i * 16u) & 0x3FFF0u;
        const uint32_t ob = (out_raw + (i + 1u) * 16u) & 0x3FFF0u;
        const __m128i ra = _mm_loadu_si128((const __m128i*)(ls + ia));
        const __m128i rb = _mm_loadu_si128((const __m128i*)(ls + ib));
        const __m256i vi = _mm256_shuffle_epi8(_mm256_inserti128_si256(_mm256_castsi128_si256(ra), rb, 1), ybswap);
        const __m256 v = _mm256_castsi256_ps(vi);

        const __m256 vx = _mm256_permute_ps(v, _MM_SHUFFLE(0,0,0,0));
        const __m256 vy = _mm256_permute_ps(v, _MM_SHUFFLE(1,1,1,1));
        const __m256 vz = _mm256_permute_ps(v, _MM_SHUFFLE(2,2,2,2));

        __m256 t0 = sm_clear_neg0_256(_mm256_fmadd_ps(ym0, vx, ym3), yneg0);
        __m256 t1 = sm_clear_neg0_256(_mm256_fmadd_ps(ym1, vy, t0), yneg0);
        __m256 cl = sm_clear_neg0_256(_mm256_fmadd_ps(ym2, vz, t1), yneg0);
        __m256 sc = sm_clear_neg0_256(_mm256_mul_ps(cl, ysc), yneg0);

        /* Input lane 3 (v.w) is unused and carries packed flags in GT6; check XYZ only. */
        __m256i mx = _mm256_max_epu32(
            _mm256_max_epu32(_mm256_and_si256(vi, yabs_xyz), _mm256_and_si256(_mm256_castps_si256(t0), yabs)),
            _mm256_max_epu32(
                _mm256_max_epu32(_mm256_and_si256(_mm256_castps_si256(t1), yabs), _mm256_and_si256(_mm256_castps_si256(cl), yabs)),
                _mm256_and_si256(_mm256_castps_si256(sc), yabs)));
        if (__builtin_expect(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(mx, ylim))) != 0, 0)) {
            if (options & 2) __atomic_fetch_add(&sm_14480_exact, 2, __ATOMIC_RELAXED);
            sm_14480_vertex_exact(ls, ia, oa, m0_u, m1_u, m2_u, m3_u, sc_u);
            sm_14480_vertex_exact(ls, ib, ob, m0_u, m1_u, m2_u, m3_u, sc_u);
            continue;
        }

        const __m256 cw = _mm256_permute_ps(cl, _MM_SHUFFLE(3,3,3,3));
        const __m256 nw = _mm256_xor_ps(cw, ysign);
        const int mp = _mm256_movemask_ps(_mm256_cmp_ps(cl, cw, _CMP_GT_OQ));
        const int mn = _mm256_movemask_ps(_mm256_cmp_ps(nw, cl, _CMP_GT_OQ));
        const uint32_t code_a = (uint32_t)(pos_lut[mp & 7] | neg_lut[mn & 7]);
        const uint32_t code_b = (uint32_t)(pos_lut[(mp >> 4) & 7] | neg_lut[(mn >> 4) & 7]);

        const uint32_t hi_a = ((uint32_t)ls[oa + 2u] << 24) | ((uint32_t)ls[oa + 3u] << 16) | code_a;
        const uint32_t hi_b = ((uint32_t)ls[ob + 2u] << 24) | ((uint32_t)ls[ob + 3u] << 16) | code_b;

        const __m128i sa = _mm_shuffle_epi32(_mm_castps_si128(_mm256_castps256_ps128(sc)), _MM_SHUFFLE(3, 3, 1, 0));
        const __m128i sb = _mm_shuffle_epi32(_mm_castps_si128(_mm256_extractf128_ps(sc, 1)), _MM_SHUFFLE(3, 3, 1, 0));
        _mm_storeu_si128((__m128i*)(ls + oa), sm_swap(_mm_insert_epi32(sa, (int)hi_a, 3)));
        _mm_storeu_si128((__m128i*)(ls + ob), sm_swap(_mm_insert_epi32(sb, (int)hi_b, 3)));
    }
    if (i < n) {
        const uint32_t ia = (in_raw + i * stride) & 0x3FFF0u;
        const uint32_t oa = (out_raw + i * 16u) & 0x3FFF0u;
        const __m128i vi1 = sm_swap(_mm_loadu_si128((const __m128i*)(ls + ia)));
        const __m128 v1 = _mm_castsi128_ps(vi1);
        const __m128i neg0_1 = _mm256_castsi256_si128(yneg0);
        const __m128i abs_xyz1 = _mm256_castsi256_si128(yabs_xyz);
        const __m128 t0_1 = sm_clear_neg0_128(_mm_fmadd_ps(_mm256_castps256_ps128(ym0), _mm_permute_ps(v1, _MM_SHUFFLE(0,0,0,0)), _mm256_castps256_ps128(ym3)), neg0_1);
        const __m128 t1_1 = sm_clear_neg0_128(_mm_fmadd_ps(_mm256_castps256_ps128(ym1), _mm_permute_ps(v1, _MM_SHUFFLE(1,1,1,1)), t0_1), neg0_1);
        const __m128 cl_1 = sm_clear_neg0_128(_mm_fmadd_ps(_mm256_castps256_ps128(ym2), _mm_permute_ps(v1, _MM_SHUFFLE(2,2,2,2)), t1_1), neg0_1);
        const __m128 sc_1 = sm_clear_neg0_128(_mm_mul_ps(cl_1, _mm256_castps256_ps128(ysc)), neg0_1);
        const __m128i mx1 = _mm_max_epu32(
            _mm_max_epu32(_mm_and_si128(vi1, abs_xyz1), _mm_and_si128(_mm_castps_si128(t0_1), abs128)),
            _mm_max_epu32(
                _mm_max_epu32(_mm_and_si128(_mm_castps_si128(t1_1), abs128), _mm_and_si128(_mm_castps_si128(cl_1), abs128)),
                _mm_and_si128(_mm_castps_si128(sc_1), abs128)));
        if (__builtin_expect(_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(mx1, lim128))) != 0, 0)) {
            if (options & 2) __atomic_fetch_add(&sm_14480_exact, 1, __ATOMIC_RELAXED);
            sm_14480_vertex_exact(ls, ia, oa, m0_u, m1_u, m2_u, m3_u, sc_u);
        } else {
            const __m128 cw1 = _mm_permute_ps(cl_1, _MM_SHUFFLE(3,3,3,3));
            const __m128 nw1 = _mm_xor_ps(cw1, _mm_castsi128_ps(neg0_1));
            const int mp1 = _mm_movemask_ps(_mm_cmp_ps(cl_1, cw1, _CMP_GT_OQ));
            const int mn1 = _mm_movemask_ps(_mm_cmp_ps(nw1, cl_1, _CMP_GT_OQ));
            const uint32_t code1 = (uint32_t)(pos_lut[mp1 & 7] | neg_lut[mn1 & 7]);
            const uint32_t hi1 = ((uint32_t)ls[oa + 2u] << 24) | ((uint32_t)ls[oa + 3u] << 16) | code1;
            const __m128i s1 = _mm_shuffle_epi32(_mm_castps_si128(sc_1), _MM_SHUFFLE(3, 3, 1, 0));
            _mm_storeu_si128((__m128i*)(ls + oa), sm_swap(_mm_insert_epi32(s1, (int)hi1, 3)));
        }
    }

    if (dead_regs) return 1;

    /* Populate exact prologue (r9..r20, r39..r59) and final loop (r2, r3, r8, r21..r38) GPRs. */
    const u128 shuf_clip = sm_load(ls + 0x16A40u);
    const u128 shuf_pack1 = sm_load(ls + 0x16A50u);
    const u128 shuf_pack2 = sm_load(ls + 0x16A60u);
    const u128 s_x = spu_splat_u32(0x00010203u);
    const u128 s_y = spu_splat_u32(0x04050607u);
    const u128 s_z = spu_splat_u32(0x08090A0Bu);
    const u128 s_w = spu_splat_u32(0x0C0D0E0Fu);
    const u128 s_sgn = spu_splat_u32(0x80000000u);

    const u128 v0 = sm_load(ls + ((in_raw) & 0x3FFF0u));
    const u128 v1 = sm_load(ls + ((in_raw + stride) & 0x3FFF0u));
    const u128 v2 = sm_load(ls + ((in_raw + 2u * stride) & 0x3FFF0u));
    const u128 v0x = sm_weight(v0, 0), v0y = sm_weight(v0, 1), v0z = sm_weight(v0, 2);
    const u128 v1x = sm_weight(v1, 0), v1y = sm_weight(v1, 1), v1z = sm_weight(v1, 2);
    const u128 v2x = sm_weight(v2, 0);
    const u128 r52 = spu_fma(m0_u, v0x, m3_u);
    const u128 r56 = spu_fma(m1_u, v0y, r52);
    const u128 r45 = spu_fma(m2_u, v0z, r56);
    const u128 r47 = sm_weight(r45, 3);
    const u128 r46 = spu_xor(r47, s_sgn);
    const u128 r40 = spu_fcgt(r45, r47);
    const u128 r41 = spu_fcgt(r46, r45);
    const u128 r54 = spu_fma(m0_u, v1x, m3_u);
    const u128 r44 = spu_fma(m1_u, v1y, r54);

    g[13] = s_x; g[12] = s_y; g[10] = s_z; g[20] = s_w; g[19] = s_sgn;
    g[11] = m0_u; g[16] = m1_u; g[17] = m2_u; g[15] = m3_u;
    g[9] = shuf_clip; g[14] = shuf_pack1; g[18] = shuf_pack2;
    g[58] = spu_a(g[4], g[5]);
    g[48] = spu_a(g[58], g[5]);
    g[57] = v0; g[59] = v0x; g[51] = v0y; g[50] = v0z;
    g[52] = r52; g[56] = r56; g[45] = r45; g[47] = r47; g[46] = r46; g[40] = r40; g[41] = r41;
    g[49] = v1; g[55] = v1x; g[53] = v1y; g[43] = v1z; g[54] = r54; g[44] = r44;
    g[39] = v2; g[42] = v2x;

    const u128 vm1 = sm_load(ls + ((in_raw + (n - 1u) * stride) & 0x3FFF0u));
    const u128 vn  = sm_load(ls + ((in_raw + n * stride) & 0x3FFF0u));
    const u128 vn1 = sm_load(ls + ((in_raw + (n + 1u) * stride) & 0x3FFF0u));
    const u128 vn2 = sm_load(ls + ((in_raw + (n + 2u) * stride) & 0x3FFF0u));

    const u128 cl_m1 = spu_fma(m2_u, sm_weight(vm1, 2), spu_fma(m1_u, sm_weight(vm1, 1), spu_fma(m0_u, sm_weight(vm1, 0), m3_u)));
    const u128 w_m1  = sm_weight(cl_m1, 3);
    const u128 r36_p = spu_shufb(spu_fcgt(cl_m1, w_m1), spu_fcgt(spu_xor(w_m1, s_sgn), cl_m1), shuf_clip);
    const u128 r38   = spu_gbh(r36_p);
    const u128 r33   = spu_shufb(old_out_last, r38, shuf_pack1);
    const u128 r21   = spu_shufb(spu_fm(cl_m1, sc_u), r33, shuf_pack2);

    const u128 cl_n  = spu_fma(m2_u, sm_weight(vn, 2), spu_fma(m1_u, sm_weight(vn, 1), spu_fma(m0_u, sm_weight(vn, 0), m3_u)));
    const u128 r35   = sm_weight(cl_n, 3);
    const u128 r34   = spu_xor(r35, s_sgn);
    const u128 r24   = spu_fcgt(cl_n, r35);
    const u128 r22   = spu_fcgt(r34, cl_n);
    const u128 r36   = spu_shufb(r24, r22, shuf_clip);
    const u128 r29   = spu_fm(cl_n, sc_u);

    const u128 r25   = spu_fma(m1_u, sm_weight(vn1, 1), spu_fma(m0_u, sm_weight(vn1, 0), m3_u));
    const u128 r28   = spu_fma(m2_u, sm_weight(vn1, 2), r25);

    const u128 r23   = sm_weight(vn2, 0);
    const u128 r32   = sm_weight(vn2, 1);
    const u128 r27   = sm_weight(vn2, 2);
    const u128 r37   = spu_fma(m0_u, r23, m3_u);

    const __m128i r3_0 = spu__x8_ld(g[3]);
    g[2]  = spu__x8_st(_mm_add_epi32(r3_0, _mm_set1_epi32((int)(n * 16u))));
    g[3]  = spu__x8_st(_mm_add_epi32(r3_0, _mm_set1_epi32((int)((n + 1u) * 16u))));
    g[8]  = spu__x8_st(_mm_sub_epi32(spu__x8_ld(g[8]), _mm_set1_epi32((int)n)));
    g[30] = spu__x8_st(_mm_add_epi32(spu__x8_ld(g[4]), _mm_mullo_epi32(spu__x8_ld(g[5]), _mm_set1_epi32((int)(n + 3u)))));
    g[21] = r21; g[22] = r22; g[23] = r23; g[24] = r24; g[25] = r25; g[26] = vn2;
    g[27] = r27; g[28] = r28; g[29] = r29; g[31] = sm_load(ls + ((out_raw + n * 16u) & 0x3FFF0u));
    g[32] = r32; g[33] = r33; g[34] = r34; g[35] = r35; g[36] = r36; g[37] = r37; g[38] = r38;
    return 1;
}
int gt6_native_smoothmesh_14480(spu_context* ctx)
{
    const int options = sm_options();
    const int done = sm_xform_14480(ctx, options);
    if (options & 2) __atomic_fetch_add(&sm_14480_calls[done], 1, __ATOMIC_RELAXED);
    return done;
}

/* ============================================================================
 * 0x0C250 -> 0x0C438: 3-point barycentric table blend + unaligned vertex patch
 * ============================================================================
 * Pre-unpacks the 32-entry table at r7 once (eliminating 6x LS loads + 6x rotqby
 * + 3x shufb + 3x rotmi + 6x cuflt per vertex), processes N-3 vertices in 2-wide
 * AVX2/FMA writing only the 5 modified floats directly into LS, then advances
 * r3/r5/r6 so the original 0x0C250 -> 0x0C438 executes the final 3 vertices and
 * produces 100% bit-identical state across all 128 GPRs and all 262,144 LS bytes.
 */
static __attribute__((noinline)) void sm_c250_vertex_exact(
    uint8_t* ls, uint32_t vptr, u128 valA_u, float valB, float t0, int use_mul)
{
    const uint32_t v0x_bits = sm_read_be32(ls + vptr);
    const u128 v0x_u = spu_splat_u32(v0x_bits);
    const u128 r62 = spu_fm(valA_u, v0x_u);
    const u128 r79 = spu_shlqbyi(r62, 12);
    const u128 one = spu_splat_u32(0x3F800000u);
    const u128 r58 = spu_fs(one, r79);
    const u128 r36 = spu_fm(spu_splat_u32(sm_f2u32(t0)), spu_splat_u32(0x3F842108u));
    const u128 r60 = spu_fm(r36, spu_splat_u32(sm_f2u32(valB)));
    const u128 r62_2 = spu_fm(r58, r60);
    const uint32_t r57_w0 = use_mul ? r62_2._u32[0] : r60._u32[0];
    sm_write_be32(ls + vptr + 4u,  r58._u32[0]);
    sm_write_be32(ls + vptr + 8u,  r57_w0);
    sm_write_be32(ls + vptr + 16u, r62._u32[0]);
    sm_write_be32(ls + vptr + 20u, r62._u32[1]);
    sm_write_be32(ls + vptr + 24u, r62._u32[2]);
}

static inline int sm_blend_0c250(spu_context* ctx, int options)
{
    u128* const g = ctx->gpr;
    uint8_t* const ls = ctx->ls;
    if (!(options & 1) || !spu__x8_rz() || (_mm_getcsr() & 0xffc0u) != SPU_MXCSR_RZFZ ||
        sm_ls_diag_on() || !ls || g_spu_direct <= 0 ||
        !ctx->steps || (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
        ctx->irq_frame || g_spu_stack_reset_hint[(0x0C250u >> 2) & 1023u] ||
        g_spu_stack_reset_hint[(0x0C438u >> 2) & 1023u])
        return 0;

    const uint32_t n = g[5]._u32[0];
    const uint32_t stride = g[4]._u32[0];
    if (n < 4u || n > 65536u || stride < 32u || stride > 4096u || (stride & 15u))
        return 0;

    const uint32_t vtx_raw  = g[3]._u32[0];
    const uint32_t pack_raw = g[6]._u32[0];
    const uint32_t tbl_raw  = g[7]._u32[0];
    if ((tbl_raw & 15u) || (pack_raw & 3u) || ((vtx_raw & 15u) && stride < 48u)) return 0;

    const uint32_t tbl_lo  = tbl_raw & 0x3FFF0u;
    const uint32_t pack_lo = pack_raw & 0x3FFFFu;
    const uint32_t vtx_a   = vtx_raw & 0x3FFFFu;
    const uint32_t vtx_lo  = vtx_a & 0x3FFF0u;
    if (tbl_lo > SPU_LS_SIZE - 160u) return 0;
    if ((uint64_t)pack_lo + (uint64_t)(n + 2u) * 4u + 16u > SPU_LS_SIZE) return 0;
    if ((uint64_t)vtx_lo + (uint64_t)n * stride + 48u > SPU_LS_SIZE) return 0;

    const uint32_t vtx_hi  = vtx_lo + (n - 1u) * stride + 48u;
    const uint32_t pack_hi = ((pack_lo + (n + 2u) * 4u) & 0x3FFF0u) + 16u;
    if (sm_overlap_u32(vtx_lo, vtx_hi, pack_lo & 0x3FFF0u, pack_hi)) return 0;
    if (sm_overlap_u32(vtx_lo, vtx_hi, tbl_lo, tbl_lo + 160u)) return 0;
    if (sm_overlap_u32(vtx_lo, vtx_hi, 0x16260u, 0x162F0u)) return 0;
    for (uint32_t pg = vtx_lo >> SPU_CODE_PAGE_SHIFT; pg <= (vtx_hi - 1u) >> SPU_CODE_PAGE_SHIFT; ++pg)
        if (ctx->resident_code_pages[pg >> 6] & (UINT64_C(1) << (pg & 63))) return 0;

    static const uint8_t exp_16260[144] = {
        0xFF,0xFF,0xFF,0xE5, 0xFF,0xFF,0xFF,0xEA, 0xFF,0xFF,0xFF,0xEF, 0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x1A, 0x00,0x00,0x00,0x0F, 0x00,0x00,0x00,0x14, 0x00,0x00,0x00,0x00,
        0xF8,0x00,0x00,0x00, 0x7E,0x00,0x00,0x00, 0x7E,0x00,0x00,0x00, 0x00,0x00,0x00,0x00,
        0x10,0x11,0x12,0x13, 0x14,0x15,0x16,0x17, 0x18,0x19,0x1A,0x1B, 0x1C,0x1D,0x1E,0x1F,
        0x00,0x01,0x02,0x03, 0x14,0x15,0x16,0x17, 0x18,0x19,0x1A,0x1B, 0x0C,0x0D,0x0E,0x0F,
        0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x08,0x09,0x0A,0x0B, 0x1C,0x1D,0x1E,0x1F,
        0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x08,0x09,0x0A,0x0B, 0x0C,0x0D,0x0E,0x0F,
        0x00,0x01,0x02,0x03, 0x00,0x01,0x02,0x03, 0x10,0x11,0x12,0x13, 0x10,0x11,0x12,0x13,
        0x00,0x00,0x00,0x00, 0x01,0x01,0x01,0x01, 0x02,0x02,0x02,0x02, 0x03,0x03,0x03,0x03,
    };
    if (memcmp(ls + 0x16260u, exp_16260, 144) != 0) return 0;

    __m128 tabA[32];
    float tabB[32];
    for (uint32_t t = 0; t < 32u; ++t) {
        const uint8_t* p = ls + tbl_lo + t * 4u;
        const u128 u = { ._u32 = { (uint32_t)p[0] * 0x01010101u, (uint32_t)p[1] * 0x01010101u,
                                   (uint32_t)p[2] * 0x01010101u, (uint32_t)p[3] * 0x01010101u } };
        tabA[t] = _mm_castsi128_ps(spu__x8_ld(spu_cuflt(u, 123)));
        tabB[t] = (float)ls[tbl_lo + 128u + t] * 0x1p-8f;
    }

    const u128 r39 = spu_fsm(spu_ceqbi(g[8], 0));
    const int use_mul = (r39._u32[0] != 0u);
    const float k_scale = sm_u322f(0x3F842108u);
    const __m256i yneg0 = _mm256_set1_epi32((int)0x80000000u);
    const __m256i yabs  = _mm256_set1_epi32(0x7FFFFFFF);
    const __m256i ylim  = _mm256_set1_epi32(0x7F7FFFFE);

    const uint32_t bulk = n - 3u;
    uint32_t i = 0;
    for (; i + 1u < bulk; i += 2u) {
        const uint32_t wa = sm_read_be32(ls + pack_lo + i * 4u);
        const uint32_t wb = sm_read_be32(ls + pack_lo + (i + 1u) * 4u);
        const uint32_t ia0 = (wa >> 27) & 31u, ia1 = (wa >> 22) & 31u, ia2 = (wa >> 17) & 31u;
        const uint32_t ib0 = (wb >> 27) & 31u, ib1 = (wb >> 22) & 31u, ib2 = (wb >> 17) & 31u;
        const float wa1 = (float)((wa << 15) & 0x7E000000u) * 0x1p-32f;
        const float wa2 = (float)((wa << 20) & 0x7E000000u) * 0x1p-32f;
        const float wa0 = 1.0f - (wa1 + wa2);
        const float ta0 = (float)((wa << 26) & 0xF8000000u) * 0x1p-32f;
        const float wb1 = (float)((wb << 15) & 0x7E000000u) * 0x1p-32f;
        const float wb2 = (float)((wb << 20) & 0x7E000000u) * 0x1p-32f;
        const float wb0 = 1.0f - (wb1 + wb2);
        const float tb0 = (float)((wb << 26) & 0xF8000000u) * 0x1p-32f;

        const __m256 t2 = _mm256_insertf128_ps(_mm256_castps128_ps256(tabA[ia2]), tabA[ib2], 1);
        const __m256 t1 = _mm256_insertf128_ps(_mm256_castps128_ps256(tabA[ia1]), tabA[ib1], 1);
        const __m256 t0 = _mm256_insertf128_ps(_mm256_castps128_ps256(tabA[ia0]), tabA[ib0], 1);
        const __m256 yw2 = _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(wa2)), _mm_set1_ps(wb2), 1);
        const __m256 yw1 = _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(wa1)), _mm_set1_ps(wb1), 1);
        const __m256 yw0 = _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_set1_ps(wa0)), _mm_set1_ps(wb0), 1);
        const __m256 valA = _mm256_fmadd_ps(yw0, t0, _mm256_fmadd_ps(yw1, t1, _mm256_mul_ps(yw2, t2)));

        const float valBa = _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(wa0), _mm_set_ss(tabB[ia0]),
            _mm_fmadd_ss(_mm_set_ss(wa1), _mm_set_ss(tabB[ia1]), _mm_mul_ss(_mm_set_ss(wa2), _mm_set_ss(tabB[ia2])))));
        const float valBb = _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(wb0), _mm_set_ss(tabB[ib0]),
            _mm_fmadd_ss(_mm_set_ss(wb1), _mm_set_ss(tabB[ib1]), _mm_mul_ss(_mm_set_ss(wb2), _mm_set_ss(tabB[ib2])))));

        const uint32_t va_off = vtx_a + i * stride;
        const uint32_t vb_off = va_off + stride;
        const uint32_t vx_ua = sm_read_be32(ls + va_off);
        const uint32_t vx_ub = sm_read_be32(ls + vb_off);

        const __m256 yvx = _mm256_insertf128_ps(
            _mm256_castps128_ps256(_mm_castsi128_ps(_mm_set1_epi32((int)vx_ua))),
            _mm_castsi128_ps(_mm_set1_epi32((int)vx_ub)), 1);
        const __m256 r62 = sm_clear_neg0_256(_mm256_mul_ps(valA, yvx), yneg0);

        const __m256i chk = _mm256_max_epu32(
            _mm256_and_si256(_mm256_castps_si256(yvx), yabs),
            _mm256_and_si256(_mm256_castps_si256(r62), yabs));
        if (__builtin_expect(_mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpgt_epi32(chk, ylim))) != 0, 0)) {
            sm_c250_vertex_exact(ls, va_off, sm_be_f2u(_mm256_castps256_ps128(valA)), valBa, ta0, use_mul);
            sm_c250_vertex_exact(ls, vb_off, sm_be_f2u(_mm256_extractf128_ps(valA, 1)), valBb, tb0, use_mul);
            continue;
        }

        uint32_t out_a[4], out_b[4];
        _mm_storeu_si128((__m128i*)out_a, _mm_castps_si128(_mm256_castps256_ps128(r62)));
        _mm_storeu_si128((__m128i*)out_b, _mm_castps_si128(_mm256_extractf128_ps(r62, 1)));

        const float r58a_f = 1.0f - sm_u322f(out_a[3]);
        const float r58b_f = 1.0f - sm_u322f(out_b[3]);
        const uint32_t r58a = sm_clear_neg0_u32(sm_f2u32(r58a_f));
        const uint32_t r58b = sm_clear_neg0_u32(sm_f2u32(r58b_f));
        if (__builtin_expect(((r58a & 0x7FFFFFFFu) > 0x7F7FFFFEu) || ((r58b & 0x7FFFFFFFu) > 0x7F7FFFFEu), 0)) {
            sm_c250_vertex_exact(ls, va_off, sm_be_f2u(_mm256_castps256_ps128(valA)), valBa, ta0, use_mul);
            sm_c250_vertex_exact(ls, vb_off, sm_be_f2u(_mm256_extractf128_ps(valA, 1)), valBb, tb0, use_mul);
            continue;
        }

        const float r60a = (ta0 * k_scale) * valBa;
        const float r60b = (tb0 * k_scale) * valBb;
        const uint32_t r57a = use_mul ? sm_clear_neg0_u32(sm_f2u32(sm_u322f(r58a) * r60a)) : sm_clear_neg0_u32(sm_f2u32(r60a));
        const uint32_t r57b = use_mul ? sm_clear_neg0_u32(sm_f2u32(sm_u322f(r58b) * r60b)) : sm_clear_neg0_u32(sm_f2u32(r60b));

        sm_write_be32(ls + va_off + 4u,  r58a);
        sm_write_be32(ls + va_off + 8u,  r57a);
        sm_write_be32(ls + va_off + 16u, out_a[0]);
        sm_write_be32(ls + va_off + 20u, out_a[1]);
        sm_write_be32(ls + va_off + 24u, out_a[2]);

        sm_write_be32(ls + vb_off + 4u,  r58b);
        sm_write_be32(ls + vb_off + 8u,  r57b);
        sm_write_be32(ls + vb_off + 16u, out_b[0]);
        sm_write_be32(ls + vb_off + 20u, out_b[1]);
        sm_write_be32(ls + vb_off + 24u, out_b[2]);
    }
    if (i < bulk) {
        const uint32_t wa = sm_read_be32(ls + pack_lo + i * 4u);
        const uint32_t ia0 = (wa >> 27) & 31u, ia1 = (wa >> 22) & 31u, ia2 = (wa >> 17) & 31u;
        const float wa1 = (float)((wa << 15) & 0x7E000000u) * 0x1p-32f;
        const float wa2 = (float)((wa << 20) & 0x7E000000u) * 0x1p-32f;
        const float wa0 = 1.0f - (wa1 + wa2);
        const float ta0 = (float)((wa << 26) & 0xF8000000u) * 0x1p-32f;
        const __m128 valA = _mm_fmadd_ps(_mm_set1_ps(wa0), tabA[ia0],
            _mm_fmadd_ps(_mm_set1_ps(wa1), tabA[ia1], _mm_mul_ps(_mm_set1_ps(wa2), tabA[ia2])));
        const float valBa = _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(wa0), _mm_set_ss(tabB[ia0]),
            _mm_fmadd_ss(_mm_set_ss(wa1), _mm_set_ss(tabB[ia1]), _mm_mul_ss(_mm_set_ss(wa2), _mm_set_ss(tabB[ia2])))));
        sm_c250_vertex_exact(ls, vtx_a + i * stride, sm_be_f2u(valA), valBa, ta0, use_mul);
    }

    /* Advance r3/r5/r6 by bulk = n - 3 so the original 0x0C250 -> 0x0C438 executes the final
     * 3 vertices and establishes bit-exact state across all 128 GPRs and all 262,144 LS bytes. */
    g[3] = spu__x8_st(_mm_add_epi32(spu__x8_ld(g[3]), _mm_mullo_epi32(spu__x8_ld(g[4]), _mm_set1_epi32((int)bulk))));
    g[6] = spu__x8_st(_mm_add_epi32(spu__x8_ld(g[6]), _mm_set1_epi32((int)(bulk * 4u))));
    g[5] = spu__x8_st(_mm_sub_epi32(spu__x8_ld(g[5]), _mm_set1_epi32((int)bulk)));
    return 1;
}
int gt6_native_smoothmesh_0C250(spu_context* ctx)
{
    const int options = sm_options();
    const int done = sm_blend_0c250(ctx, options);
    if (options & 2) __atomic_fetch_add(&sm_c250_calls[done], 1, __ATOMIC_RELAXED);
    return done;
}

/* ============================================================================
 * 0x11B30 -> 0x11B58 -> 0x11C38 -> 0x11D10 -> 0x11E18 -> 0x12050 / 0x12088 -> 0x12118
 * Bit-packed quantized vertex-attribute unpacker + 2.0f-mantissa FMA dequantizer
 * ============================================================================
 * Replaces the 5-function setup chain and 8-wide SPU shuffle/rotate/FMA loop
 * (and unoptimized N<8 scalar tail) with a 2-vertex 256-bit AVX2/FMA unpacker
 * guarded on the sole proven caller 0x6F28 (zero live-out volatile GPRs r2..r79).
 */
static __attribute__((noinline)) void sm_11b30_vertex_exact(
    uint8_t* ls, uint32_t bit_pos, uint32_t out_addr,
    const uint32_t off[4], const uint32_t r25[4], const uint32_t mask[4],
    uint32_t fsm_bits, u128 scale_u, u128 bias_u)
{
    u128 rw_u, fb_u;
    for (int L = 0; L < 4; ++L) {
        const uint32_t bp = bit_pos + off[L];
        const uint32_t w = sm_read_be32(ls + (bp >> 3));
        const uint32_t sh = ((bp & 7u) + r25[L]) & 31u;
        const uint32_t r = sh ? ((w << sh) | (w >> (32u - sh))) : w;
        rw_u._u32[L] = r;
        fb_u._u32[L] = (r & mask[L]) | (0x40000000u & ~mask[L]);
    }
    const u128 fma_u = spu_fma(fb_u, scale_u, bias_u);
    u128 out_u;
    for (int L = 0; L < 4; ++L)
        out_u._u32[L] = ((fsm_bits >> (3 - L)) & 1u) ? fma_u._u32[L] : rw_u._u32[L];
    sm_save(ls + out_addr, out_u);
}

static inline int sm_unpack_11b30(spu_context* ctx, int options)
{
    u128* const g = ctx->gpr;
    uint8_t* const ls = ctx->ls;
    if (!(options & 1) || !spu__x8_rz() || (_mm_getcsr() & 0xffc0u) != SPU_MXCSR_RZFZ ||
        sm_ls_diag_on() || !ls || g_spu_direct <= 0 ||
        !ctx->steps || (ctx->int_enable && (ctx->event_status & ctx->event_mask)) ||
        ctx->irq_frame)
        return 0;
#define SM_U_HINT(pc) g_spu_stack_reset_hint[((pc) >> 2) & 1023u]
    if (SM_U_HINT(0x11B30) || SM_U_HINT(0x11B58) || SM_U_HINT(0x11C38) ||
        SM_U_HINT(0x11D10) || SM_U_HINT(0x11E18) || SM_U_HINT(0x12050) ||
        SM_U_HINT(0x12088) || SM_U_HINT(0x12118))
        return 0;
#undef SM_U_HINT

    /* Sole caller 0x6F24 -> 0x6F28 -> 0x6F5C / 0x6E40 reads only r0, r1, r80..r91, r126. */
    if ((g[0]._u32[0] & 0x3FFFCu) != 0x06F28u || (g[1]._u32[0] & 15u) != 0u)
        return 0;

    static const uint8_t exp_16500[96] = {
        0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x08, 0x80,0x80,0x80,0x09, 0x80,0x80,0x80,0x0A,
        0x80,0x80,0x80,0x04, 0x80,0x80,0x80,0x05, 0x80,0x80,0x80,0x06, 0x80,0x80,0x80,0x07,
        0x03,0x03,0x03,0x03, 0x07,0x07,0x07,0x07, 0x0B,0x0B,0x0B,0x0B, 0x0F,0x0F,0x0F,0x0F,
        0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x08,0x09,0x0A,0x0B, 0x0C,0x0D,0x0E,0x0F,
        0x10,0x11,0x12,0x13, 0x14,0x15,0x16,0x17, 0x18,0x19,0x1A,0x1B, 0x1C,0x1D,0x1E,0x1F,
        0x00,0x00,0x00,0x00, 0x00,0x00,0x00,0x01, 0x00,0x00,0x00,0x02, 0x00,0x00,0x00,0x03,
    };
    if (memcmp(ls + 0x16500u, exp_16500, 96) != 0) return 0;

    const uint32_t n = g[6]._u32[0];
    if (n == 0u) return 1;
    if (n > 65536u) return 0;

    const uint32_t out_raw = g[3]._u32[0];
    const uint32_t in_byte_base = g[4]._u32[0];
    const uint32_t bit_off = g[5]._u32[0];
    const uint32_t out_stride = g[7]._u32[0];
    const uint32_t desc_lo = g[8]._u32[0] & 0x3FFF0u;
    if ((out_raw & 15u) || out_stride < 16u || out_stride > 4096u || (out_stride & 15u) ||
        in_byte_base >= SPU_LS_SIZE || bit_off >= 4096u || desc_lo > SPU_LS_SIZE - 48u)
        return 0;

    const uint32_t bit_stride = sm_read_be32(ls + desc_lo);
    const uint32_t w0 = ls[desc_lo + 4u], w1 = ls[desc_lo + 5u],
                   w2 = ls[desc_lo + 6u], w3 = ls[desc_lo + 7u];
    const uint32_t off1 = ls[desc_lo + 8u], off2 = ls[desc_lo + 9u], off3 = ls[desc_lo + 10u];
    if (bit_stride > 1024u || w0 > 23u || w1 > 23u || w2 > 23u || w3 > 23u ||
        off1 > 104u || off2 > 104u || off3 > 104u)
        return 0;

    const uint32_t out_lo = out_raw & 0x3FFF0u;
    const uint64_t out_hi64 = (uint64_t)out_lo + (uint64_t)(n - 1u) * out_stride + 16u;
    const uint32_t bit_base = (in_byte_base << 3) + bit_off;
    const uint32_t in_lo = (bit_base >> 3) & 0x3FFF0u;
    const uint64_t in_end64 = (((uint64_t)bit_base + (uint64_t)(n + 7u) * bit_stride + 128u) >> 3) + 32u;
    if (out_hi64 > SPU_LS_SIZE || in_end64 > SPU_LS_SIZE) return 0;

    const uint32_t out_hi = (uint32_t)out_hi64;
    if (sm_overlap_u32(out_lo, out_hi, in_lo, (uint32_t)in_end64)) return 0;
    if (sm_overlap_u32(out_lo, out_hi, desc_lo, desc_lo + 48u)) return 0;
    if (sm_overlap_u32(out_lo, out_hi, 0x16500u, 0x16560u)) return 0;
    for (uint32_t pg = out_lo >> SPU_CODE_PAGE_SHIFT; pg <= (out_hi - 1u) >> SPU_CODE_PAGE_SHIFT; ++pg)
        if (ctx->resident_code_pages[pg >> 6] & (UINT64_C(1) << (pg & 63))) return 0;

    const uint32_t fsm_bits = (uint32_t)(ls[desc_lo + 15u] & 15u);
    const u128 scale_u = sm_load(ls + desc_lo + 0x10u);
    const u128 bias_u  = sm_load(ls + desc_lo + 0x20u);
    const __m128i fmask128 = _mm_setr_epi32(
        (fsm_bits & 8u) ? -1 : 0, (fsm_bits & 4u) ? -1 : 0,
        (fsm_bits & 2u) ? -1 : 0, (fsm_bits & 1u) ? -1 : 0);
    const __m128i scale_m = _mm_and_si128(spu__x8_ld(scale_u), fmask128);
    const __m128i bias_m  = _mm_and_si128(spu__x8_ld(bias_u), fmask128);
    const __m128i abs128 = _mm_set1_epi32(0x7FFFFFFF);
    const __m128i lim128 = _mm_set1_epi32(0x7F7FFFFE);
    const __m128i schk = _mm_max_epu32(_mm_and_si128(scale_m, abs128), _mm_and_si128(bias_m, abs128));
    if (_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpgt_epi32(schk, lim128))) != 0)
        return 0;

    if (options & 2) __atomic_fetch_add(&sm_11b30_n[(n>4u)+(n>16u)+(n>64u)+(n>256u)], 1, __ATOMIC_RELAXED);

    const uint32_t off[4] = { 0u, off1, off2, off3 };
    const uint32_t r25[4] = {
        (fsm_bits & 8u) ? 23u : 0u, (fsm_bits & 4u) ? 23u : 0u,
        (fsm_bits & 2u) ? 23u : 0u, (fsm_bits & 1u) ? 23u : 0u
    };
    const uint32_t mask[4] = {
        ((1u << w0) - 1u) << (23u - w0), ((1u << w1) - 1u) << (23u - w1),
        ((1u << w2) - 1u) << (23u - w2), ((1u << w3) - 1u) << (23u - w3)
    };

    const __m128i mask128 = _mm_setr_epi32((int)mask[0], (int)mask[1], (int)mask[2], (int)mask[3]);
    const __m128i r25_128 = _mm_setr_epi32((int)r25[0], (int)r25[1], (int)r25[2], (int)r25[3]);
    const __m128i off128  = _mm_setr_epi32(0, (int)off1, (int)off2, (int)off3);
    const __m128i two128  = _mm_set1_epi32(0x40000000);
    const __m128i neg0_128 = _mm_set1_epi32((int)0x80000000u);

    const __m256 yscale = _mm256_castsi256_ps(_mm256_broadcastsi128_si256(scale_m));
    const __m256 ybias  = _mm256_castsi256_ps(_mm256_broadcastsi128_si256(bias_m));
    const __m256i yfmask = _mm256_broadcastsi128_si256(fmask128);
    const __m256i ymask  = _mm256_broadcastsi128_si256(mask128);
    const __m256i yr25   = _mm256_broadcastsi128_si256(r25_128);
    const __m256i ytwo   = _mm256_set1_epi32(0x40000000);
    const __m256i y7     = _mm256_set1_epi32(7);
    const __m256i y31    = _mm256_set1_epi32(31);
    const __m256i y32    = _mm256_set1_epi32(32);
    const __m256i yabs   = _mm256_set1_epi32(0x7FFFFFFF);
    const __m256i ylim   = _mm256_set1_epi32(0x7F7FFFFE);
    const __m256i yneg0  = _mm256_set1_epi32((int)0x80000000u);
    const __m256i ybswap = _mm256_setr_epi8(
        3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12,
        3,2,1,0, 7,6,5,4, 11,10,9,8, 15,14,13,12);
    const __m256i yoff_pair = _mm256_setr_epi32(
        0, (int)off1, (int)off2, (int)off3,
        (int)bit_stride, (int)(bit_stride + off1),
        (int)(bit_stride + off2), (int)(bit_stride + off3));

    uint32_t i = 0;
    uint32_t bp = bit_base;
    uint32_t op = out_lo;
    const uint32_t bp_step2 = bit_stride * 2u;
    const uint32_t op_step2 = out_stride * 2u;
    for (; i + 1u < n; i += 2u, bp += bp_step2, op += op_step2) {
        const uint32_t bpb = bp + bit_stride;
        const __m256i yraw = _mm256_shuffle_epi8(_mm256_setr_epi32(
            (int)sm_read_le32(ls + (bp >> 3)),
            (int)sm_read_le32(ls + ((bp + off1) >> 3)),
            (int)sm_read_le32(ls + ((bp + off2) >> 3)),
            (int)sm_read_le32(ls + ((bp + off3) >> 3)),
            (int)sm_read_le32(ls + (bpb >> 3)),
            (int)sm_read_le32(ls + ((bpb + off1) >> 3)),
            (int)sm_read_le32(ls + ((bpb + off2) >> 3)),
            (int)sm_read_le32(ls + ((bpb + off3) >> 3))), ybswap);
        const __m256i ybp = _mm256_add_epi32(_mm256_set1_epi32((int)bp), yoff_pair);
        const __m256i ysh = _mm256_and_si256(_mm256_add_epi32(_mm256_and_si256(ybp, y7), yr25), y31);
        const __m256i yrw = _mm256_or_si256(
            _mm256_sllv_epi32(yraw, ysh),
            _mm256_srlv_epi32(yraw, _mm256_sub_epi32(y32, ysh)));
        const __m256i yfb = _mm256_or_si256(
            _mm256_and_si256(yrw, ymask),
            _mm256_andnot_si256(ymask, ytwo));
        const __m256 yfma = sm_clear_neg0_256(
            _mm256_fmadd_ps(_mm256_castsi256_ps(yfb), yscale, ybias), yneg0);
        const __m256i yfma_i = _mm256_castps_si256(yfma);
        if (__builtin_expect(_mm256_movemask_ps(_mm256_castsi256_ps(
                _mm256_cmpgt_epi32(_mm256_and_si256(yfma_i, yabs), ylim))) != 0, 0)) {
            if (options & 2) __atomic_fetch_add(&sm_11b30_exact, 2, __ATOMIC_RELAXED);
            sm_11b30_vertex_exact(ls, bp, op, off, r25, mask, fsm_bits, scale_u, bias_u);
            sm_11b30_vertex_exact(ls, bpb, op + out_stride, off, r25, mask, fsm_bits, scale_u, bias_u);
            continue;
        }
        const __m256i yout = _mm256_or_si256(
            _mm256_and_si256(yfmask, yfma_i),
            _mm256_andnot_si256(yfmask, yrw));
        const __m256i ybe = _mm256_shuffle_epi8(yout, ybswap);
        _mm_storeu_si128((__m128i*)(ls + op), _mm256_castsi256_si128(ybe));
        _mm_storeu_si128((__m128i*)(ls + op + out_stride), _mm256_extracti128_si256(ybe, 1));
    }
    if (i < n) {
        const __m128i raw1 = sm_swap(_mm_setr_epi32(
            (int)sm_read_le32(ls + (bp >> 3)),
            (int)sm_read_le32(ls + ((bp + off1) >> 3)),
            (int)sm_read_le32(ls + ((bp + off2) >> 3)),
            (int)sm_read_le32(ls + ((bp + off3) >> 3))));
        const __m128i bp1 = _mm_add_epi32(_mm_set1_epi32((int)bp), off128);
        const __m128i sh1 = _mm_and_si128(_mm_add_epi32(_mm_and_si128(bp1, _mm_set1_epi32(7)), r25_128), _mm_set1_epi32(31));
        const __m128i rw1 = _mm_or_si128(
            _mm_sllv_epi32(raw1, sh1),
            _mm_srlv_epi32(raw1, _mm_sub_epi32(_mm_set1_epi32(32), sh1)));
        const __m128i fb1 = _mm_or_si128(
            _mm_and_si128(rw1, mask128),
            _mm_andnot_si128(mask128, two128));
        const __m128 fma1 = sm_clear_neg0_128(
            _mm_fmadd_ps(_mm_castsi128_ps(fb1), _mm_castsi128_ps(scale_m), _mm_castsi128_ps(bias_m)), neg0_128);
        const __m128i fma1_i = _mm_castps_si128(fma1);
        if (__builtin_expect(_mm_movemask_ps(_mm_castsi128_ps(
                _mm_cmpgt_epi32(_mm_and_si128(fma1_i, abs128), lim128))) != 0, 0)) {
            if (options & 2) __atomic_fetch_add(&sm_11b30_exact, 1, __ATOMIC_RELAXED);
            sm_11b30_vertex_exact(ls, bp, op, off, r25, mask, fsm_bits, scale_u, bias_u);
        } else {
            const __m128i out1 = _mm_or_si128(
                _mm_and_si128(fmask128, fma1_i),
                _mm_andnot_si128(fmask128, rw1));
            _mm_storeu_si128((__m128i*)(ls + op), sm_swap(out1));
        }
    }
    return 1;
}
int gt6_native_smoothmesh_11B30(spu_context* ctx)
{
    const int options = sm_options();
    const int done = sm_unpack_11b30(ctx, options);
    if (options & 2) __atomic_fetch_add(&sm_11b30_calls[done], 1, __ATOMIC_RELAXED);
    return done;
}
#else
int gt6_native_smoothmesh_11B30(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_0C250(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_14480(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_0BE38(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_11C38(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_11298(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_11548(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_11590(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_11698(spu_context* ctx) { (void)ctx; return 0; }
#endif
