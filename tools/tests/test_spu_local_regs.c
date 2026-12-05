/* test_spu_local_regs.c - equivalence fuzzer: lifted SPU code WITHOUT (ref) and WITH (opt) spu_lifter.py --local-regs.
 *
 * CLAIM TESTED: for every lifted function, the ref version and the opt version leave the whole spu_context (128
 * registers, the 256 KB local store, pc, status, stop_code, host_depth, the pending-transfer slot, every other field)
 * bit-identical for the same start state, and present the same register state to the runtime at every runtime call
 * (spu_rdch / spu_wrch / spu_stop / spu_drain_call / spu_indirect_branch ...: each mock folds all 128 registers, pc,
 * status, stop_code, host_depth, int_enable, its own id and its arguments into a per-run hash).
 *
 * HOW: prepare_spu_local_regs.py lifts 6 real job modules in two shapes (plain, --merge-chunks), ref and opt, with
 * symbol prefixes ref_<shape>_<part>_ / opt_<shape>_<part>_ (fz_modules.h) and a class table for the coverage report
 * (fz_classes.h: pure math, heavy local-store use, loops, conditional exits, callers of brsl / bisl, reloads after a
 * call, channels, partial-write joins, iohl / addx / dfma, halts, the interrupt switch, bail-outs, kept functions, and
 * NAMED = 9039:0x14548 + the six functions of optimize_pdi_leaves.py). The NAMED functions get --named-iters
 * iterations and each of them must reach compared runs, or the test fails. With the build script's "all" argument
 * the set is every job module of the engine ELF in the plain shape (the shape the game is built from) instead.
 * FOUND WITH IT (2026-12-05): with the registers in locals the compiler worked float ops on constants out at compile
 * time (round to nearest) where the legacy text computes them at run time (round toward zero): 314 mismatches in
 * module fbe88df0b81a. The lifter now passes one operand of each such op through spu_lr_fp() (spu_context.h).
 * Every function registered by both variants is run ONE function per call: g_spu_direct = 0 (every
 * SPU_DIRECT stores the target in ctx->trampoline_fn and returns) and g_spu_depth_guard_limit = 0 (every call bracket
 * goes to the spu_drain_call mock); a direct brsl runs the real callee. The runtime is replaced by deterministic mocks
 * driven by a per-iteration PRNG stream (same stream for ref and opt): a callee-like clobber of r3..r10 (and sometimes
 * r0..r2 and three other registers) and of up to four LS lines after every call. The float fix-up helpers are the real
 * ones (header inline code of spu_helpers.h). The lifted sources are built with -Dgoto="if (fz_tick()) return; else
 * goto": a fuel guard (2000 gotos a run); runs where both variants run out of fuel are discarded, where only one does
 * it is a mismatch. Calls into lifted code sit in SEH __try/__except (a fault discards the pair and skips the function;
 * a fault of only ONE variant is a mismatch). Two MXCSR modes (SPU float mode 0xFFC0 + x87 mark, and 0x1F80), half
 * of the iterations each.
 *
 * NOT COVERED: MXCSR sticky flags after a run, real runtime behaviour behind the mocks (a mock is only a pseudo-random
 * callee), anything that needs more than one function per call (trampoline chains), multi-threading, the interrupt
 * facility beyond what the lifted code does itself with the context fields.
 *
 *   build: tools\tests\build_spu_local_regs.cmd [nodiag|diag] [bringup] [all]
 *   run:   test_spu_local_regs.exe [--iters N (per function and mode, default 24)] [--named-iters N (default 1500)]
 *                                  [--iters-a N (Track A functions: iterations per mode, default 512)]
 *                                  [--iters-a-max N (a Track A function with < 16 compared runs goes on up to N per mode, default 16384)]
 *                                  [--fuel-a N (gotos a Track A run may take, default 2000)]
 *                                  [--small-from-a K (Track A: iterations with (it & 7) >= K use the small loop-counter profile, default 4)]
 *                                  [--seed S] [--only <module part>] [--func 0xADDR] [--min-total N (default 1000000)]
 *                                  [--no-fuel-cmp] [--maxprint N]
 * TRACKS (V2 lifter): every function is classed by its opt text: TRACK_A (loop function, registers in u128 _rN locals),
 * TRACK_B_LS (ls-only helpers), TRACK_B_PLAIN (opt text == ref text), KEPT (legacy text); the summary prints functions /
 * runs / compared / fuel per track and lists the Track A functions with fewer than 16 compared runs.
 * Exit code 1 on any mismatch, any pairing error, a NAMED function without a compared run, a bring-up build (opt lifted
 * without --local-regs: it proves nothing about the option), or when fewer than --min-total iterations were compared. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <intrin.h>
#include "spu_context.h"
#include "spu_helpers.h"

/* The header's call-bracket fast path (SPU_CALL_FAST_PATH) renames these two; the harness defines the real symbols. */
#undef spu_drain_call
#undef spu_img_restore
#undef spu_wrch

void spu_indirect_branch_mt(spu_context* ctx);    /* SPU_USE_DISPATCH_MT dispatcher the lifted sources call */
#include "fz_modules.h"
#include "fz_classes.h"

/* ------------------------------------------------------------------------------------------ runtime globals */
volatile int g_spu_direct = 0;
uint8_t g_spu_stack_reset_hint[1024];
uint32_t g_spu_depth_guard_limit = 0;
int g_spu_ls_watch_n = 0;
unsigned g_spu_stack_reset_count = 0;
volatile int g_spu_wrch_inline = 3;
SPU_THREAD_LOCAL uint32_t g_spu_pch[8];
SPU_THREAD_LOCAL unsigned g_spu_pch_n;

/* the LS watchpoint of the diagnostic build: never armed here (g_spu_ls_watch_n == 0), so these are not reached */
void spu_ls_watch_slow(uint32_t lsa, int is_write, const uint8_t* p, uint32_t pc, uint32_t lr)
{
    (void)lsa; (void)is_write; (void)p; (void)pc; (void)lr;
}
unsigned* spu_ls_watch_list(int* out_n)
{
    static unsigned none[1];
    if (out_n) *out_n = 0;
    return none;
}

/* ------------------------------------------------------------------------------------------ PRNG + hash */
static inline uint64_t sm(uint64_t* s)
{
    uint64_t z = (*s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
#define RND(g) ((uint32_t)(sm(g) >> 16))
static inline uint64_t hmix(uint64_t h, uint64_t w)
{
    h ^= w;
    h *= 0x9E3779B97F4A7C15ull;
    h ^= h >> 32;
    h *= 0xD6E8FEB86659FD93ull;
    return h ^ (h >> 29);
}

static const uint32_t kEdge[] = {
    0x00000000u, 0x80000000u, 0x00000001u, 0x007FFFFFu, 0x00800000u, 0x807FFFFFu, 0x7F800000u, 0xFF800000u,
    0x7FC00000u, 0x7F800001u, 0x7F7FFFFFu, 0x3F800000u, 0xBF800000u, 0x7F000000u, 0x4B000000u, 0x4B7FFFFFu,
    0x00000003u, 0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000001u, 0x0000FFFFu, 0xFFFF0000u, 0x40000000u, 0x34000000u };
#define NEDGE ((uint32_t)(sizeof(kEdge) / sizeof(kEdge[0])))

static uint32_t lane32(uint64_t* g)
{
    const uint32_t k = RND(g) & 7u;
    if (k < 2) return kEdge[RND(g) % NEDGE];
    if (k == 2) return (RND(g) & 0x80000000u) | ((1u + RND(g) % 254u) << 23) | (RND(g) & 0x7FFFFFu);
    return (uint32_t)sm(g);
}

static void gen_reg(uint64_t* g, uint32_t win, const uint32_t* pool, u128* out)
{
    const uint32_t k = RND(g) & 15u;
    if (k < 8) {                                        /* an address inside the window in the preferred word */
        uint32_t a = (RND(g) % 10u < 7u) ? pool[RND(g) & 7u] : win + (RND(g) % 256u) * 16u;
        if (RND(g) % 8u == 0) a += RND(g) & 15u;
        out->_u32[0] = a;
        for (int i = 1; i < 4; i++) out->_u32[i] = lane32(g);
    } else if (k < 11) {                                /* small integers */
        const int same = (RND(g) & 1u);
        const uint32_t s = RND(g) % 9u;
        for (int i = 0; i < 4; i++) out->_u32[i] = same ? s : RND(g) % 9u;
    } else {
        for (int i = 0; i < 4; i++) out->_u32[i] = lane32(g);
    }
}

/* the loop-friendly profile (two iterations of eight): small counts, the same in all four words, or addresses inside
 * the window, so that counted loops and pointer walks end within the fuel */
static void gen_reg_small(uint64_t* g, uint32_t win, const uint32_t* pool, u128* out)
{
    const uint32_t k = RND(g) % 8u;
    if (k < 4) {
        const uint32_t s = (k == 0) ? (1u + RND(g) % 3u) * 16u : RND(g) % 9u;
        for (int i = 0; i < 4; i++) out->_u32[i] = s;
    } else {
        out->_u32[0] = (k < 7) ? pool[RND(g) & 7u] : win + (RND(g) % 256u) * 16u;
        for (int i = 1; i < 4; i++) out->_u32[i] = lane32(g);
    }
}

/* ------------------------------------------------------------------------------------------ registration tables */
typedef struct { uint32_t addr; void (*fn)(spu_context*); } freg;
typedef struct { freg* a; int n, cap; } flist;
static flist* g_regdst;
typedef struct { freg* byaddr; freg* byptr; int n; int dup; } variant;
static variant g_variant[2];

void spu_register_function(uint32_t addr, void (*fn)(spu_context*))
{
    flist* l = g_regdst;
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 4096;
        l->a = (freg*)realloc(l->a, (size_t)l->cap * sizeof(freg));
        if (!l->a) { fprintf(stdout, "out of memory\n"); exit(2); }
    }
    l->a[l->n].addr = addr;
    l->a[l->n].fn = fn;
    l->n++;
}
static int cmp_addr(const void* a, const void* b)
{
    const uint32_t x = ((const freg*)a)->addr, y = ((const freg*)b)->addr;
    return x < y ? -1 : x > y;
}
static int cmp_ptr(const void* a, const void* b)
{
    const uintptr_t x = (uintptr_t)((const freg*)a)->fn, y = (uintptr_t)((const freg*)b)->fn;
    return x < y ? -1 : x > y;
}
static void variant_load(variant* v, void (*reg)(void))
{
    flist l = { 0, 0, 0 };
    g_regdst = &l;
    reg();
    g_regdst = NULL;
    qsort(l.a, (size_t)l.n, sizeof(freg), cmp_addr);
    v->dup = 0;
    for (int i = 1; i < l.n; i++) if (l.a[i].addr == l.a[i - 1].addr) v->dup++;
    v->n = l.n;
    v->byaddr = l.a;
    v->byptr = (freg*)malloc((size_t)(l.n ? l.n : 1) * sizeof(freg));
    memcpy(v->byptr, l.a, (size_t)l.n * sizeof(freg));
    qsort(v->byptr, (size_t)l.n, sizeof(freg), cmp_ptr);
}
static void variant_free(variant* v)
{
    free(v->byaddr);
    free(v->byptr);
    memset(v, 0, sizeof(*v));
}

/* ------------------------------------------------------------------------------------------ observation + mocks */
enum { MK_RDCH = 1, MK_RCHCNT, MK_WRCH, MK_STOP, MK_HALT, MK_IB, MK_IBMT, MK_DRAIN, MK_NOTE, MK_GUARD, MK_HOP, MK_IRQ, MK_N };
static const char* const kMockName[MK_N] = { "", "rdch", "rchcnt", "wrch", "stop", "halt", "indirect_branch", "indirect_branch_mt",
                                              "drain_call", "overlay_note", "depth_guard", "drain_hop", "take_interrupt" };
static int g_cur_var;                 /* 0 = ref, 1 = opt: which table maps trampoline targets */
static uint64_t g_obs, g_nobs;
static uint64_t g_mock;               /* the mock PRNG stream of the current run */
static uint32_t g_win, g_mpool[8];
static long g_fuel;
static long g_fuel_budget = 2000;     /* gotos a run may take (Track A functions: --fuel-a) */
static int g_exhausted;
static uint64_t g_mockcalls[MK_N];
static uint64_t g_unk_tramp;

int fz_tick(void)
{
    if (g_exhausted) return 1;
    if (--g_fuel < 0) { g_exhausted = 1; return 1; }
    return 0;
}

static uint64_t norm_fn(void (*f)(spu_context*), int var)
{
    if (!f) return 0;
    if (f == spu_indirect_branch) return 1;
    if (f == spu_indirect_branch_mt) return 2;
    const variant* v = &g_variant[var];
    int lo = 0, hi = v->n - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) >> 1;
        const uintptr_t p = (uintptr_t)v->byptr[mid].fn;
        if (p == (uintptr_t)f) return 0x100000000ull | v->byptr[mid].addr;
        if (p < (uintptr_t)f) lo = mid + 1; else hi = mid - 1;
    }
    g_unk_tramp++;
    return 0x200000000ull;
}

static void obs_ctx(spu_context* ctx, int id, uint64_t a, uint64_t b)
{
    uint64_t h = hmix(g_obs, (uint64_t)id);
    const uint64_t* p = (const uint64_t*)(const void*)ctx->gpr;
    for (int i = 0; i < 256; i++) h = hmix(h, p[i]);
    h = hmix(h, ctx->pc);
    h = hmix(h, ctx->status);
    h = hmix(h, ctx->stop_code);
    h = hmix(h, ctx->host_depth);
    h = hmix(h, ctx->int_enable);
    h = hmix(h, norm_fn(ctx->trampoline_fn, g_cur_var));
    h = hmix(h, a);
    h = hmix(h, b);
    g_obs = h;
    g_nobs++;
    g_mockcalls[id]++;
}

static void clobber(spu_context* ctx)
{
    uint64_t* g = &g_mock;
    for (int r = 3; r <= 10; r++) gen_reg(g, g_win, g_mpool, &ctx->gpr[r]);
    if (RND(g) & 1u) gen_reg(g, g_win, g_mpool, &ctx->gpr[0]);
    if (RND(g) & 1u) gen_reg(g, g_win, g_mpool, &ctx->gpr[1]);
    if (RND(g) & 1u) gen_reg(g, g_win, g_mpool, &ctx->gpr[2]);
    if (RND(g) & 1u) for (int k = 0; k < 3; k++) gen_reg(g, g_win, g_mpool, &ctx->gpr[11 + RND(g) % 117u]);
    const uint32_t nl = RND(g) % 5u;
    static const int kBase[3] = { 1, 3, 4 };
    for (uint32_t i = 0; i < nl; i++) {
        const uint32_t base = ctx->gpr[kBase[RND(g) % 3u]]._u32[0];
        const uint32_t a = (base + (RND(g) % 9u) * 16u - 64u) & SPU_LS_MASK & ~0xFu;
        for (int k = 0; k < 4; k++) {
            const uint32_t v = lane32(g);
            ctx->ls[a + 4 * k + 0] = (uint8_t)(v >> 24);
            ctx->ls[a + 4 * k + 1] = (uint8_t)(v >> 16);
            ctx->ls[a + 4 * k + 2] = (uint8_t)(v >> 8);
            ctx->ls[a + 4 * k + 3] = (uint8_t)v;
        }
    }
}

u128 spu_rdch(spu_context* ctx, uint32_t channel)
{
    obs_ctx(ctx, MK_RDCH, channel, 0);
    u128 v;
    gen_reg(&g_mock, g_win, g_mpool, &v);
    return v;
}
uint32_t spu_rchcnt(spu_context* ctx, uint32_t channel)
{
    obs_ctx(ctx, MK_RCHCNT, channel, 0);
    return RND(&g_mock) % 5u;
}
void spu_wrch(spu_context* ctx, uint32_t channel, u128 value)
{
    obs_ctx(ctx, MK_WRCH, channel, hmix(value._u32[0] | ((uint64_t)value._u32[1] << 32), value._u32[2] | ((uint64_t)value._u32[3] << 32)));
}
void spu_stop(spu_context* ctx)
{
    obs_ctx(ctx, MK_STOP, ctx->stop_code, ctx->status);
    const uint32_t c = ctx->stop_code;
    if (c == 0x100u || c == 0x110u || c == 0x111u) {
        if (RND(&g_mock) & 1u) {
            ctx->status = SPU_STATUS_RUNNING;
            clobber(ctx);
        }
    }
}
void spu_halt(spu_context* ctx)
{
    obs_ctx(ctx, MK_HALT, 0, 0);
}
void spu_indirect_branch(spu_context* ctx)
{
    obs_ctx(ctx, MK_IB, ctx->pc, 0);
    ctx->trampoline_fn = NULL;
    clobber(ctx);
}
void spu_indirect_branch_mt(spu_context* ctx)
{
    obs_ctx(ctx, MK_IBMT, ctx->pc, 0);
    ctx->trampoline_fn = NULL;
    clobber(ctx);
}
void spu_drain_call(spu_context* ctx, uint32_t return_pc)
{
    obs_ctx(ctx, MK_DRAIN, return_pc, 0);
    ctx->trampoline_fn = NULL;
    clobber(ctx);
    ctx->pc = return_pc;
}
void spu_img_restore(spu_context* ctx, int32_t saved_img)
{
    ctx->image_id = ctx->module_img_a00 ? ctx->module_img_a00 : saved_img;
}
void spu_overlay_note_ls_write(spu_context* ctx, uint32_t lsa, uint32_t size)
{
    (void)ctx;     /* issued from inside a store helper: not a point where the registers are published */
    g_obs = hmix(hmix(hmix(g_obs, MK_NOTE), lsa), size);
    g_nobs++;
    g_mockcalls[MK_NOTE]++;
}
void spu_depth_guard(spu_context* ctx)
{
    obs_ctx(ctx, MK_GUARD, 0, 0);
}
void spu_drain_hop(spu_context* ctx, void (*fn)(spu_context*))
{
    obs_ctx(ctx, MK_HOP, norm_fn(fn, g_cur_var), 0);
}
void (*spu_take_interrupt(spu_context* ctx, void (*tf)(spu_context*)))(spu_context*)
{
    obs_ctx(ctx, MK_IRQ, norm_fn(tf, g_cur_var), 0);
    return tf;
}

/* ------------------------------------------------------------------------------------------ one run */
typedef struct {
    uint64_t obs, nobs;
    long fuel;
    int exhausted, fault;
    unsigned code;
} runres;

static int call_guarded(void (*fn)(spu_context*), spu_context* c, unsigned* code)
{
    __try {
        fn(c);
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
    return 0;
}

static void run_one(void (*fn)(spu_context*), spu_context* ctx, int var, int mode, uint64_t mockseed, uint32_t win, int intsw, runres* r)
{
    g_cur_var = var;
    g_obs = 0xCBF29CE484222325ull;
    g_nobs = 0;
    g_mock = mockseed;
    g_win = win;
    for (int i = 0; i < 8; i++) g_mpool[i] = win + (RND(&g_mock) % 256u) * 16u;
    g_fuel = g_fuel_budget;
    g_exhausted = 0;
    g_spu_intsw = intsw;
    memset(r, 0, sizeof(*r));
    if (mode == 0) { _mm_setcsr(SPU_MXCSR_RZFZ); spu__rz_mark(1); }
    else           { _mm_setcsr(0x1F80u);       spu__rz_mark(0); }
    r->fault = call_guarded(fn, ctx, &r->code);
    _mm_setcsr(0x1F80u);
    spu__rz_mark(0);
    if (r->fault && r->code == EXCEPTION_STACK_OVERFLOW) _resetstkoflw();
    r->obs = g_obs;
    r->nobs = g_nobs;
    r->fuel = g_fuel;
    r->exhausted = g_exhausted;
}

/* ------------------------------------------------------------------------------------------ context compare */
typedef struct { size_t off; size_t size; const char* name; } fieldinfo;
#define FI(f) { offsetof(spu_context, f), sizeof(((spu_context*)0)->f), #f }
static const fieldinfo kFields[] = {
    FI(pc), FI(status), FI(stop_code), FI(image_id), FI(decrementer), FI(srr0), FI(event_status), FI(event_mask),
    FI(mfc_lsa), FI(mfc_eah), FI(mfc_eal), FI(mfc_size), FI(mfc_tag), FI(mfc_tag_mask), FI(mfc_tag_status), FI(resv_ea),
    FI(resv_valid), FI(atomic_stat), FI(host_depth), FI(steps), FI(int_enable), FI(irq_saved), FI(irq_resume_pc),
    FI(irq_gpr), FI(resident_code_pages), FI(trampoline_fn), FI(ch_out_mbox), FI(ch_in_mbox), FI(ch_out_intr_mbox),
    FI(ch_sig_notify), FI(list_stall_mask), FI(list_stall_stat), FI(drain_ret_pc), FI(dcache_id), FI(dcache_residency),
    FI(resident_code), FI(resv_line), FI(rcv_evt), FI(module_img_a00), FI(policy_mode), FI(coh_live_line) };

static void hex16(char* out, const uint8_t* p)
{
    const uint32_t* w = (const uint32_t*)(const void*)p;
    sprintf(out, "%08X_%08X_%08X_%08X", w[0], w[1], w[2], w[3]);
}

/* returns 0 when equal; else fills `why` with the first difference(s) */
static int cmp_ctx(spu_context* a, spu_context* b, char* why, size_t cap)
{
    uint8_t* const als = a->ls;
    uint8_t* const bls = b->ls;
    void (*const atf)(spu_context*) = a->trampoline_fn;
    void (*const btf)(spu_context*) = b->trampoline_fn;
    const uint64_t na = norm_fn(atf, 0), nb = norm_fn(btf, 1);
    a->ls = b->ls = NULL;
    a->trampoline_fn = (void (*)(spu_context*))(uintptr_t)na;
    b->trampoline_fn = (void (*)(spu_context*))(uintptr_t)nb;
    int diff = 0;
    why[0] = 0;
    if (memcmp(a, b, sizeof(*a)) != 0) {
        diff = 1;
        size_t n = 0;
        const uint8_t* pa = (const uint8_t*)a;
        const uint8_t* pb = (const uint8_t*)b;
        int shown = 0;
        for (int r = 0; r < 128 && shown < 6; r++) {
            if (memcmp(&a->gpr[r], &b->gpr[r], 16) != 0) {
                char x[40], y[40];
                hex16(x, (const uint8_t*)&a->gpr[r]);
                hex16(y, (const uint8_t*)&b->gpr[r]);
                n += (size_t)snprintf(why + n, cap - n, "gpr[%d] ref=%s opt=%s; ", r, x, y);
                shown++;
            }
        }
        const size_t lso = offsetof(spu_context, ls_store);
        for (size_t i = 0; i < SPU_LS_SIZE && n + 160 < cap; i++) {
            if (pa[lso + i] != pb[lso + i]) {
                const size_t q = i & ~(size_t)15;
                char x[40], y[40];
                hex16(x, pa + lso + q);
                hex16(y, pb + lso + q);
                n += (size_t)snprintf(why + n, cap - n, "LS[0x%05X] (byte +%d) ref=%s opt=%s; ", (unsigned)q, (int)(i - q), x, y);
                break;
            }
        }
        for (size_t f = 0; f < sizeof(kFields) / sizeof(kFields[0]) && n + 160 < cap; f++) {
            if (memcmp(pa + kFields[f].off, pb + kFields[f].off, kFields[f].size) != 0) {
                if (kFields[f].size <= 8) {
                    uint64_t x = 0, y = 0;
                    memcpy(&x, pa + kFields[f].off, kFields[f].size);
                    memcpy(&y, pb + kFields[f].off, kFields[f].size);
                    n += (size_t)snprintf(why + n, cap - n, "%s ref=0x%llX opt=0x%llX; ", kFields[f].name, (unsigned long long)x, (unsigned long long)y);
                } else {
                    n += (size_t)snprintf(why + n, cap - n, "%s differs; ", kFields[f].name);
                }
            }
        }
        if (n == 0) {
            for (size_t i = 0; i < sizeof(*a); i++)
                if (pa[i] != pb[i]) { snprintf(why, cap, "ctx+0x%zX ref=%02X opt=%02X (unnamed field)", i, pa[i], pb[i]); break; }
        }
    }
    a->ls = als; b->ls = bls;
    a->trampoline_fn = atf; b->trampoline_fn = btf;
    return diff;
}

/* ------------------------------------------------------------------------------------------ driver */
typedef struct { uint64_t funcs, runs, compared, fuel, fault, mism; } stat6;
static uint64_t g_seed = 0x5EEDF00D12345ull;
static int g_iters = 24, g_named_iters = 1500;
static int g_maxprint = 20, g_printed = 0, g_fuelcmp = 1;
static int g_named_seen = 0, g_named_empty = 0;
static uint64_t g_cls_funcs[FZ_NCLASSES], g_cls_cmp[FZ_NCLASSES];
static int g_iters_a_max = 16384;      /* Track A: iterations per mode a function may take until it has 16 compared runs (--iters-a-max) */
static long g_fuel_a = 2000;          /* gotos a Track A run may take (--fuel-a) */
static int g_iters_a = 512;           /* iterations per float mode of every Track A function (--iters-a) */
static int g_small_from_a = 4;         /* Track A: iterations with (it & 7) >= this use the small loop-counter-like profile */

/* per track: 0 = TRACK_A, 1 = TRACK_B_LS, 2 = TRACK_B_PLAIN, 3 = KEPT (legacy text), 4 = none (should not happen) */
enum { TK_A, TK_LS, TK_PLAIN, TK_KEPT, TK_NONE, TK_N };
static const char* const kTrackName[TK_N] = { "TRACK_A", "TRACK_B_LS", "TRACK_B_PLAIN", "KEPT", "NO_TRACK" };
static stat6 g_trk[TK_N];
typedef struct { const char* part; const char* shape; uint32_t addr; uint64_t cmp, fuel, runs; } arec;
static arec* g_arec;
static int g_narec, g_caparec;

static int class_bit(const char* name)
{
    for (int c = 0; c < FZ_NCLASSES; c++) if (!strcmp(fz_class_names[c], name)) return c;
    printf("class %s missing from fz_classes.h (re-run prepare_spu_local_regs.py)\n", name);
    exit(2);
}

static unsigned class_of(const char* part, const char* shape, uint32_t addr)
{
    /* rows of one (part, shape) are contiguous and sorted by address */
    static int lo_cache = -1, hi_cache = -1;
    static const char *cp, *cs;
    if (cp != part || cs != shape || lo_cache < 0) {
        lo_cache = hi_cache = -1;
        for (int i = 0; i < FZ_NCLASSENT; i++) {
            if (!strcmp(fz_classes[i].part, part) && !strcmp(fz_classes[i].shape, shape)) {
                if (lo_cache < 0) lo_cache = i;
                hi_cache = i;
            } else if (lo_cache >= 0) break;
        }
        cp = part; cs = shape;
        if (lo_cache < 0) { lo_cache = 0; hi_cache = -1; }
    }
    int lo = lo_cache, hi = hi_cache;
    while (lo <= hi) {
        const int mid = (lo + hi) >> 1;
        if (fz_classes[mid].addr == addr) return fz_classes[mid].cls;
        if (fz_classes[mid].addr < addr) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}

static void gen_state(spu_context* A, uint64_t* g, uint32_t addr, int it, uint32_t win, int small_from, int is_a)
{
    const int ptr_words = is_a && (it & 7) >= small_from;
    uint32_t pool[8];
    for (int i = 0; i < 8; i++) pool[i] = win + (RND(g) % 256u) * 16u;
    if (ptr_words) for (int i = 0; i < 8; i++) pool[i] = win + (RND(g) % 4u) * 16u;    /* few distinct addresses: they meet */
    if ((it & 7) >= small_from) for (int r = 0; r < 128; r++) gen_reg_small(g, win, pool, &A->gpr[r]);
    else               for (int r = 0; r < 128; r++) gen_reg(g, win, pool, &A->gpr[r]);
    if (it == 0 || (it % 64) == 0) {
        for (size_t i = 0; i < SPU_LS_SIZE; i += 8) {
            const uint64_t v = sm(g);
            memcpy(&A->ls[i], &v, 8);
        }
    }
    for (uint32_t i = 0; i < 4096; i += 4) {
        const uint32_t v = lane32(g);
        memcpy(&A->ls[win + i], &v, 4);
    }
    if (ptr_words) {
        /* Track A loops that walk a pointer to an end value read from memory (cmp r6, [r12]) only end if the stored word
         * equals the pointer after some steps: store pointer-like words (a window address from the pool plus a small
         * multiple of 4) in half of the window words, so the same pool addresses the registers hold can meet them */
        for (uint32_t i = 0; i < 4096; i += 4)
            if (RND(g) & 1u) {
                const uint32_t v = pool[RND(g) & 7u] + 4u * (RND(g) % 16u);
                memcpy(&A->ls[win + i], &v, 4);
            }
    }
    A->pc = addr;
    A->status = SPU_STATUS_RUNNING;
    A->stop_code = 0;
    A->host_depth = (uint32_t)((it >> 1) & 1);
    A->steps = 1;
    A->image_id = 7;
    A->irq_saved = (RND(g) % 8u == 0) ? 1 : 0;
    A->irq_frame = NULL;
    A->trampoline_fn = NULL;
    const uint32_t ev = RND(g) % 16u;
    if (ev < 2) {                                   /* an event is pending with interrupts enabled */
        A->int_enable = 1;
        A->event_mask = RND(g) | 1u;
        A->event_status = A->event_mask & (RND(g) | 1u);
    } else if (ev == 2) {                           /* enabled, nothing pending */
        A->int_enable = 1;
        A->event_mask = RND(g);
        A->event_status = 0;
    } else if (ev == 3) {                           /* pending but masked off / disabled */
        A->int_enable = 0;
        A->event_mask = RND(g);
        A->event_status = RND(g);
    } else {
        A->int_enable = 0;
        A->event_mask = 0;
        A->event_status = 0;
    }
    memset(A->resident_code_pages, 0, sizeof(A->resident_code_pages));
    if (RND(g) % 4u == 0) {
        for (uint32_t p = 0; p < 4; p++)
            if (RND(g) & 1u) {
                const uint32_t pg = (win >> SPU_CODE_PAGE_SHIFT) + p;
                A->resident_code_pages[pg >> 6] |= UINT64_C(1) << (pg & 63);
            }
    }
}

int main(int argc, char** argv)
{
    const char* only = NULL;
    long long min_total = 1000000;
    int has_func = 0;
    uint32_t func = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iters") && i + 1 < argc) g_iters = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--named-iters") && i + 1 < argc) g_named_iters = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--iters-a") && i + 1 < argc) g_iters_a = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--iters-a-max") && i + 1 < argc) g_iters_a_max = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fuel-a") && i + 1 < argc) g_fuel_a = atol(argv[++i]);
        else if (!strcmp(argv[i], "--small-from-a") && i + 1 < argc) g_small_from_a = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) g_seed = _strtoui64(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--only") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "--func") && i + 1 < argc) { func = (uint32_t)strtoul(argv[++i], NULL, 0); has_func = 1; }
        else if (!strcmp(argv[i], "--min-total") && i + 1 < argc) min_total = _strtoi64(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--maxprint") && i + 1 < argc) g_maxprint = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--no-fuel-cmp")) g_fuelcmp = 0;
        else { printf("usage: %s [--iters N] [--iters-a N] [--iters-a-max N] [--fuel-a N] [--small-from-a K] [--named-iters N] [--seed S] [--only part] [--func 0xADDR] [--min-total N] [--no-fuel-cmp] [--maxprint N]\n", argv[0]); return 2; }
    }
    /* lifted code prints HALT-ASSERT lines to stderr: keep them out of the report */
    (void)freopen("NUL", "w", stderr);
    setvbuf(stdout, NULL, _IOLBF, 4096);

    spu_context* A = (spu_context*)_aligned_malloc(sizeof(spu_context), 64);
    spu_context* B = (spu_context*)_aligned_malloc(sizeof(spu_context), 64);
    if (!A || !B) { printf("out of memory\n"); return 2; }
    spu_context_init(A, 0);
    spu_context_init(B, 0);
    g_spu_direct = 0;
    g_spu_depth_guard_limit = 0;
    memset(g_spu_stack_reset_hint, 0, sizeof(g_spu_stack_reset_hint));

    stat6 tot = { 0 };
    int pairing_errors = 0;
    unsigned long long total_dup = 0;
    const unsigned long long t0 = GetTickCount64();
    printf("test_spu_local_regs: iters=%d (NAMED functions %d) per function and mode, seed=0x%llX, sizeof(spu_context)=%zu, SPU_NO_LS_DIAG=%d\n",
           g_iters, g_named_iters, (unsigned long long)g_seed, sizeof(spu_context),
#if defined(SPU_NO_LS_DIAG) && SPU_NO_LS_DIAG
           1
#else
           0
#endif
           );
    if (FZ_BRINGUP) printf("BRING-UP BUILD: opt was lifted WITHOUT --local-regs (the same code as ref); this run says nothing about the option\n");
    else            printf("opt = spu_lifter.py --local-regs: %d functions promoted in the opt lifts\n", FZ_PROMOTED_TOTAL);

    for (int mi = 0; mi < FZ_NMODULES; mi++) {
        const fz_module* M = &fz_modules[mi];
        if (only && !strstr(M->part, only)) continue;
        variant_load(&g_variant[0], M->reg_ref);
        variant_load(&g_variant[1], M->reg_opt);
        const variant* R = &g_variant[0];
        const variant* O = &g_variant[1];
        stat6 ms = { 0 };
        int ri = 0, oi = 0;
        if (R->dup || O->dup) {
            printf("PAIRING ERROR %s %s: duplicate addresses ref=%d opt=%d\n", M->part, M->shape, R->dup, O->dup);
            pairing_errors++;
        }
        while (ri < R->n || oi < O->n) {
            freg fr = { 0, 0 }, fo = { 0, 0 };
            if (ri < R->n && (oi >= O->n || R->byaddr[ri].addr < O->byaddr[oi].addr)) {
                if (pairing_errors < 20) printf("PAIRING ERROR %s %s: 0x%X only in ref\n", M->part, M->shape, R->byaddr[ri].addr);
                pairing_errors++; ri++; continue;
            }
            if (oi < O->n && (ri >= R->n || O->byaddr[oi].addr < R->byaddr[ri].addr)) {
                if (pairing_errors < 20) printf("PAIRING ERROR %s %s: 0x%X only in opt\n", M->part, M->shape, O->byaddr[oi].addr);
                pairing_errors++; oi++; continue;
            }
            fr = R->byaddr[ri++];
            fo = O->byaddr[oi++];
            if (has_func && fr.addr != func) continue;
            const uint32_t addr = fr.addr;
            const unsigned cls = class_of(M->part, M->shape, addr);
            uint64_t f_cmp = 0, f_fuel = 0, f_fault = 0, f_mism = 0, f_runs = 0;
            ms.funcs++;
            const int is_named = (cls & (1u << class_bit("NAMED"))) != 0;
            int trk = TK_NONE;
            if (cls & (1u << class_bit("KEPT"))) trk = TK_KEPT;
            else if (cls & (1u << class_bit("TRACK_A"))) trk = TK_A;
            else if (cls & (1u << class_bit("TRACK_B_LS"))) trk = TK_LS;
            else if (cls & (1u << class_bit("TRACK_B_PLAIN"))) trk = TK_PLAIN;
            int n_it = 2 * (is_named ? g_named_iters : g_iters);
            if (trk == TK_A && n_it < 2 * g_iters_a) n_it = 2 * g_iters_a;
            g_fuel_budget = (trk == TK_A) ? g_fuel_a : 2000;
            const int small_from = (trk == TK_A) ? g_small_from_a : 6;
            /* Track A: a function that has fewer than 16 compared runs after its n_it iterations goes on (up to
             * 2 * --iters-a-max) until it has 16: loops that end only for special register / memory values */
            const int n_lim = (trk == TK_A && 2 * g_iters_a_max > n_it) ? 2 * g_iters_a_max : n_it;
            for (int it = 0; it < n_lim; it++) {
                if (it >= n_it && f_cmp >= 16) break;
                const int mode = it & 1;
                uint64_t gs = hmix(hmix(hmix(g_seed, (uint64_t)mi * 0x10001u + 7u), addr), (uint64_t)it);
                const uint64_t mockseed = hmix(gs, 0xABCDEFull);
                uint64_t g = gs;
                const uint32_t win = (1u + RND(&g) % 62u) * 0x1000u;
                const int intsw = (int)(RND(&g) & 1u);
                gen_state(A, &g, addr, it, win, small_from, trk == TK_A);
                /* B = copy of A */
                uint8_t* const bls = B->ls;
                memcpy(B, A, sizeof(*A));
                B->ls = bls;
                (void)bls;
                B->ls = B->ls_store;
                runres rr, ro;
                run_one(fr.fn, A, 0, mode, mockseed, win, intsw, &rr);
                run_one(fo.fn, B, 1, mode, mockseed, win, intsw, &ro);
                f_runs++;
                if (rr.fault || ro.fault) {
                    f_fault++;
                    if (rr.fault != ro.fault) {
                        f_mism++;
                        if (g_printed < g_maxprint) {
                            g_printed++;
                            printf("MISMATCH %s %s 0x%X it=%d seed=0x%llX: fault only in %s (code 0x%X)\n", M->part, M->shape, addr, it,
                                   (unsigned long long)g_seed, rr.fault ? "ref" : "opt", rr.fault ? rr.code : ro.code);
                        }
                    }
                    break;      /* function skipped for the rest of the run */
                }
                if (rr.exhausted != ro.exhausted) {
                    f_mism++;
                    if (g_printed < g_maxprint) {
                        g_printed++;
                        printf("MISMATCH %s %s 0x%X it=%d seed=0x%llX mode=%d: fuel exhausted only in %s\n", M->part, M->shape, addr, it,
                               (unsigned long long)g_seed, mode, rr.exhausted ? "ref" : "opt");
                    }
                    continue;
                }
                if (rr.exhausted) { f_fuel++; continue; }
                f_cmp++;
                char why[1600];
                const int cd = cmp_ctx(A, B, why, sizeof(why));
                int bad = 0;
                if (rr.obs != ro.obs || rr.nobs != ro.nobs) {
                    bad = 1;
                    if (g_printed < g_maxprint) {
                        g_printed++;
                        printf("MISMATCH %s %s 0x%X it=%d seed=0x%llX mode=%d: runtime-call observation ref=%016llX (%llu calls) opt=%016llX (%llu calls)%s%s\n",
                               M->part, M->shape, addr, it, (unsigned long long)g_seed, mode,
                               (unsigned long long)rr.obs, (unsigned long long)rr.nobs, (unsigned long long)ro.obs, (unsigned long long)ro.nobs,
                               cd ? "; final ctx also differs: " : "", cd ? why : "");
                    }
                } else if (cd) {
                    bad = 1;
                    if (g_printed < g_maxprint) {
                        g_printed++;
                        printf("MISMATCH %s %s 0x%X it=%d seed=0x%llX mode=%d: final ctx: %s\n", M->part, M->shape, addr, it,
                               (unsigned long long)g_seed, mode, why);
                    }
                } else if (g_fuelcmp && rr.fuel != ro.fuel) {
                    bad = 1;
                    if (g_printed < g_maxprint) {
                        g_printed++;
                        printf("MISMATCH %s %s 0x%X it=%d seed=0x%llX mode=%d: fuel-left ref=%ld opt=%ld (different number of gotos)\n", M->part,
                               M->shape, addr, it, (unsigned long long)g_seed, mode, rr.fuel, ro.fuel);
                    }
                }
                if (bad) f_mism++;
            }
            ms.runs += f_runs; ms.compared += f_cmp; ms.fuel += f_fuel; ms.fault += f_fault; ms.mism += f_mism;
            for (int c = 0; c < FZ_NCLASSES; c++)
                if (cls & (1u << c)) { g_cls_funcs[c]++; g_cls_cmp[c] += f_cmp; }
            g_trk[trk].funcs++; g_trk[trk].runs += f_runs; g_trk[trk].compared += f_cmp; g_trk[trk].fuel += f_fuel;
            g_trk[trk].fault += f_fault; g_trk[trk].mism += f_mism;
            if (trk == TK_A) {
                if (g_narec == g_caparec) {
                    g_caparec = g_caparec ? g_caparec * 2 : 1024;
                    g_arec = (arec*)realloc(g_arec, (size_t)g_caparec * sizeof(arec));
                    if (!g_arec) { printf("out of memory\n"); return 2; }
                }
                g_arec[g_narec].part = M->part; g_arec[g_narec].shape = M->shape; g_arec[g_narec].addr = addr;
                g_arec[g_narec].cmp = f_cmp; g_arec[g_narec].fuel = f_fuel; g_arec[g_narec].runs = f_runs;
                g_narec++;
            }
            if (is_named) {
                g_named_seen++;
                if (!f_cmp) g_named_empty++;
                printf("  named %s %s 0x%X: runs=%llu compared=%llu fuel=%llu fault=%llu mismatches=%llu classes=0x%X\n", M->part, M->shape, addr,
                       (unsigned long long)f_runs, (unsigned long long)f_cmp, (unsigned long long)f_fuel, (unsigned long long)f_fault,
                       (unsigned long long)f_mism, cls);
            }
        }
        printf("module %s %-6s: functions=%llu runs=%llu compared=%llu fuel=%llu fault=%llu mismatches=%llu\n", M->part, M->shape,
               (unsigned long long)ms.funcs, (unsigned long long)ms.runs, (unsigned long long)ms.compared, (unsigned long long)ms.fuel,
               (unsigned long long)ms.fault, (unsigned long long)ms.mism);
        tot.funcs += ms.funcs; tot.runs += ms.runs; tot.compared += ms.compared; tot.fuel += ms.fuel; tot.fault += ms.fault; tot.mism += ms.mism;
        total_dup += (unsigned long long)(R->dup + O->dup);
        variant_free(&g_variant[0]);
        variant_free(&g_variant[1]);
    }
    for (int c = 0; c < FZ_NCLASSES; c++)
        printf("class %-10s: functions=%llu compared=%llu\n", fz_class_names[c], (unsigned long long)g_cls_funcs[c], (unsigned long long)g_cls_cmp[c]);
    printf("tracks (opt text kind of every function):\n");
    for (int k = 0; k < TK_N; k++) {
        if (k == TK_NONE && !g_trk[k].funcs) continue;
        printf("track %-14s: functions=%llu runs=%llu compared=%llu fuel=%llu fault=%llu mismatches=%llu\n", kTrackName[k],
               (unsigned long long)g_trk[k].funcs, (unsigned long long)g_trk[k].runs, (unsigned long long)g_trk[k].compared,
               (unsigned long long)g_trk[k].fuel, (unsigned long long)g_trk[k].fault, (unsigned long long)g_trk[k].mism);
    }
    {
        int z = 0, lt = 0, shown = 0;
        for (int i = 0; i < g_narec; i++) { if (g_arec[i].cmp == 0) z++; if (g_arec[i].cmp < 16) lt++; }
        printf("TRACK_A coverage: iters-a=%d fuel-a=%ld small-from-a=%d; %d functions, %d with ZERO compared runs, %d with fewer than 16 compared runs"
               " (fuel-exhausted runs of Track A: %llu of %llu)\n", g_iters_a, g_fuel_a, g_small_from_a, g_narec, z, lt,
               (unsigned long long)g_trk[TK_A].fuel, (unsigned long long)g_trk[TK_A].runs);
        for (int i = 0; i < g_narec && shown < 40; i++)
            if (g_arec[i].cmp < 16) {
                shown++;
                printf("  A-LOW %s %s 0x%X: runs=%llu compared=%llu fuel=%llu%s\n", g_arec[i].part, g_arec[i].shape, g_arec[i].addr,
                       (unsigned long long)g_arec[i].runs, (unsigned long long)g_arec[i].cmp, (unsigned long long)g_arec[i].fuel,
                       g_arec[i].cmp == 0 ? " ZERO" : "");
            }
        if (lt > shown) printf("  ... and %d more with fewer than 16 compared runs\n", lt - shown);
    }
    printf("runtime calls observed:");
    for (int k = 1; k < MK_N; k++) printf(" %s=%llu", kMockName[k], (unsigned long long)g_mockcalls[k]);
    printf("\n");
    if (g_unk_tramp) printf("note: %llu trampoline targets not found in the variant's own table\n", (unsigned long long)g_unk_tramp);
    const unsigned long long ms_all = GetTickCount64() - t0;
    printf("total: functions=%llu runs=%llu compared=%llu fuel=%llu fault=%llu mismatches=%llu pairing_errors=%d time=%.1f s\n",
           (unsigned long long)tot.funcs, (unsigned long long)tot.runs, (unsigned long long)tot.compared, (unsigned long long)tot.fuel,
           (unsigned long long)tot.fault, (unsigned long long)tot.mism, pairing_errors, (double)ms_all / 1000.0);
    if (tot.compared)
        printf("projected time for 1,000,000 compared iterations: %.0f s\n", (double)ms_all / 1000.0 * 1000000.0 / (double)tot.compared);
    printf("NAMED functions: %d fuzzed, %d without a compared run\n", g_named_seen, g_named_empty);
    int fail = 0;
    if (tot.mism) fail = 1;
    if (pairing_errors) fail = 1;
    if ((long long)tot.compared < min_total) fail = 1;
    if (g_named_empty) fail = 1;
    if (!only && !has_func && g_named_seen == 0) fail = 1;       /* a whole run must have met the NAMED functions */
    if (FZ_BRINGUP) fail = 1;
    if (fail) {
        printf("FAIL test_spu_local_regs: %llu compared iterations, %llu mismatches, %d pairing errors%s%s%s\n", (unsigned long long)tot.compared,
               (unsigned long long)tot.mism, pairing_errors, (long long)tot.compared < min_total ? " (fewer than --min-total)" : "",
               (g_named_empty || (!only && !has_func && g_named_seen == 0)) ? " (a NAMED function without a compared run)" : "",
               FZ_BRINGUP ? " (bring-up build: opt is ref code)" : "");
        return 1;
    }
    printf("PASS test_spu_local_regs: %llu compared iterations, 0 mismatches\n", (unsigned long long)tot.compared);
    return 0;
}
