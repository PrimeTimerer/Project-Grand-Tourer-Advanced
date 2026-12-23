/* Same 0188 owner fixture. Both sides do identical independent work.
 * No deadline extensions, busy polls or fake sleeps to make a worker ready. */
#define GT6_JOB189_LINK 1
#define main prior188_main
#include "bench_upper_0188.c"
#undef main

static int run197(unsigned arm, unsigned count, int timer, upper188_result* result)
{
    spu_context* ctx = &states[arm];
    uint8_t* ls = scratch[arm];
    upper188_seed(ctx, ls, VERTICES);
    const u128 m[] = {sm_load(ls+UPPER188_MAT),sm_load(ls+UPPER188_MAT+16u),
                      sm_load(ls+UPPER188_MAT+32u),sm_load(ls+UPPER188_MAT+48u)};
    const u128 scale = spu_splat_u32(0x3f800000u);
    for (unsigned i=0;i<INDEPENDENT_VERTICES*4u;++i)
        sm_write_be32(ls+INDEPENDENT_INPUT+4u*i,0x3e800000u+i*13u);
    _mm_setcsr(SPU_MXCSR_RZFZ);
    sm_upper.failures=sm_upper.skip=0;
    ULONG64 start=0,end=0;
    if (timer && !QueryThreadCycleTime(GetCurrentThread(), &start)) return 0;
    for (unsigned i=0;i<count;++i) {
        const unsigned rewrite=i&1u;
        ctx->pc=0x4030u;
        ctx->image_id=(i&2u) ? 249 : 3;
        ctx->host_depth=2;
        ctx->gpr[4]=spu_pref_u32(0);
        ctx->gpr[16]=spu_pref_u32(rewrite);
        if (arm) gt6_job189_enter(ctx);
        ctx->pc=0x99d0u;
        uint8_t* at=ls+UPPER188_IN+(i%VERTICES)*UPPER188_STRIDE;
        sm_write_be32(at,0x3e800000u+53u*i);
        if (arm) gt6_job189_select(ctx);
        if (rewrite) sm_write_be32(at,0x3f000000u+19u*i);
        ctx->pc=0x9a38u;
        if (arm) gt6_native_smoothmesh_upper_0188(ctx);
        /* Greater overlap in the untimed correctness test exercises ready
         * and stale results. The screen keeps 0188's 384 independent vertices. */
        for (unsigned j=0;j<(timer ? 1u : 12u);++j)
            sm_14480_range(ls,ls,ls+0x16a40u,INDEPENDENT_INPUT,INDEPENDENT_OUTPUT,
                16u,INDEPENDENT_VERTICES,m[0],m[1],m[2],m[3],scale,0);
        if (!timer && !(i%13u)) at[0]^=1;
        upper188_enter_leaf(ctx);
        if (!gt6_native_smoothmesh_14480(ctx)) return 0;
        if (arm) gt6_job189_leave(ctx);
        if (sm_upper.id || sm_book189.id || sm_scope191.owner) return 0;
    }
    if (timer && !QueryThreadCycleTime(GetCurrentThread(),&end)) return 0;
    result->cycles=end-start;
    result->fp=_mm_getcsr();
    uint64_t hash=hash_bytes(UINT64_C(14695981039346656037),ls,SPU_LS_SIZE);
    result->hash=hash_bytes(hash,ctx->gpr,sizeof ctx->gpr);
    return 1;
}

int main(int argc, char** argv)
{
    const int timer=argc==2 && !strcmp(argv[1],"--bench");
    const int mode=timer ? 1 : 2;
    if (!timer && argc!=1) return 2;
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    sm_mode=timer ? 1 : 3;
    spu__rz_mark(1);
    if (_putenv_s("GT6_JOB_LEAD_0197",timer ? "1" : "2") ||
        _putenv_s("GT6_VH_WORKERS","2") || _putenv_s("GT6_VH_TRACE","1") ||
        _putenv_s("GT6_UPPER_BACKOFF_0188",timer ? "1" : "0") ||
        _putenv_s("GT6_VH_SCHED","1") || _putenv_s("GT6_VH_VSPU","0")) return 2;
    gt6_wave2_start();
    const unsigned loops=timer ? 4096u : 512u;
    const ULONGLONG limit=GetTickCount64()+15000u;
    int ok=gt6_job189_mode()==mode && gt6_upper188_mode()==mode;
    for (unsigned pair=0;ok && pair<(timer ? 4u : 1u);++pair) {
        upper188_result r[2];
        for (unsigned side=0;side<2;++side) {
            const unsigned arm=(pair+side)&1u;
            if (GetTickCount64()>=limit || !run197(arm,loops,timer,&r[arm])) { ok=0; break; }
        }
        if (!ok) break;
        ok=r[0].hash==r[1].hash && r[0].fp==r[1].fp &&
           !memcmp(scratch[0],scratch[1],SPU_LS_SIZE) &&
           !memcmp(states[0].gpr,states[1].gpr,sizeof states[0].gpr) && gt6_job189_mode()==mode;
        printf("REAL197 MODE=%d PAIR=%u JOBS=%u A=%llu B=%llu HASH=%016llx EXACT=%d\n",
            mode,pair,loops,(unsigned long long)r[0].cycles,(unsigned long long)r[1].cycles,
            (unsigned long long)r[1].hash,ok);
    }
    if (!timer && (!sm_lead197_stats[2] || !sm_lead197_stats[3])) ok=0;
    if (!timer) sm_report();
    gt6_wave2_stop();
    return ok ? 0 : 1;
}
