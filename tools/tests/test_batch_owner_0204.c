/* Deterministic owner transfer and fallback checks using the 0189 fake pool. */
#include <stdint.h>
static uint32_t prefix204;
#include "batch_owner_0204.inc"

static uint8_t packet204[SM_INPUT204];
static w2_compute compute204;
/* This fixture never offers a pre-61D8 ticket. The early timestamp
 * accessor must stay unreachable even on a refused legacy booking. */
uint64_t gt6_job208_startup_us(uint64_t id)
{
    (void)id;
    CHECK(0);
    return 0;
}

int gt6_job204_activate(uint64_t id,w2_compute fn,gt6_batch204_seal seal,
                        const void* source,uint32_t cost)
{
    CHECK(id==1u && fn && seal && source && cost && !posted);
    ++fused202_issued;
    if (decline189==2) return 0;
    CHECK(seal(source,packet204,sizeof packet204)==sizeof packet204);
    compute204=fn;
    saved_tiles=1u;
    saved_sizes[0]=sizeof packet204;
    memcpy(saved_inputs[0],packet204,4u);
    ++posted;
    return 1;
}

int gt6_job204_take(uint64_t id,void* output,uint32_t expected_size,
                    gt6_batch204_match match,const void* source)
{
    uint8_t result[GT6_BATCH204_VERTICES*16u+SM_W2_FP_STATUS];
    CHECK(id==1u && ++collected==1u && expected_size==sizeof result && compute204 && match);
    if (late) return 0;
    ++fused202_computed;
    CHECK(compute204(packet204,sizeof packet204,result,sizeof result)==sizeof result);
    if (!match(source,packet204,sizeof packet204)) return -1;
    if (corrupt) result[4]^=1u;
    memcpy(output,result,sizeof result);
    return 1;
}

int main(void)
{
    const char* flag=getenv("GT6_JOB_BATCH_0204");
    const int wide=flag && (!strcmp(flag,"1") || !strcmp(flag,"2")) ? flag[0]-'0' : 0;
    const int mode=wide ? wide : 1;
    prefix204=wide ? GT6_BATCH204_VERTICES : 64u;
    g_spu_ls_rdiag=g_spu_ls_wdiag=0;
    sm_mode=3;
    CHECK(!_putenv_s("GT6_JOB_BOOK_0201","1") && !_putenv_s("GT6_JOB_TAIL_0201","1") &&
        !_putenv_s("GT6_JOB_LEAD_0197","0") && !_putenv_s("GT6_JOB_LEAD_0201","0") &&
        !_putenv_s("GT6_JOB_EARLY_0203","0") && !_putenv_s("GT6_JOB_PREFIX_0200","0") &&
        !_putenv_s("GT6_JOB_FUSE_0202",wide ? "0" : "1"));
    CHECK(sm_lead197_on() && sm_batch204==wide && sm_lead201);
    for (int style=0;style<CASES202;++style) {
        if (style==SHADOW_BAD202 && mode!=2) continue;
        case202(192u,0x13220u,mode,1,style);
        case202(256u,0x13790u,mode,1,style);
    }
    printf("BATCH_OWNER_0204 MODE=%d PREFIX=%u CASES=%u LS_DIFF=0 FP_DIFF=0\n",wide,prefix204,cases);
    return 0;
}
