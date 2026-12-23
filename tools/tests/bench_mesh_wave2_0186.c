/* Windows standalone owner-cycle micro-screen, four alternating AB/BA pairs.
 * Compile this C11 TU with /O2 /W4 /WX -mavx2 -mfma -ffp-contract=off
 * /DSPU_DIRECT_TAILCALLS=1 and /Ips3recomp/runtime/spu. Link its object with
 * gt6_wave2_0186.cpp, gt6_vspu_executor.cpp, gt6_work_scheduler.cpp and
 * gt6_vehicle_hub.cpp compiled as C++17. This TU supplies registration stubs. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <inttypes.h>
#include "../../src/gt6_wave2_0186.h"

static uint64_t bench_issue(uint32_t pc, w2_compute fn, const void* input,
    uint32_t bytes, uint32_t cost);
static uint32_t bench_take(uint64_t ticket, void* output, uint32_t capacity);
#ifndef GT6_WAVE2_LINK
#define GT6_WAVE2_LINK
#endif
#define gt6_wave2_issue bench_issue
#define gt6_wave2_take bench_take
#include "../../src/gt6_native_smoothmesh.c"
#undef gt6_wave2_issue
#undef gt6_wave2_take

#ifndef g_spu_trampoline_fn
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
#endif
volatile int g_spu_direct = 1;
int g_spu_ls_watch_n;
uint8_t g_spu_stack_reset_hint[1024];
void spu_indirect_branch(spu_context* ctx) { (void)ctx; abort(); }
void spu_direct_init(void) {}
#ifndef WAVE2_COUPLED_FIXTURE
void rsx_w2_register(const rsx_w2_host* host) { (void)host; }
#endif
void spu_wave2_register(w2_image_fn sink) { (void)sink; }
void gcm_wave2_put_register(w2_put_fn sink) { (void)sink; }
void gcm_wave2_register(w2_wait_fn sink) { (void)sink; }

typedef struct {
    uint32_t attempts, posted, ready, missed;
    uint64_t attempted_vertices, bytes_in, bytes_out;
} bench_work;
static bench_work work;

static uint64_t bench_issue(uint32_t pc, w2_compute fn, const void* input,
    uint32_t bytes, uint32_t cost)
{
    ++work.attempts;
    work.attempted_vertices += sm_read_le32(input);
    work.bytes_in += bytes;
    const uint64_t ticket = gt6_wave2_issue(pc, fn, input, bytes, cost);
    work.posted += ticket != 0;
    return ticket;
}
static uint32_t bench_take(uint64_t ticket, void* output, uint32_t capacity)
{
    const uint32_t bytes = gt6_wave2_take(ticket, output, capacity);
    work.ready += bytes != 0;
    work.missed += bytes == 0;
    work.bytes_out += bytes;
    return bytes;
}

enum { VERTICES = 1537, ITERATIONS = 192, PAIRS = 4, STRIDE = 48,
       W2_INPUT = 0x1C000, OUTPUT = 0x1000, TABLE = 0x1A000, SHUFFLE = 0x16A40 };
static uint8_t fixture[SPU_LS_SIZE], state[2][SPU_LS_SIZE];
static const uint8_t shuffles[] = {
    0x80,0x80,0x80,0x80, 0x00,0x01,0x10,0x11, 0x04,0x05,0x14,0x15, 0x08,0x09,0x18,0x19,
    0x02,0x03,0x12,0x13, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80, 0x80,0x80,0x80,0x80,
    0x00,0x01,0x02,0x03, 0x04,0x05,0x06,0x07, 0x0C,0x0D,0x0E,0x0F, 0x10,0x11,0x12,0x13,
};

static void make_fixture(void)
{
    uint32_t rng = 0x64315137u;
    for (uint32_t i = 0; i < sizeof(fixture); ++i) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        fixture[i] = (uint8_t)rng;
    }
    memcpy(fixture + SHUFFLE, shuffles, sizeof(shuffles));
    for (uint32_t i = 0; i < VERTICES; ++i) {
        const uint32_t x = i % 53u == 0 ? 0x7f800001u : 0x3f800000u + 31u * i;
        const u128 v = {._u32 = {x, 0x3f000000u, 0x3e800000u, 0xdeadbeefu}};
        sm_save(fixture + W2_INPUT + i * STRIDE, v);
        sm_write_be32(fixture + OUTPUT + i * STRIDE + 3u, x);
    }
}

static void one_call(uint32_t pc, uint8_t* ls, uint32_t flags)
{
    int sample;
    const u128 one = spu_splat_u32(0x3f800000u);
    const u128 zero = spu_splat_u32(0);
    const uint32_t count = sm_w2_prefix(&flags, pc, VERTICES,
        pc == 0x11B30u ? SM_UNPACK_MAX : SM_W2_MAX, &sample);
    if (pc == 0x11B30u) {
        const uint32_t off[] = {0, 5, 14, 26}, r25[] = {23, 23, 23, 0};
        const uint32_t mask[] = {0, 0x7fffffu, 0x3fffffu, 0};
        if (count)
            sm_w2_unpack(flags, sample, count, ls, VERTICES, W2_INPUT * 8u + 5u, 53u,
                OUTPUT, STRIDE, off, r25, mask, 26u, 14u, 0, one, zero, 0);
        else
            sm_11b30_dispatch(ls, ls, VERTICES, W2_INPUT * 8u + 5u, 53u, OUTPUT,
                STRIDE, off, r25, mask, 14u, 0, one, zero, 0);
    } else if (pc == 0x14480u) {
        if (count)
            sm_w2_xform(flags, sample, count, ls, W2_INPUT, OUTPUT, STRIDE,
                VERTICES, one, zero, one, zero, one, 0);
        else
            sm_14480_range(ls, ls, ls + SHUFFLE, W2_INPUT, OUTPUT, STRIDE,
                VERTICES, one, zero, one, zero, one, 0);
    } else {
        if (count)
            sm_w2_blend(flags, sample, count, ls, TABLE, W2_INPUT, OUTPUT + 3u,
                STRIDE, VERTICES, 1);
        else
            sm_c250_range(ls + TABLE, ls, ls, W2_INPUT, OUTPUT + 3u, STRIDE, VERTICES, 1);
    }
}

#ifdef WAVE2_COUPLED_FIXTURE
void fixture86_begin(void)
{
    make_fixture();
    gt6_wave2_start();
}
uint64_t fixture86_cpu(uint32_t frame,int enabled)
{
    const unsigned old = _mm_getcsr();
    const int old_tls = t_spu_float_rz;
    unsigned short old_cw;
    __asm__ volatile("fnstcw %0" : "=m"(old_cw));
    _mm_setcsr(SPU_MXCSR_RZFZ);
    spu__rz_mark(1);
    memcpy(state[enabled],fixture,sizeof fixture);
    uint64_t digest=0;
    const uint32_t pcs[]={0x11B30u,0x14480u,0xC250u};
    for (unsigned i=0;i<24;++i) {
        one_call(pcs[(frame+i)%3u],state[enabled],enabled ? W2_VSPU : 0u);
        digest=digest*65537u+sm_read_le32(state[enabled]+OUTPUT+STRIDE*(frame+i));
    }
    t_spu_float_rz=old_tls;
    __asm__ volatile("fldcw %0"::"m"(old_cw));
    _mm_setcsr(old);
    return digest;
}
void fixture86_end(void)
{
    gt6_wave2_stop();
}
#else
typedef struct {
    uint64_t cycles, checksum;
    unsigned mxcsr;
    bench_work operations;
} bench_result;
static uint64_t hash_ls(const uint8_t* ls)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (uint32_t i = 0; i < SPU_LS_SIZE; ++i)
        hash = (hash ^ ls[i]) * UINT64_C(1099511628211);
    return hash;
}

static int batch(uint32_t pc, unsigned variant, ULONGLONG deadline, bench_result* out)
{
    memcpy(state[variant], fixture, sizeof(fixture));
    memset(&work, 0, sizeof(work));
    _mm_setcsr(SPU_MXCSR_RZFZ);
    spu__rz_mark(1);
    ULONG64 start, finish;
    if (!QueryThreadCycleTime(GetCurrentThread(), &start)) return 0;
    for (unsigned i = 0; i < ITERATIONS; ++i) {
        if ((i & 15u) == 0 && GetTickCount64() >= deadline) return 0;
        one_call(pc, state[variant], variant ? W2_VSPU : 0u);
    }
    if (!QueryThreadCycleTime(GetCurrentThread(), &finish)) return 0;
    out->cycles = (uint64_t)(finish - start);
    out->mxcsr = _mm_getcsr();
    out->checksum = hash_ls(state[variant]);
    out->operations = work;
    return 1;
}

int main(void)
{
    static const uint32_t pcs[] = {0x11B30u, 0x14480u, 0x0C250u};
    static const char* const off[] = {"GT6_VH_TRACE", "GT6_VH_VERIFY", "GT6_VH_REUSE",
        "GT6_VH_HUB", "LD_VH_RSX_PREP", "LD_VH_RSX_AHEAD", "LD_VH_IB", "LD_VH_COMPUTE",
        "LD_VH_ASYNC", "LD_VH_VERIFY"};
    for (unsigned i = 0; i < sizeof(off) / sizeof(off[0]); ++i)
        if (_putenv_s(off[i], "0")) return 2;
    if (_putenv_s("GT6_VH_VSPU", "1") || _putenv_s("GT6_VH_WORKERS", "1") ||
        _putenv_s("GT6_VH_SCHED", "1")) return 2;

    const ULONGLONG deadline = GetTickCount64() + 8000u;
    gt6_wave2_start();
    if (!(gt6_wave2_flags() & W2_VSPU)) {
        fprintf(stderr, "mesh Wave2 worker unavailable\n");
        gt6_wave2_stop();
        return 2;
    }

    make_fixture();
    int status = 0;
    for (unsigned track = 0; track < sizeof(pcs) / sizeof(pcs[0]) && !status; ++track) {
        unsigned attempts = 0;
        for (unsigned pair = 0; pair < PAIRS; ++pair) {
            bench_result results[2];
            const unsigned first = pair & 1u;
            if (!batch(pcs[track], first, deadline, &results[first]) ||
                !batch(pcs[track], first ^ 1u, deadline, &results[first ^ 1u])) {
                fprintf(stderr, "mesh Wave2 PC=%05" PRIX32 " pair=%u stopped at deadline or timing failure\n",
                    pcs[track], pair + 1u);
                status = 2;
                break;
            }
            const bench_result* a = &results[0];
            const bench_result* b = &results[1];
            const bench_work* w = &b->operations;
            attempts += w->attempts;
            const int equal = a->checksum == b->checksum && a->mxcsr == b->mxcsr &&
                memcmp(state[0], state[1], sizeof(state[0])) == 0;
            printf("pc=%05" PRIX32 " pair=%u order=%s calls=%u vertices=%u "
                   "inline_cycles=%" PRIu64 " vspu_cycles=%" PRIu64 " attempts=%" PRIu32
                   " attempted_vertices=%" PRIu64 " posted=%" PRIu32 " ready=%" PRIu32
                   " missed=%" PRIu32 " bytes_in=%" PRIu64 " bytes_out=%" PRIu64
                   " inline_checksum=%016" PRIx64 " vspu_checksum=%016" PRIx64 " exact=%d\n",
                   pcs[track], pair + 1u, first ? "BA" : "AB", (unsigned)ITERATIONS,
                   (unsigned)(ITERATIONS * VERTICES), a->cycles, b->cycles, w->attempts,
                   w->attempted_vertices, w->posted, w->ready, w->missed, w->bytes_in,
                   w->bytes_out, a->checksum, b->checksum, equal);
            if (!equal || a->operations.attempts || w->posted != w->ready + w->missed) {
                status = 1;
                break;
            }
        }
        if (!status && !attempts) {
            fprintf(stderr, "mesh Wave2 PC=%05" PRIX32 " had no opportunities\n", pcs[track]);
            status = 2;
        }
    }
    gt6_wave2_stop();
    return status;
}

#endif
