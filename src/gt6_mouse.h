// gt6_mouse.h - [GT6 0279] PC mouse pointer for GT6 menus (shared Private & Public).
// Navigation state machine adapted from Project Tourline 5 (MIT License, src/gt5p_mouse.cpp),
// re-engineered natively for GT6 1.22 EU using direct PPU hooks (0x0068A334, 0x00AFA9F0).
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void gt6_mouse_set_hwnd(void* hwnd);
void gt6_mouse_set_enabled(int enabled);
void gt6_mouse_set_menu_open(int open);

// Called from gt6_trainer_after at 0x0068A334 (mRenderContextPS3 pointer update, r3 = rc).
void gt6_mouse_on_rc(uint32_t rc);

// Called from gt6_trainer_after at 0x00AFA9F0 (right after cellPadGetData in func_00AFA7C4).
void gt6_mouse_on_pad_get(uint32_t port, int32_t rc, uint32_t buf_ea);

#ifdef __cplusplus
}
#endif
