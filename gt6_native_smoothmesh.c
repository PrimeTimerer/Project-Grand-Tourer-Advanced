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

/* Both new entries are after their original prologues. Never speculate
 * across SPU_DIRECT. Each writes one aligned Q per vertex. */
static int sm_stream_ok(const spu_context* ctx, unsigned pc, uint32_t base, uint32_t n,
                        uint32_t s, unsigned ahead)
{
    if (!(sm_options() & 1) || !ctx->ls || g_spu_direct <= 0 || !ctx->steps ||
        (ctx->int_enable && (ctx->event_status & ctx->event_mask)) || ctx->irq_frame ||
        g_spu_ls_rdiag || g_spu_ls_wdiag || g_spu_stack_reset_hint[(pc >> 2) & 1023u] ||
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
#else
int gt6_native_smoothmesh_11298(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_11548(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_11590(spu_context* ctx) { (void)ctx; return 0; }
int gt6_native_smoothmesh_11698(spu_context* ctx) { (void)ctx; return 0; }
#endif
