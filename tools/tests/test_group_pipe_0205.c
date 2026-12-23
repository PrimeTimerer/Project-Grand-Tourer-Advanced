/* Pinned lifted 13220/13790 producers and the real native upper path. */
#include "group_pipe_source_0205.inc"
#include "pipeline204.inc"

enum { OWNERS205 = 2, CASES205 = 51 };
static split_loop0200 const loops205[] = {pipe_split_13220, pipe_split_13790};
static struct {
    spu_context ctx;
    uint8_t ls[SPU_LS_SIZE];
    unsigned fp;
} cases205[2][OWNERS205][CASES205];

static unsigned loop205(unsigned owner, unsigned i)
{
    return (owner + i) & 1u;
}

static uint32_t vertices205(unsigned owner, unsigned i)
{
    return 192u + 4u * ((i + 8u * owner) % 17u);
}

void test_pipe_prepare205(unsigned arm, unsigned count)
{
    const unsigned fp = _mm_getcsr();
    for (unsigned owner = 0; owner < OWNERS205; ++owner) {
        for (unsigned i = 0; i < count; ++i) {
            const uint32_t n = vertices205(owner, i);
            spu_context* const ctx = &cases205[arm][owner][i].ctx;
            seed_split0200(ctx, cases205[arm][owner][i].ls, loop205(owner, i), n);
            /* Different vehicles must seal different bytes even at the same
             * loop site and extent. Keep the source finite for both loops. */
            split_rng0200 = 0xc205605u + 0x10001u * owner + i;
            for (uint32_t at = 0; at < n * UPPER188_STRIDE; at += 16u)
                spu_ls_write128(ctx, SOURCE0200 + at, finite_split0200());
            ctx->spu_id = owner + 1u;
            ctx->resident_ovl = (int)owner + 1;
        }
    }
    _mm_setcsr(fp);
}

void test_pipe_init205(void)
{
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 3;
}

int test_pipe_owner205(unsigned arm, unsigned owner, unsigned count)
{
    spu__rz_mark(1);
    for (unsigned i = 0; i < count; ++i) {
        const unsigned loop = loop205(owner, i);
        spu_context* const ctx = &cases205[arm][owner][i].ctx;
        _mm_setcsr(SPU_MXCSR_RZFZ | 4u);
        continuations0200 = 0;
        ctx->pc = 0x4030u;
        gt6_job189_enter(ctx);
        ctx->pc = 0x99d0u;
        gt6_job189_select(ctx);
        enter_split0200(ctx, loop, vertices205(owner, i));
        loops205[loop](ctx);
        --ctx->host_depth;
        ctx->pc = 0x9a38u;
        gt6_native_smoothmesh_upper_0188(ctx);
        upper188_enter_leaf(ctx);
        const int leaf = gt6_native_smoothmesh_14480(ctx);
        gt6_job189_leave(ctx);
        if (!leaf || continuations0200 != 1u || sm_upper.id || sm_book189.id || gt6_job200_split)
            return 0;
        cases205[arm][owner][i].fp = _mm_getcsr();
    }
    return 1;
}

unsigned test_pipe_compare205(unsigned count, uint64_t* vertices)
{
    unsigned mismatches = 0;
    *vertices = 0;
    for (unsigned owner = 0; owner < OWNERS205; ++owner) {
        for (unsigned i = 0; i < count; ++i) {
            const spu_context* const a = &cases205[0][owner][i].ctx;
            const spu_context* const b = &cases205[1][owner][i].ctx;
            *vertices += vertices205(owner, i);
            const int fp = cases205[0][owner][i].fp != cases205[1][owner][i].fp;
            const int regs = memcmp(a->gpr, b->gpr, sizeof a->gpr) != 0;
            const int ls = memcmp(a->ls, b->ls, SPU_LS_SIZE) != 0;
            if (fp || regs || ls || a->pc != b->pc || a->host_depth != b->host_depth) {
                fprintf(stderr, "DIFF owner=%u case=%u loop=%u fp=%d regs=%d ls=%d pc=%x/%x depth=%u/%u\n",
                    owner, i, loop205(owner, i), fp, regs, ls, a->pc, b->pc,
                    (unsigned)a->host_depth, (unsigned)b->host_depth);
                ++mismatches;
            }
        }
    }
    return mismatches;
}

void test_pipe_stats205(uint64_t counts[8])
{
    for (unsigned i = 0; i < 8; ++i)
        counts[i] = __atomic_load_n(sm_pipe204_stats + i, __ATOMIC_RELAXED);
}
