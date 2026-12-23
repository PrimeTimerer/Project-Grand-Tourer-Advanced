#ifndef GT6_PIPELINE_0204_H
#define GT6_PIPELINE_0204_H
#include "gt6_img249_0194.h"
#if defined(GT6_PIPE_0204_STAGED) && GT6_IMG249_BODY_0192_SIMD && \
    defined(SPU_ASSUME_RZ) && SPU_ASSUME_RZ && defined(SPU_MXCSR_RZFZ)
#define GT6_PIPE204_ACTIVE 1
#include "gt6_job_0189.h"

/* Each pinned producer consumes four vertices per turn. The two packed
 * kernels and their exact live-in slices are emitted by the build helper.
 * A slot has one writer. The guest context never crosses to a worker. */
enum { PIPE204_REGS=80, PIPE204_GROUPS=24, PIPE204_SEED=3 };
#ifdef GT6_PIPE210_GENERATED
enum { PIPE204_CAPACITY=32 };
#else
enum { PIPE204_CAPACITY=PIPE204_GROUPS };
#endif
typedef struct {
    unsigned pair, src, dst, ctr, step, high, low, span;
    unsigned order[8];
    void (*seed)(u128*,const u128*,uint32_t);
    void (*compute)(u128*,const u128*,u128*,uint32_t);
    void (*owner)(spu_context*,uint32_t);
    int (*entry)(const u128*,const u128*);
#ifdef GT6_PIPE208_GENERATED
    void (*startup)(u128*,const u128*);
    int (*finish)(u128*,const u128*,int);
#endif
} gt6_pipe_ops204;
static const gt6_pipe_ops204 pipe204_ops_13220;
static const gt6_pipe_ops204 pipe204_ops_13790;

typedef struct {
    u128 g[PIPE204_REGS];
    unsigned pair, first, count;
    u128 rows[(PIPE204_CAPACITY+PIPE204_SEED)*8];
} gt6_pipe_input204;
typedef struct {
    u128 join[PIPE204_REGS], final[PIPE204_REGS];
    unsigned flags;
    u128 stores[PIPE204_CAPACITY*8];
} gt6_pipe_output204;
typedef struct {
    const gt6_pipe_ops204* ops;
    spu_context* ctx;
    unsigned pitch, in, out, first, count;
} gt6_pipe_owner204;

static inline u128 pipe204_advance(u128 cursor,u128 step,uint32_t n)
{
    return spu__x8_st(_mm_add_epi32(spu__x8_ld(cursor),
        _mm_mullo_epi32(spu__x8_ld(step),_mm_set1_epi32((int)n))));
}

static uint32_t pipe204_seal_rows(const gt6_pipe_owner204* t,gt6_pipe_input204* input)
{
    const gt6_pipe_ops204* op=t->ops;
    input->first=t->first;
    input->count=t->count;
    input->pair=op->pair;
    const uint32_t start=t->first-op->span;
    const uint32_t n=4u*(op->span+t->count), fields=1u+op->pair;
    for (uint32_t i=0;i<n;++i) {
        const uint32_t ea=t->in+(start*4u+i)*t->pitch;
        input->rows[i*fields]=spu_ls_read128(t->ctx,ea);
        if (op->pair) input->rows[i*fields+1]=spu_ls_read128(t->ctx,ea+16u);
    }
    return (uint32_t)offsetof(gt6_pipe_input204,rows)+16u*n*fields;
}

static uint32_t pipe204_seal(const void* ptr,void* data,uint32_t capacity)
{
    const gt6_pipe_owner204* t=ptr;
    gt6_pipe_input204* input=data;
    if (capacity<sizeof *input) return 0;
    memcpy(input->g,t->ctx->gpr,sizeof input->g);
    return pipe204_seal_rows(t,input);
}

static inline uint32_t pipe204_compute(const void* data,uint32_t bytes,void* result,
                                       uint32_t capacity,int early)
{
    const gt6_pipe_input204* input=data;
    gt6_pipe_output204* output=result;
    const unsigned limit=early==2 ? PIPE204_CAPACITY : PIPE204_GROUPS;
    if (bytes<offsetof(gt6_pipe_input204,rows) || capacity<sizeof *output ||
        input->pair>1 || !input->count || input->count>limit || input->first>64u) return 0;
    const gt6_pipe_ops204* op=input->pair ? &pipe204_ops_13790 : &pipe204_ops_13220;
    const uint32_t fields=4u*(1u+input->pair);
    if (input->first<op->span || input->first+input->count>64u ||
        bytes!=offsetof(gt6_pipe_input204,rows)+(input->count+op->span)*fields*16u) return 0;
    /* The seed is a backwards slice of earlier owner instructions. Their
     * exceptions are already included in owner FP state at the join. */
    const unsigned saved=_mm_getcsr();
    _mm_setcsr(SPU_MXCSR_RZFZ);
#ifdef GT6_PIPE208_GENERATED
    if (early) {
        memset(output->join,0,sizeof output->join);
        op->startup(output->join,input->g);
    } else
#else
    (void)early;
#endif
        memcpy(output->join,input->g,sizeof output->join);
    const u128* rows=input->rows;
#ifdef GT6_PIPE210_GENERATED
    if (early==2) {
        /* Immutable bytes remain in SPU byte order for the owner's witness.
         * Decode in the worker's private scratch, two quadwords at a time. */
        static SPU_THREAD_LOCAL u128 decoded[(PIPE204_CAPACITY+PIPE204_SEED)*8];
        const __m128i word_swap=_mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
        const __m256i swap=_mm256_broadcastsi128_si256(word_swap);
        const unsigned total=(input->count+op->span)*fields;
        for (unsigned i=0;i<total;i+=2u) {
            const __m256i data_pair=_mm256_loadu_si256((const __m256i*)(rows+i));
            _mm256_storeu_si256((__m256i*)(decoded+i),_mm256_shuffle_epi8(data_pair,swap));
        }
        rows=decoded;
    }
#endif
    op->seed(output->join,rows,input->first-op->span);
    memcpy(output->final,output->join,sizeof output->final);
    _mm_setcsr(SPU_MXCSR_RZFZ);
    op->compute(output->final,rows+op->span*fields,output->stores,input->count);
    output->flags=_mm_getcsr() & 63u;
    _mm_setcsr(saved);
    return (uint32_t)offsetof(gt6_pipe_output204,stores)+input->count*fields*16u;
}

static uint32_t pipe204_work(const void* data,uint32_t bytes,void* result,uint32_t capacity)
{
    return pipe204_compute(data,bytes,result,capacity,0);
}

/* Run synchronously under the executor's successful single try-lock. The
 * seed rows may have been overwritten by the owner's prefix; validate those
 * through the entire live register set at the join, not by re-reading them. */
static int pipe204_match(const void* ptr,const void* data,uint32_t bytes)
{
    const gt6_pipe_owner204* t=ptr;
    const gt6_pipe_ops204* op=t->ops;
    const gt6_pipe_input204* input=data;
    const unsigned fields=1u+op->pair;
    if (bytes!=offsetof(gt6_pipe_input204,rows)+64u*(op->span+t->count)*fields ||
        input->first!=t->first || input->count!=t->count || input->pair!=op->pair) return 0;
    const u128* row=input->rows+4u*op->span*fields;
    __m128i diff=_mm_setzero_si128();
    for (unsigned j=0;j<4u*t->count;++j) {
        const uint32_t ea=t->in+(4u*t->first+j)*t->pitch;
        diff=_mm_or_si128(diff,_mm_xor_si128(spu__x8_ld(spu_ls_read128(t->ctx,ea)),spu__x8_ld(*row++)));
        if (op->pair) diff=_mm_or_si128(diff,
            _mm_xor_si128(spu__x8_ld(spu_ls_read128(t->ctx,ea+16u)),spu__x8_ld(*row++)));
    }
    return _mm_testz_si128(diff,diff);
}

static int pipe204_stores(const gt6_pipe_owner204* t,const gt6_pipe_output204* result,int verify)
{
    const unsigned fields=1u+t->ops->pair, n=4u*fields;
    for (unsigned i=0;i<t->count;++i) {
        const uint32_t base=t->out+4u*(i+t->first)*t->pitch;
        for (unsigned j=0;j<n;++j) {
            const unsigned at=t->ops->order[j];
            const uint32_t ea=base+(at/fields)*t->pitch+(at%fields)*16u;
            const u128* value=result->stores+i*n+at;
            if (verify) {
                const u128 actual=spu_ls_read128(t->ctx,ea);
                if (memcmp(&actual,value,16u)) return 0;
            } else spu_ls_write128(t->ctx,ea,*value);
        }
    }
    return 1;
}

static SPU_THREAD_LOCAL int pipe204_local=-1,pipe204_mode;
static inline void pipe204_config(void)
{
    if (pipe204_local>=0) return;
    const char* local=getenv("GT6_BODY_LOCAL_0204");
    const char* mode=getenv("GT6_JOB_PIPE_0204");
    pipe204_local=!local || strcmp(local,"0");
    pipe204_mode=mode && (!strcmp(mode,"1") || !strcmp(mode,"2")) ? mode[0]-'0' : 0;
}

static inline int pipe204_span(unsigned pitch,unsigned width,unsigned n,unsigned in,unsigned out)
{
    if (((in|out|pitch)&15u) || pitch<width || pitch>4096u) return 0;
    const unsigned span=(4u*n-1u)*pitch+width;
    return span<=SPU_LS_SIZE && in<=SPU_LS_SIZE-span && out<=SPU_LS_SIZE-span;
}

static inline int pipe204_code(const spu_context* ctx,unsigned out,unsigned span)
{
    for (unsigned page=out>>SPU_CODE_PAGE_SHIFT;page<=((out+span-1u)>>SPU_CODE_PAGE_SHIFT);++page)
        if (ctx->resident_code_pages[page>>6] & (UINT64_C(1)<<(page&63u))) return 1;
    return 0;
}

#ifdef GT6_PIPE208_GENERATED
typedef struct {
    gt6_pipe_owner204 task;
    u128 args[4];
} gt6_pipe_owner208;

static uint32_t pipe208_work(const void* data,uint32_t bytes,void* result,uint32_t capacity)
{
    return pipe204_compute(data,bytes,result,capacity,1);
}

static int pipe208_startup_input(const gt6_pipe_owner208* early,gt6_pipe_input204* input)
{
    const spu_context* ctx=early->task.ctx;
    const u128 high=spu_ls_read128(ctx,0x165A0u), low=spu_ls_read128(ctx,0x165B0u);
    if (!gt6_img249_unpack_0194_on(ctx,high,low)) return 0;
    const uint32_t matrix=early->args[3]._u32[0];
    memcpy(input->g+3,early->args,sizeof early->args);
    for (unsigned i=0;i<4u;++i) input->g[7u+i]=spu_ls_read128(ctx,matrix+i*16u);
    input->g[11]=high;
    input->g[12]=low;
    return 1;
}

static uint32_t pipe208_seal(const void* ptr,void* data,uint32_t capacity)
{
    const gt6_pipe_owner208* early=ptr;
    gt6_pipe_input204* input=data;
    if (capacity<sizeof *input || !pipe208_startup_input(early,input)) return 0;
    return pipe204_seal_rows(&early->task,input);
}

#ifdef GT6_PIPE210_GENERATED
#include "gt6_pipe_0210.h"
#endif

static SPU_THREAD_LOCAL int pipe208_enabled=-1;
static inline void gt6_pipe208_offer(spu_context* ctx)
{
#ifdef GT6_PIPE210_GENERATED
    if (pipe210_enabled==1) return;
#endif
    if (pipe208_enabled<0) {
        const char* mode=getenv("GT6_JOB_LEAD_0208");
        pipe208_enabled=mode && !strcmp(mode,"1");
    }
    const unsigned split=gt6_job200_split;
    if (!pipe208_enabled || (split & GT6_JOB_SPLIT_MASK)!=GT6_JOB204_SPLIT) return;
    pipe204_config();
    if (!pipe204_mode || !gt6_img249_body_0192_on(ctx) ||
        (_mm_getcsr() & ~63u)!=SPU_MXCSR_RZFZ) return;
    const u128* g=ctx->gpr;
    const uint32_t vertices=g[3]._u32[0];
    const uint32_t pitch=g[5]._u32[0], matrix=g[6]._u32[0];
    if (vertices<192u || vertices>256u || (vertices & 3u) ||
        (matrix & 15u) || matrix>SPU_LS_SIZE-64u ||
        !spu_xsbh(spu_ceqbi(g[9],0))._u16[0]) return;
    const unsigned pair=!spu_xsbh(spu_ceqbi(g[8],0))._u16[0];
    const gt6_pipe_ops204* op=pair ? &pipe204_ops_13790 : &pipe204_ops_13220;
    const unsigned n=vertices/4u, width=16u*(1u+pair);
    /* 61D8/61F0 integer source address, then the selected 6260/6278 edge.
     * Keep all lanes: they flow through the original loop's inductions. */
    const u128 base=spu_a(spu_ila(0x21720),spu_sf(spu_ila(0x21F0),spu_link(0x61F0)));
    const u128 start=spu_a(spu_a(spu_mpyh(g[5],g[4]),spu_mpyu(g[4],g[5])),base);
    const unsigned out=start._u32[0], in=out+4u*op->span*pitch;
    if (out>=SPU_LS_SIZE || in<out || !pipe204_span(pitch,width,n,in,out) ||
        pipe204_code(ctx,out,(vertices-1u)*pitch+width)) return;
    const unsigned count=n/3u;
    const gt6_pipe_owner208 early={{op,ctx,pitch,in,out,n-count,count},
                                  {start,g[5],g[3],g[6]}};
    (void)gt6_job208_offer(ctx,vertices,pair,pipe208_work,pipe208_seal,&early,count);
}
#endif

static inline int gt6_pipe204(spu_context* ctx,const gt6_pipe_ops204* op)
{
    const u128* g=ctx->gpr;
    const unsigned n=g[op->ctr]._u32[0];
    if (n<16u || n>64u) return 0;
    pipe204_config();
    const int split=gt6_job200_split!=0;
    if (split ? (!pipe204_mode || n<48u ||
                 (gt6_job200_split & GT6_JOB_SPLIT_MASK)!=GT6_JOB204_SPLIT) : !pipe204_local) return 0;
    if (!gt6_img249_body_0192_on(ctx) ||
        !gt6_img249_unpack_0194_on(ctx,g[op->high],g[op->low]) ||
        (ctx->pc != (op->pair ? 0x13790u : 0x13220u)) ||
        (_mm_getcsr() & ~63u) != SPU_MXCSR_RZFZ) return 0;
    const unsigned pitch=g[4]._u32[0], in=g[op->src]._u32[0], out=g[op->dst]._u32[0];
    const unsigned width=16u*(1u+op->pair);
    if (!pipe204_span(pitch,width,n,in,out) ||
        g[op->step]._u32[0]!=4u*pitch ||
        g[op->pair ? 54 : 65]._u32[0]!=2u*pitch || g[op->pair ? 51 : 64]._u32[0]!=3u*pitch ||
        (op->pair && (g[53]._u32[0]!=pitch+16u || g[52]._u32[0]!=2u*pitch+16u ||
                     g[47]._u32[0]!=3u*pitch+16u))) return 0;
    const unsigned span=(4u*n-1u)*pitch+width;
    /* Preserve code-store callbacks at their exact guest register boundary. */
    if (pipe204_code(ctx,out,span)) return 0;

    if (!split) { op->owner(ctx,n); return 1; }
    if ((in<out && in+span>out) || g[op->pair ? 32 : 50]._u32[0]) return 0;
#ifdef GT6_PIPE208_GENERATED
    int early=0;
    const int early_enabled=pipe208_enabled==1
#ifdef GT6_PIPE210_GENERATED
        || pipe210_enabled==1
#endif
        ;
    const uint64_t id=early_enabled ? gt6_job208_detach(ctx,4u*n,op->pair,&early) :
        gt6_job204_detach(ctx,4u*n);
#else
    const int early=0;
    const uint64_t id=gt6_job204_detach(ctx,4u*n);
#endif
    if (!id) return 0;
#ifdef GT6_PIPE210_GENERATED
    const int wide=early && pipe210_enabled==1;
    const unsigned count=wide ? n/2u : n/3u;
    gt6_batch204_match match=wide ? pipe210_match : pipe204_match;
#else
    const unsigned count=n/3u;
    gt6_batch204_match match=pipe204_match;
#endif
    const gt6_pipe_owner204 task={op,ctx,pitch,in,out,n-count,count};
    if (!early && !gt6_job204_activate(id,pipe204_work,pipe204_seal,&task,count)) {
        gt6_job204_finish(id,0,op->pair);
        op->owner(ctx,n);
        return 1;
    }
    op->owner(ctx,task.first);
    static SPU_THREAD_LOCAL gt6_pipe_output204 result;
    const unsigned expected=(unsigned)offsetof(gt6_pipe_output204,stores)+count*(1u+op->pair)*64u;
    const int hit=gt6_job204_take(id,&result,expected,match,&task);
    unsigned status;
    if (hit<=0 || !op->entry(ctx->gpr,result.join)) {
        status=hit ? 2u : 3u;
        op->owner(ctx,count);
    } else if (pipe204_mode==2) {
        const unsigned prev=_mm_getcsr();
        _mm_setcsr(prev & ~63u);
        op->owner(ctx,count);
        const unsigned now=_mm_getcsr();
        _mm_setcsr(now | (prev & 63u));
        const int same=
#ifdef GT6_PIPE208_GENERATED
            early ? op->finish(ctx->gpr,result.final,1) :
#endif
            !memcmp(ctx->gpr,result.final,sizeof result.final);
        status=(now&63u)==result.flags && same &&
            pipe204_stores(&task,&result,1) ? 1u : 4u;
    } else {
        (void)pipe204_stores(&task,&result,0);
#ifdef GT6_PIPE208_GENERATED
        if (early) (void)op->finish(ctx->gpr,result.final,0);
        else
#endif
            memcpy(ctx->gpr,result.final,sizeof result.final);
        _mm_setcsr(_mm_getcsr()|result.flags);
        status=1;
    }
    gt6_job204_finish(id,status,op->pair);
    return 1;
}
#else
#define GT6_PIPE204_ACTIVE 0
#endif
#endif
