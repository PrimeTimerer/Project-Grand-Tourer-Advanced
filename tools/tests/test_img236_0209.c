/* Generated img236_0185.inc includes the pinned 25A00 and 25DE8 paths. */
#define main img236_fixture_main
#include "test_img236_0190.c"
#undef main

void spu_indirect_branch(spu_context* ctx)
{
    (void)ctx;
    abort();
}

enum { SUFFIX209 = 0x25DE8u, DESCRIPTOR209 = 0x30000u, STACK209 = 0x3A000u };

static void seed209(unsigned d, unsigned s, unsigned count, int wrap_index)
{
    (void)seed(12u);
    memset(initial.resident_code_pages, 0, sizeof initial.resident_code_pages);
    initial.pc = SUFFIX209;
    initial.steps = 100u;
    initial.host_depth = 1u;
    initial.int_enable = initial.event_mask = initial.event_status = 0u;
    initial.irq_frame = NULL;
    initial.gpr[1] = spu_pref_u32(STACK209);
    initial.gpr[15]._u32[0] = s;
    initial.gpr[17]._u32[0] = d;
    initial.gpr[16]._u32[0] = wrap_index ? UINT32_MAX - 1u : 0u;
    initial.gpr[18]._u32[0] = initial.gpr[16]._u32[0] + count;
    initial.gpr[19] = spu_pref_u32(d);
    initial.gpr[20] = spu_pref_u32(count * 16u);
    initial.gpr[80] = spu_pref_u32(DESCRIPTOR209);
    g_spu_direct = 1;
    g_spu_ls_watch_n = 0;
    g_spu_stack_reset_hint[(SUFFIX209 >> 2) & 1023u] = 0;
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    g_spu_ls_rdiag = g_spu_ls_wdiag = 0;
#endif
}

static void bulk_mode209(int active)
{
    __atomic_store_n(&gt6_img236_bulk_0209_mode, active, __ATOMIC_RELAXED);
}

static void run209(spu_context* ctx, void (*fn)(spu_context*))
{
    do {
        SPU__TRAMP(ctx) = NULL;
        fn(ctx);
        fn = SPU__TRAMP(ctx);
    } while (fn);
}

static int compare209(void (*fn)(spu_context*), unsigned expected, int external, unsigned row)
{
    setup(&baseline, external ? external_a : NULL);
    setup(&candidate, external ? external_b : NULL);
    arm(1);
    __atomic_store_n(&gt6_img236_last_0194_mode, 1, __ATOMIC_RELAXED);
    bulk_mode209(0);
    const unsigned flags = _mm_getcsr();
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    const int read_diag = g_spu_ls_rdiag, write_diag = g_spu_ls_wdiag;
#endif
    run209(&baseline, fn);
    const unsigned ref_fp = _mm_getcsr();
    _mm_setcsr(flags);
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    g_spu_ls_rdiag = read_diag;
    g_spu_ls_wdiag = write_diag;
#endif
    bulk_mode209(-1);
    const unsigned before = img236_copied0209;
    run209(&candidate, fn);
    if (img236_copied0209 - before != expected || _mm_getcsr() != ref_fp ||
        memcmp(baseline.ls, candidate.ls, SPU_LS_SIZE)) {
        fprintf(stderr, "IMG236_BULK_0209 row=%u LS_FP_OR_PREFIX got=%u expected=%u\n",
            row, img236_copied0209-before, expected);
        return 0;
    }
    baseline.ls = candidate.ls = NULL;
    if (memcmp(&baseline, &candidate, sizeof baseline)) {
        fprintf(stderr, "IMG236_BULK_0209 row=%u CONTEXT_DIFF\n", row);
        return 0;
    }
    return 1;
}

static int verify209(void)
{
    const char* env = getenv("GT6_IMG236_BULK_0209");
    const unsigned active = !(env && !strcmp(env, "0"));
    unsigned row = 0, guards = 0;
    for (unsigned d = 0; d < 16u; d += 4u) {
        for (unsigned s = 0; s < 16u; s += 4u) {
            for (unsigned count = 1; count <= 7u; ++count) {
                for (unsigned external = 0; external < 2u; ++external) {
                    seed209(0x8000u+d,0x18000u+s,count,(row >> 1) & 1u);
                    if (!compare209(jobmod_44ed3fe39dae_e0030_spu_func_00025DE8,
                                    active*(count-1u),(int)external,row++)) return 1;
                }
            }
        }
    }
    for (unsigned scenario = 0; scenario < 16u; ++scenario) {
        seed209(0x8004u,0x18008u,7u,0);
        switch (scenario) {
        case 0: initial.gpr[18]._u32[0] = 8u; break;
        case 1: ++initial.gpr[17]._u32[0]; break;
        case 2: ++initial.gpr[15]._u32[0]; break;
        case 3: initial.gpr[15]._u32[0] = initial.gpr[17]._u32[0]+4u; break;
        case 4: initial.gpr[15]._u32[0] = initial.gpr[17]._u32[0]+7u*16u; break;
        case 5: initial.gpr[17]._u32[0] = SPU_LS_SIZE-8u; break;
        case 6: initial.gpr[15]._u32[0] = SPU_LS_SIZE-8u; break;
        case 7: mark_code(initial.gpr[17]._u32[0]); break;
        case 8: mark_code(initial.gpr[15]._u32[0]); break;
        case 9: g_spu_ls_watch_n = 1; break;
        case 10: initial.steps = 0; break;
        case 11: initial.irq_frame = &initial; break;
        case 12: initial.int_enable = initial.event_mask = initial.event_status = 1u; break;
        case 13: g_spu_stack_reset_hint[(SUFFIX209 >> 2) & 1023u] = 1; break;
        case 14: g_spu_direct = 0; break;
        case 15: initial.pc = 0x25DA4u; break;
        }
        if (!compare209(jobmod_44ed3fe39dae_e0030_spu_func_00025DE8,0,0,row++)) return 1;
        ++guards;
    }
#if !defined(SPU_NO_LS_DIAG) || !SPU_NO_LS_DIAG
    for (unsigned direction=0; direction<2u; ++direction) {
        seed209(0x8004u,0x18008u,7u,0);
        g_spu_ls_rdiag = direction == 0u;
        g_spu_ls_wdiag = direction == 1u;
        if (!compare209(jobmod_44ed3fe39dae_e0030_spu_func_00025DE8,0,0,row++)) return 1;
        ++guards;
    }
#endif
    unsigned composed = 0;
    for (unsigned blocks = 1; blocks <= 4u; ++blocks) {
        for (unsigned suffix = 0; suffix <= 7u; ++suffix) {
            seed209(0x8044u,0x1800Cu,suffix,0);
            const u128 d = spu_pref_u32(0x8044u);
            const u128 s = spu_pref_u32(0x1800Cu);
            initial.pc = 0x25A00u;
            initial.gpr[52] = initial.gpr[54] = d;
            initial.gpr[53] = initial.gpr[83] = s;
            initial.gpr[55] = spu_pref_u32(0);
            initial.gpr[56] = spu_pref_u32(blocks);
            initial.gpr[57] = spu_pref_u32(0x800B80u);
            initial.gpr[82] = spu_pref_u32(8u*blocks+suffix);
            if (!compare209(entries[0].run,active*(suffix>1u ? suffix-1u : 0u),0,row++))
                return 1;
            ++composed;
        }
    }
    seed209(0x8000u,0x18000u,0,0);
    if (gt6_img236_suffix0209(&initial)) return 1;
    initial.gpr[18]._u32[0] = 7u;
    initial.ls = NULL;
    if (gt6_img236_suffix0209(&initial)) return 1;
    printf("IMG236_BULK_0209 VECTORS=%u GUARDS=%u COMPOSED=%u SKIPPED=%u LS_READS_AVOIDED=%u "
           "LS_STORES_AVOIDED=%u DIFFS=0\n",row,guards+2u,composed,img236_copied0209,
           img236_copied0209*8u,img236_copied0209*4u);
    return 0;
}

static int bench209(void)
{
    enum { CALLS209 = 20000 };
    const ULONGLONG deadline = GetTickCount64()+9000u;
    for (unsigned pair=0; pair<4u; ++pair) {
        uint32_t reference = 0;
        seed209(0x8004u,0x18008u,7u,0);
        for (unsigned i=0; i<2u; ++i) {
            const unsigned active=(pair+i)&1u;
            setup(&candidate,NULL);
            bulk_mode209((int)active);
            const unsigned before=img236_copied0209;
            ULONG64 begin,end;
            if (!QueryThreadCycleTime(GetCurrentThread(),&begin)) return 2;
            for (unsigned call=0; call<CALLS209; ++call) {
                memcpy(candidate.gpr, initial.gpr, sizeof initial.gpr);
                candidate.pc = SUFFIX209;
                jobmod_44ed3fe39dae_e0030_spu_func_00025DE8(&candidate);
                if (!(call&255u) && GetTickCount64()>=deadline) return 3;
            }
            if (!QueryThreadCycleTime(GetCurrentThread(),&end)) return 2;
            const unsigned copied=img236_copied0209-before;
            const uint32_t hash=digest(&candidate);
            if (copied!=active*6u*CALLS209 || (i && hash!=reference)) return 1;
            reference=hash;
            printf("IMG236_SCREEN0209 PAIR=%u ARM=%c CYCLES=%llu CALLS=%u "
                   "LIFTED_ITER=%u LS_READS_AVOIDED=%u LS_STORES_AVOIDED=%u COPY_BYTES=%u HASH=%08x\n",
                   pair,(int)('A'+active),end-begin,CALLS209,7u*CALLS209-copied,
                   8u*copied,4u*copied,16u*copied,hash);
        }
    }
    return 0;
}

int main(int argc, char** argv)
{
    initial.ls = initial.ls_store;
    for (uint32_t address=0;address<SPU_LS_SIZE;address+=4u)
        spu_ls_write32(&initial,address,next_word());
    _mm_setcsr((_mm_getcsr() & ~_MM_ROUND_MASK) | _MM_ROUND_TOWARD_ZERO);
    spu__rz_mark(1);
    if (argc==2 && !strcmp(argv[1],"--bench")) return bench209();
    return argc==1 ? verify209() : 2;
}
