#ifndef GT6_WINCOMPAT_WINDOWS_H
#define GT6_WINCOMPAT_WINDOWS_H
#include <stdint.h>
#include <stddef.h>
#define WINAPI __attribute__((ms_abi))
#define WIN32_LEAN_AND_MEAN
typedef int BOOL;
typedef uint32_t DWORD;
typedef struct {
    void* DebugInfo;
    int32_t LockCount, RecursionCount;
    void *OwningThread, *LockSemaphore;
    uintptr_t SpinCount;
} CRITICAL_SECTION;
typedef struct { void* Ptr; } CONDITION_VARIABLE;
#define INFINITE 0xffffffffu
#define ERROR_TIMEOUT 1460u
extern WINAPI uint64_t GetTickCount64(void);
extern WINAPI DWORD GetLastError(void);
extern WINAPI BOOL InitializeCriticalSectionEx(CRITICAL_SECTION*, DWORD, DWORD);
extern WINAPI void DeleteCriticalSection(CRITICAL_SECTION*);
extern WINAPI void EnterCriticalSection(CRITICAL_SECTION*);
extern WINAPI void LeaveCriticalSection(CRITICAL_SECTION*);
extern WINAPI void InitializeConditionVariable(CONDITION_VARIABLE*);
extern WINAPI void WakeAllConditionVariable(CONDITION_VARIABLE*);
extern WINAPI BOOL SleepConditionVariableCS(CONDITION_VARIABLE*, CRITICAL_SECTION*, DWORD);
#endif
