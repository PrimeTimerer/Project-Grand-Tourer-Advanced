
/* Optional QTC screen of the hash-pinned loop pair and actual host executor.
 * No artificial head start. Seed and byte oracle live outside the interval. */
#include "pool_cost.inc"

int main(int argc, char** argv)
{
    const int timing = argc == 2 && !strcmp(argv[1], "--bench");
    if (!timing && !(argc == 2 && !strcmp(argv[1], "--check"))) return 2;
    if (_putenv_s("GT6_JOB_LEAD_0201","1") || _putenv_s("GT6_VH_WORKERS","2") ||
        _putenv_s("GT6_VH_SCHED","1") || _putenv_s("GT6_VH_TRACE","1") ||
        _putenv_s("GT6_VH_VERIFY","0") || _putenv_s("GT6_VH_VSPU","0") ||
        _putenv_s("GT6_SM_STREAM_0201","1")) return 2;
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
    sm_mode = 3;
    gt6_wave2_start();
    int rc = gt6_job189_mode() != 1 || gt6_upper188_mode() != 1;
    for (unsigned pair = 0; !rc && pair < (timing ? 4u : 1u); ++pair) {
        ULONG64 total[2] = {0};
        const uint64_t before = sm_lead201_stats[4], late = sm_lead201_stats[6];
        const uint64_t posted = sm_lead201_stats[1] + sm_lead201_stats[2];
        const uint32_t calls = timing ? 544u : 34u;
        for (uint32_t i = 0; !rc && i < calls; ++i) {
            unsigned fp[2] = {0};
            const uint32_t n = 192u + 4u * ((i >> 1) % 17u);
            const unsigned loop = i & 1u;
            for (unsigned turn = 0; turn < 2u; ++turn) {
                const unsigned arm = turn ^ (pair & 1u);
                spu_context* c = &states[arm];
                seed_split0200(c, scratch[arm], loop, n);
                ULONG64 begin = 0, end = 0;
                if (timing && !QueryThreadCycleTime(GetCurrentThread(), &begin)) rc = 1;
                if (arm) {
                    c->pc = 0x4030u;
                    gt6_job189_enter(c);
                    c->pc = 0x99d0u;
                    gt6_job189_select(c);
                }
                enter_split0200(c, loop, n);
                continuations0200 = 0;
                staged0200[loop](c);
                --c->host_depth;
                c->pc = 0x9a38;
                if (arm) gt6_native_smoothmesh_upper_0188(c);
                upper188_enter_leaf(c);
                if (!gt6_native_smoothmesh_14480(c)) rc = 1;
                fp[arm] = _mm_getcsr();
                if (arm) gt6_job189_leave(c);
                if (timing && (!QueryThreadCycleTime(GetCurrentThread(), &end) || end < begin)) rc = 1;
                total[arm] += end - begin;
                if (continuations0200 != 1u || sm_upper.id || sm_book189.id || gt6_job200_split) rc = 1;
            }
            if (!split_equal0200(fp) || sm_lead201_stats[7]) rc = 1;
        }
        printf("LEAD_COST201 PAIR=%u ORDER=%s A_CYCLES=%llu B_CYCLES=%llu CALLS=%u "
               "POSTED=%llu TAKEN=%llu LATE=%llu EXACT=%u\n", pair, pair&1u?"BA":"AB",
               total[0],total[1],calls,sm_lead201_stats[1]+sm_lead201_stats[2]-posted,
               sm_lead201_stats[4]-before,sm_lead201_stats[6]-late,!rc);
    }
    gt6_wave2_stop();
    return rc;
}
