/* Pinned lifted 13220/13790 producers and the real native upper path. */
#include "input_source_0206.inc"
#include "pipeline204.inc"

enum { OWNERS207 = 8, CASES206 = 51 };
static unsigned owners206 = 4;
static split_loop0200 const loops206[] = {pipe_split_13220, pipe_split_13790};
static struct {
    spu_context ctx;
    uint8_t ls[SPU_LS_SIZE];
    unsigned fp;
} cases206[3][OWNERS207][CASES206];

static unsigned loop206(unsigned owner, unsigned i)
{
    return (owner / 2u + i) & 1u;
}

static uint32_t vertices206(unsigned owner, unsigned i)
{
    return 192u + 4u * ((i + 8u * owner) % 17u);
}

void test_pipe_prepare206(unsigned arm, unsigned count)
{
    const unsigned fp = _mm_getcsr();
    for (unsigned owner = 0; owner < owners206; ++owner) {
        for (unsigned i = 0; i < count; ++i) {
            const uint32_t n = vertices206(owner, i);
            spu_context* const ctx = &cases206[arm][owner][i].ctx;
            seed_split0200(ctx, cases206[arm][owner][i].ls, loop206(owner, i), n);
            /* Different vehicles must seal different bytes even at the same
             * loop site and extent. Keep the source finite for both loops. */
            split_rng0200 = 0xc206605u + 0x10001u * owner + i;
            for (uint32_t at = 0; at < n * UPPER188_STRIDE; at += 16u)
                spu_ls_write128(ctx, SOURCE0200 + at, finite_split0200());
            ctx->spu_id = owner + 1u;
            ctx->resident_ovl = (int)owner + 1;
        }
    }
    _mm_setcsr(fp);
}

void test_pipe_init206(void)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 3;
}

void test_pipe_owners207(unsigned n)
{
    owners206 = n <= OWNERS207 ? n : 0;
}

int test_pipe_owner206(unsigned arm, unsigned owner, unsigned count)
{
    spu__rz_mark(1);
    for (unsigned i = 0; i < count; ++i) {
        const unsigned loop = loop206(owner, i);
        spu_context* const ctx = &cases206[arm][owner][i].ctx;
        _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
        continuations0200 = 0;
        ctx->pc = 0x4030u;
        gt6_job189_enter(ctx);
        ctx->pc = 0x99d0u;
        gt6_job189_select(ctx);
        enter_split0200(ctx, loop, vertices206(owner, i));
        loops206[loop](ctx);
        --ctx->host_depth;
        ctx->pc = 0x9a38u;
        gt6_native_smoothmesh_upper_0188(ctx);
        upper188_enter_leaf(ctx);
        const int leaf = gt6_native_smoothmesh_14480(ctx);
        gt6_job189_leave(ctx);
        if (!leaf || continuations0200 != 1u || sm_upper.id || sm_book189.id || gt6_job200_split)
            return 0;
        cases206[arm][owner][i].fp = _mm_getcsr();
    }
    return 1;
}

unsigned test_pipe_compare206(unsigned count, uint64_t* vertices, unsigned arm)
{
    unsigned mismatches = 0;
    *vertices = 0;
    for (unsigned owner = 0; owner < owners206; ++owner) {
        for (unsigned i = 0; i < count; ++i) {
            const spu_context* const a = &cases206[0][owner][i].ctx;
            const spu_context* const b = &cases206[arm][owner][i].ctx;
            *vertices += vertices206(owner, i);
            const int fp = cases206[0][owner][i].fp != cases206[arm][owner][i].fp;
            const int regs = memcmp(a->gpr, b->gpr, sizeof a->gpr) != 0;
            const int ls = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0;
            if (fp || regs || ls || a->pc != b->pc || a->host_depth != b->host_depth) {
                fprintf(stderr, "DIFF owner=%u case=%u loop=%u fp=%d regs=%d ls=%d pc=%x/%x depth=%u/%u\n",
                    owner, i, loop206(owner, i), fp, regs, ls, a->pc, b->pc,
                    (unsigned)a->host_depth, (unsigned)b->host_depth);
                ++mismatches;
            }
        }
    }
    return mismatches;
}

void test_pipe_stats206(uint64_t counts[8])
{
    for (unsigned i = 0; i < 8; ++i)
        counts[i] = __atomic_load_n(sm_pipe204_stats + i, __ATOMIC_RELAXED);
}

#ifdef GT6_PIPE208_GENERATED
#ifdef GT6_PIPE210_GENERATED
void test_boundary210(int open);
#endif
enum { LEAD208_BASE=0x25720, LEAD208_MATRIX=0x16900 };

static void lead208_seed(spu_context* ctx,unsigned loop,unsigned owner,unsigned i)
{
    const uint32_t n=vertices206(owner,i);
    const uint32_t span=(n+12u)*UPPER188_STRIDE;
    split_rng0200=0x208b449u+loop+0x10001u*owner+i;
    for (uint32_t at=0;at<span;at+=16u) spu_ls_write128(ctx,LEAD208_BASE+at,finite_split0200());
    for (uint32_t at=0;at<64u;at+=16u) spu_ls_write128(ctx,LEAD208_MATRIX+at,finite_split0200());
    spu_ls_write128(ctx,0x165A0u,spu__x8_st(_mm_setr_epi32(0x08090a0b,0x18191a1b,0x0c0d0e0f,0x1c1d1e1f)));
    spu_ls_write128(ctx,0x165B0u,spu__x8_st(_mm_setr_epi32(0x00010203,0x10111213,0x04050607,0x14151617)));
    ctx->gpr[16]=spu_pref_u32(LEAD208_MATRIX);
    ctx->dcache_residency=0;
}

static void lead208_args(spu_context* ctx,unsigned pair)
{
    ctx->gpr[3]=ctx->gpr[83];
    ctx->gpr[4]=spu_pref_u32(0);
    ctx->gpr[5]=ctx->gpr[92];
    ctx->gpr[6]=ctx->gpr[16];
    ctx->gpr[7]=ctx->gpr[93];
    ctx->gpr[8]=spu_pref_u32(pair);
    ctx->gpr[9]=spu_pref_u32(0);
}

static void lead208_startup(spu_context* ctx,unsigned pair)
{
    const u128 count=ctx->gpr[3];
    ctx->gpr[3]=spu_a(spu_ila(0x21720u),spu_sf(spu_ila(0x21F0u),spu_link(0x61F0u)));
    ctx->gpr[4]=ctx->gpr[5];
    ctx->gpr[5]=count;
    ++ctx->host_depth;
    ctx->gpr[0]=spu_link(0x9A38u);
    (pair ? test_pipe_startup_13790 : test_pipe_startup_13220)(ctx);
    ctx->pc=pair ? 0x13790u : 0x13220u;
}

int test_pipe_owner208(unsigned arm,unsigned owner,unsigned count)
{
    spu__rz_mark(1);
    for (unsigned i=0;i<count;++i) {
        const unsigned loop=loop206(owner,i);
        spu_context* const ctx=&cases206[arm][owner][i].ctx;
        _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
        continuations0200=0;
        ctx->pc=0x4030u;
        gt6_job189_enter(ctx);
#ifdef GT6_PIPE210_GENERATED
        test_boundary210(1);
#endif
        ctx->pc=0x99D0u;
        gt6_job189_select(ctx);
#ifdef GT6_PIPE210_GENERATED
        ctx->gpr[58]=spu_rotqbyi(spu_ila(loop*32u),2);
        ctx->gpr[69]=spu_ila(0xffff);
        ctx->gpr[80]=spu_pref_u32(0);
        gt6_pipe210_offer(ctx);
#endif
        lead208_args(ctx,loop);
        gt6_pipe208_offer(ctx);
        lead208_startup(ctx,loop);
        loops206[loop](ctx);
        --ctx->host_depth;
        ctx->pc=0x9A38u;
        gt6_native_smoothmesh_upper_0188(ctx);
        gt6_job189_leave(ctx);
#ifdef GT6_PIPE210_GENERATED
        test_boundary210(0);
#endif
        if (continuations0200!=1u || sm_upper.id || sm_book189.id || gt6_job200_split)
            return 0;
        cases206[arm][owner][i].fp=_mm_getcsr();
    }
    return 1;
}

void test_pipe_prepare208(unsigned arm,unsigned count)
{
    test_pipe_prepare206(arm,count);
    for (unsigned owner=0;owner<owners206;++owner)
        for (unsigned i=0;i<count;++i)
            lead208_seed(&cases206[arm][owner][i].ctx,loop206(owner,i),owner,i);
}

unsigned test_pipe_startup208(void)
{
    unsigned verified=0;
    const unsigned prior=_mm_getcsr();
    for (unsigned pair=0;pair<2u;++pair) {
        const gt6_pipe_ops204* op=pair ? &pipe204_ops_13790 : &pipe204_ops_13220;
        for (unsigned i=0;i<17u;++i) {
            const unsigned n=48u+i, count=n/3u;
            spu_context* const ctx=&cases206[0][0][i].ctx;
            seed_split0200(ctx,cases206[0][0][i].ls,pair,4u*n);
            lead208_seed(ctx,pair,0u,i);
            lead208_args(ctx,pair);
            gt6_pipe_owner208 early={{op,ctx,UPPER188_STRIDE,
                LEAD208_BASE+4u*op->span*UPPER188_STRIDE,LEAD208_BASE,n-count,count},
                {spu_a(spu_ila(0x21720u),spu_sf(spu_ila(0x21F0u),spu_link(0x61F0u))),
                 ctx->gpr[5],ctx->gpr[3],ctx->gpr[6]}};
            gt6_pipe_input204 packet_early,packet_late;
            gt6_pipe_output204 a,b;
            const uint32_t bytes=pipe208_seal(&early,&packet_early,sizeof packet_early);
            lead208_startup(ctx,pair);
            const uint32_t late=pipe204_seal(&early.task,&packet_late,sizeof packet_late);
            const uint32_t out_a=pipe208_work(&packet_early,bytes,&a,sizeof a);
            const uint32_t out_b=pipe204_work(&packet_late,late,&b,sizeof b);
            if (!bytes || bytes!=late || !out_a || out_a!=out_b || a.flags!=b.flags ||
                !op->entry(a.join,b.join) || !op->finish(a.final,b.final,1) ||
                memcmp(a.stores,b.stores,out_a-(unsigned)offsetof(gt6_pipe_output204,stores)) ||
                !pipe204_match(&early.task,&packet_early,bytes)) break;
            const uint32_t witness=early.task.in+4u*early.task.first*early.task.pitch;
            ctx->ls[witness]^=1u;
            if (pipe204_match(&early.task,&packet_early,bytes)) break;
            ctx->ls[witness]^=1u;
            /* The worker must use its frozen matrix. A different owner
             * startup must be visible in the eventual live-register check. */
            spu_ls_write128(ctx,LEAD208_MATRIX,spu_pref_u32(0));
            ctx->gpr[16]=spu_pref_u32(LEAD208_MATRIX);
            lead208_args(ctx,pair);
            lead208_startup(ctx,pair);
            const uint32_t modified=pipe204_seal(&early.task,&packet_late,sizeof packet_late);
            if (pipe204_work(&packet_late,modified,&b,sizeof b)!=out_b ||
                op->entry(a.join,b.join)) break;
            spu_ls_write128(ctx,0x165A0u,spu_pref_u32(0));
            if (pipe208_seal(&early,&packet_early,sizeof packet_early)) break;
            ++verified;
        }
    }
    _mm_setcsr(prior);
    return verified;
}

void test_pipe_stats208(uint64_t counts[5])
{
    for (unsigned i=0;i<5u;++i)
        counts[i]=__atomic_load_n(sm_pipe208_stats+i,__ATOMIC_RELAXED);
}
#else
int test_pipe_owner208(unsigned arm,unsigned owner,unsigned count)
{
    (void)arm;
    (void)owner;
    (void)count;
    return 0;
}
void test_pipe_prepare208(unsigned arm,unsigned count) { (void)arm; (void)count; }
unsigned test_pipe_startup208(void) { return 0; }
void test_pipe_stats208(uint64_t counts[5]) { memset(counts,0,5u*sizeof(*counts)); }
#endif
