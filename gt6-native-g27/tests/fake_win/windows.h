/* SPDX-License-Identifier: MIT — minimal QPC shim for Linux source tests. */
#ifndef GT6_TEST_FAKE_WINDOWS_H
#define GT6_TEST_FAKE_WINDOWS_H
#include <stdint.h>
typedef struct { int64_t QuadPart; } LARGE_INTEGER;
uint64_t GetTickCount64(void);
int QueryPerformanceFrequency(LARGE_INTEGER *value);
int QueryPerformanceCounter(LARGE_INTEGER *value);
#endif
