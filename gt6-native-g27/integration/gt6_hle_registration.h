/* SPDX-License-Identifier: MIT
 * GT6-only registration of PS3 cellUsbd HLE firmware imports. No registration
 * unless the full guest ABI implementation is explicitly compiled in.
 */
#ifndef GT6_HLE_REGISTRATION_H
#define GT6_HLE_REGISTRATION_H

#ifdef __cplusplus
extern "C" {
#endif

void gt6_hle_register_handlers(void);

#ifdef __cplusplus
}
#endif
#endif
