/* Cost and byte oracle for the real pinned loop bodies and bridge. */
#include "fuse_source.inc"

void test_fuse_arm202(int arm);
int test_fuse_idle202(void);
int test_fuse_pool202(void);

enum { CALLS202 = 204 };
typedef struct {
    uint64_t cycles, posted, taken, refused, late, bad;
    uint64_t signature[CALLS202];
} arm202;

static int cost_arm202(unsigned arm, unsigned calls, int timing, ULONGLONG deadline, arm202* result)
{
    if (!test_fuse_idle202()) return 0;
    test_fuse_arm202((int)arm);
    sm_fuse202 = (int)arm;
    const uint64_t posted = sm_lead201_stats[1] + sm_lead201_stats[2];
    const uint64_t taken = sm_lead201_stats[4], late = sm_lead201_stats[6];
    const uint64_t bad = sm_lead201_stats[5] + sm_lead201_stats[7];
    spu_context* const ctx = &states[arm];
    for (unsigned i = 0; i < calls; ++i) {
        if (GetTickCount64() >= deadline) return 0;
        const uint32_t n = 192u + 4u * ((i >> 1) % 17u);
        const unsigned loop = i & 1u;
        seed_split0200(ctx, scratch[arm], loop, n);
        ctx->pc = 0x4030u;
        continuations0200 = 0;
        ULONG64 begin = 0, end = 0;
        if (timing && !QueryThreadCycleTime(GetCurrentThread(), &begin)) return 0;
        gt6_job189_enter(ctx);
        ctx->pc = 0x99d0u;
        gt6_job189_select(ctx);
        enter_split0200(ctx, loop, n);
        staged0200[loop](ctx);
        --ctx->host_depth;
        ctx->pc = 0x9a38u;
        gt6_native_smoothmesh_upper_0188(ctx);
        upper188_enter_leaf(ctx);
        if (!gt6_native_smoothmesh_14480(ctx)) return 0;
        gt6_job189_leave(ctx);
        if (timing && (!QueryThreadCycleTime(GetCurrentThread(), &end) || end <= begin)) return 0;
        if (continuations0200 != 1u || sm_upper.id || sm_book189.id || gt6_job200_split) return 0;
        result->cycles += end - begin;
        const unsigned fp = _mm_getcsr();
        uint64_t hash = hash_bytes(UINT64_C(14695981039346656037), scratch[arm], sizeof scratch[arm]);
        hash = hash_bytes(hash, ctx->gpr, sizeof ctx->gpr);
        result->signature[i] = hash_bytes(hash, &fp, sizeof fp);
    }
    result->posted = sm_lead201_stats[1] + sm_lead201_stats[2] - posted;
    if (result->posted > calls) return 0;
    result->taken = sm_lead201_stats[4] - taken;
    result->refused = calls - result->posted;
    result->late = sm_lead201_stats[6] - late;
    result->bad = sm_lead201_stats[5] + sm_lead201_stats[7] - bad;
    return result->posted == result->taken + result->late + result->bad;
}

int main(int argc, char** argv)
{
    const int timing = argc == 2 && !strcmp(argv[1], "--bench");
    if (!timing && !(argc == 2 && !strcmp(argv[1], "--check"))) return 2;
    if (!timing) {
        const int rc = test_fuse_pool202();
        if (rc) { fprintf(stderr, "FUSE_POOL_0202 stage=%d\n", rc); return 1; }
        puts("FUSE_POOL_0202 immutable=PASS collect=PASS cancel=PASS epoch=PASS queue=PASS fp=PASS");
    }
    if (_putenv_s("GT6_JOB_FUSE_0202", "1") || _putenv_s("GT6_JOB_LEAD_0201", "1") ||
        _putenv_s("GT6_JOB_BOOK_0201", "1") || _putenv_s("GT6_JOB_TAIL_0201", "1") ||
        _putenv_s("GT6_UPPER_BACKOFF_0188", "0") || _putenv_s("GT6_JOB_LEAD_0197", "0") ||
        _putenv_s("GT6_JOB_PREP_0192", "0") || _putenv_s("GT6_VH_WORKERS", "2") ||
        _putenv_s("GT6_VH_SCHED", "1") || _putenv_s("GT6_VH_TRACE", "1") ||
        _putenv_s("GT6_VH_VERIFY", "0") || _putenv_s("GT6_VH_VSPU", "0")) return 2;
    const ULONGLONG deadline = GetTickCount64() + 29000u;
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 3;
    gt6_wave2_start();
    int rc = gt6_job189_mode() != 1 || gt6_upper188_mode() != 1 || !sm_lead197_on() || !sm_fuse202;
    for (unsigned pair = 0; pair < (timing ? 4u : 1u) && !rc; ++pair) {
        const unsigned first = pair & 1u;
        const unsigned count = timing ? CALLS202 : 34u;
        arm202 result[2] = {0};
        if (!cost_arm202(first, count, timing, deadline, &result[first]) ||
            !cost_arm202(first ^ 1u, count, timing, deadline, &result[first ^ 1u])) {
            fprintf(stderr, "FUSE_COST_0202 pair=%u did not complete\n", pair);
            rc = 1;
            break;
        }
        unsigned mismatches = 0;
        for (unsigned i = 0; i < count; ++i) mismatches += result[0].signature[i] != result[1].signature[i];
        rc = mismatches || result[0].bad || result[1].bad || !result[0].posted || !result[1].posted;
        printf("PAIR=%u ORDER=%s A_CYCLES=%" PRIu64 " B_CYCLES=%" PRIu64 " CALLS=%u "
               "A_SUBMIT=%" PRIu64 " B_SUBMIT=%" PRIu64 " A_TAKEN=%" PRIu64 " B_TAKEN=%" PRIu64 " "
               "A_REFUSED=%" PRIu64 " B_REFUSED=%" PRIu64 " A_LATE=%" PRIu64 " B_LATE=%" PRIu64 " "
               "A_BAD=%" PRIu64 " B_BAD=%" PRIu64 " MISMATCH=%u\n",
               pair, first ? "BA" : "AB", result[0].cycles, result[1].cycles, count,
               result[0].posted, result[1].posted, result[0].taken, result[1].taken,
               result[0].refused, result[1].refused, result[0].late, result[1].late,
               result[0].bad, result[1].bad, mismatches);
    }
    gt6_wave2_stop();
    return rc;
}
