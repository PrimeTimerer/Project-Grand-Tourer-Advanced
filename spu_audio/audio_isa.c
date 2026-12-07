#include "audio_isa.h"
#include <stdio.h>
#include <stdlib.h>

#if GT6_AUDIO_HAS_AVX512
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#endif

/* Written only during startup, before any SPU worker is created. Zero is the
 * safe default even if no audio registration constructor is linked. */
int g_gt6_audio_avx512;

int gt6_audio_isa_capable(uint32_t max_leaf, uint32_t leaf1_ecx,
                          uint32_t leaf7_ebx, uint64_t xcr0)
{
    const uint32_t required1 = (1u << 26) | (1u << 27) | (1u << 28);
    const uint32_t required7 = (1u << 16) | (1u << 17) | (1u << 30) | (1u << 31);
    return max_leaf >= 7 && (leaf1_ecx & required1) == required1 &&
           (leaf7_ebx & required7) == required7 && (xcr0 & 0xe6u) == 0xe6u;
}

#if GT6_AUDIO_HAS_AVX512
static void audio_cpuid(uint32_t leaf, uint32_t subleaf, uint32_t out[4])
{
#if defined(_MSC_VER)
    int regs[4];
    __cpuidex(regs, (int)leaf, (int)subleaf);
    for (int i = 0; i < 4; ++i) out[i] = (uint32_t)regs[i];
#else
    __cpuid_count(leaf, subleaf, out[0], out[1], out[2], out[3]);
#endif
}

static int audio_cpu_avx512(void)
{
    uint32_t regs[4], lo, hi;
    audio_cpuid(0, 0, regs);
    const uint32_t max_leaf = regs[0];
    if (max_leaf < 7) return 0;
    audio_cpuid(1, 0, regs);
    const uint32_t ecx = regs[2];
    /* Never issue XGETBV until the CPU and OS advertise XSAVE/OSXSAVE. */
    if ((ecx & ((1u << 26) | (1u << 27) | (1u << 28))) !=
                ((1u << 26) | (1u << 27) | (1u << 28))) return 0;
    __asm__ volatile("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    const uint64_t xcr0 = ((uint64_t)hi << 32) | lo;
    audio_cpuid(7, 0, regs);
    return gt6_audio_isa_capable(max_leaf, ecx, regs[1], xcr0);
}
#endif

void gt6_audio_isa_init(void)
{
    static int initialized;
    if (initialized) return;
    initialized = 1;
    const char* disabled = getenv("GT6_AUDIO_AVX512");
    const int rollback = disabled && disabled[0] == '0';
#if GT6_AUDIO_HAS_AVX512
    const int capable = audio_cpu_avx512();
#else
    const int capable = 0;
#endif
    g_gt6_audio_avx512 = capable && !rollback;
    fprintf(stderr, "[gt6-audio-isa] AVX512 %s (CPU/OS=%d, rollback=%d); 10 selected leaves, AVX2 fallback retained\n",
            g_gt6_audio_avx512 ? "enabled" : "disabled", capable, rollback);
}
