/* SPDX-License-Identifier: MIT
 * The injected DLL requires only ppu_context.gpr[0..31]. Confirmed from
 * the exact PPU source + EXE's code generation; no full context is copied. */
#ifndef GT6_HLE_DLL_CONTEXT_H
#define GT6_HLE_DLL_CONTEXT_H
#include <stdint.h>
typedef struct ppu_context { uint64_t gpr[32]; } ppu_context;
#endif
