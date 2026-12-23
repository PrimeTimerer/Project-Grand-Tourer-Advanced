/* Build the entry and MFC sides independently. The surrounding virtual-SPU
 * fixture is idle; the tested entry hook and GET transfer are production. */
#ifdef LSA_DMA205
#define main lsa_other_dma205
#define g_spu_get_hook lsa_private_get205
#define g_spu_put_obs_hook lsa_private_put205
#include "test_spu_0174.c"
#undef main

int lsa_dma_get205(spu_dma_get_hook_fn callback, uint32_t spu, uint32_t image,
                   uint32_t overlay, uint32_t ea, uint32_t lsa,
                   const uint8_t* payload, uint32_t size)
{
    if (!callback || !payload || !size || (uint64_t)ea + size > sizeof guest74 ||
        (uint64_t)lsa + size > SPU_LS_SIZE) return 1;
    static spu_context state;
    spu_context_init(&state, spu);
    state.image_id = (int32_t)image;
    state.resident_ovl = (int32_t)overlay;
    state.pc = 0x4a54u;
    ppu_vm_size = (uint32_t)sizeof guest74;
    g_spu_ls_watch_n = 0;
    memset(g_vm_page_bitmap, 0xff, sizeof g_vm_page_bitmap);
    memcpy(vm_base + ea, payload, size);
    memset(state.ls + lsa, 0xa5, size);
    spu_dma_set_get_hook(callback);
    const int result = mfc_do_transfer(&state, lsa, ea, size, MFC_GET_CMD);
    spu_dma_set_get_hook(NULL);
    return result || memcmp(state.ls + lsa, payload, size) != 0;
}
#else
#define GT6_TEST_JOB_ENTRY lsa_other_job205
#ifndef LSA_JOB_FIXTURE205
#define LSA_JOB_FIXTURE205 "test_job_0189.c"
#endif
#include LSA_JOB_FIXTURE205

void lsa_enter205(gt6_job189_enter_obs_fn callback, uint32_t spu, uint32_t image,
                  uint32_t overlay, uint32_t lsa, int interrupt)
{
    spu_context_init(&owner, spu);
    owner.image_id = (int32_t)image;
    owner.resident_ovl = (int32_t)overlay;
    owner.pc = 0x4030u;
    owner.gpr[3] = spu_pref_u32(lsa);
    owner.irq_frame = interrupt ? &owner : NULL;
    enabled189 = 0;
    gt6_job189_set_enter_obs_hook(callback);
    gt6_job189_enter(&owner);
    gt6_job189_enter(NULL);
    gt6_job189_set_enter_obs_hook(NULL);
    gt6_job189_enter(&owner);
}
#endif
