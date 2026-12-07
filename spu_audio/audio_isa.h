#ifndef GT6_AUDIO_ISA_H
#define GT6_AUDIO_ISA_H

#include <stdint.h>

/* Only these title-local clones use AVX-512. The rest of the port retains its
 * existing ISA. The cached selection is initialized before SPU registration. */
#if defined(__clang__) && (defined(__x86_64__) || defined(_M_X64))
#define GT6_AUDIO_HAS_AVX512 1
#define GT6_AUDIO_AVX512_TARGET __attribute__((noinline, target("avx512f,avx512vl,avx512bw,avx512dq")))
#else
#define GT6_AUDIO_HAS_AVX512 0
#define GT6_AUDIO_AVX512_TARGET
#endif

#if defined(__clang__)
#define GT6_AUDIO_NOINLINE __attribute__((noinline))
#define GT6_AUDIO_TAIL(FN, CTX) do { __attribute__((musttail)) return FN(CTX); } while (0)
#elif defined(_MSC_VER)
#define GT6_AUDIO_NOINLINE __declspec(noinline)
#define GT6_AUDIO_TAIL(FN, CTX) do { FN(CTX); return; } while (0)
#else
#define GT6_AUDIO_NOINLINE __attribute__((noinline))
#define GT6_AUDIO_TAIL(FN, CTX) do { FN(CTX); return; } while (0)
#endif

extern int g_gt6_audio_avx512;
void gt6_audio_isa_init(void);

/* Pure capability predicate also exercises every missing CPU/OS feature in
 * the isolated dispatch fixture, without executing an unsupported clone. */
int gt6_audio_isa_capable(uint32_t max_leaf, uint32_t leaf1_ecx,
                          uint32_t leaf7_ebx, uint64_t xcr0);

#endif
