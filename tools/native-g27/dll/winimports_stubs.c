/* Only used for generating a named kernel32 import library at build time.
 * This entire object is NEVER linked into the real SDL2 proxy. */
#include "win_minimal.h"

WIN_ABI int CloseHandle(gt6_handle h) { (void)h; return 0; }
WIN_ABI void DeleteCriticalSection(void* p) {(void)p;}
WIN_ABI void EnterCriticalSection(void* p) {(void)p;}
WIN_ABI uint32_t GetFileAttributesA(const char* p) {(void)p;return 0;}
WIN_ABI uint32_t GetLastError(void) {return 0;}
WIN_ABI uint64_t GetTickCount64(void) {return 0;}
WIN_ABI uint32_t GetTempPathA(uint32_t n,char* b) {(void)n;(void)b;return 0;}
WIN_ABI gt6_handle GetProcessHeap(void) {return 0;}
WIN_ABI gt6_handle HeapAlloc(gt6_handle h,uint32_t f,uintptr_t s)
{(void)h;(void)f;(void)s;return 0;}
WIN_ABI int HeapFree(gt6_handle h,uint32_t f,gt6_handle p)
{(void)h;(void)f;(void)p;return 0;}
WIN_ABI void InitializeConditionVariable(void* p) {(void)p;}
WIN_ABI int InitializeCriticalSectionEx(void* p,uint32_t a,uint32_t b)
{(void)p;(void)a;(void)b;return 0;}
WIN_ABI void LeaveCriticalSection(void* p) {(void)p;}
WIN_ABI int ReadFile(gt6_handle f,void* b,uint32_t s,uint32_t* n,void* o)
{(void)f;(void)b;(void)s;(void)n;(void)o;return 0;}
WIN_ABI int SleepConditionVariableCS(void* a,void* b,uint32_t c)
{(void)a;(void)b;(void)c;return 0;}
WIN_ABI void WakeAllConditionVariable(void* p) {(void)p;}
WIN_ABI gt6_handle CreateFileA(const char* s, uint32_t a, uint32_t sh, void* sec,
                              uint32_t c, uint32_t att, gt6_handle t)
{ (void)s; (void)a; (void)sh; (void)sec; (void)c; (void)att; (void)t; return 0; }
WIN_ABI gt6_handle CreateThread(void* s, uintptr_t z, uint32_t (WIN_ABI *fn)(void*),
                               void* arg, uint32_t f, uint32_t* id)
{ (void)s; (void)z; (void)fn; (void)arg; (void)f; (void)id; return 0; }
WIN_ABI uint32_t GetModuleFileNameA(gt6_handle h, char* b, uint32_t c)
{ (void)h; (void)b; (void)c; return 0; }
WIN_ABI gt6_handle GetModuleHandleA(const char* s) { (void)s; return 0; }
WIN_ABI void* GetProcAddress(gt6_handle m, const char* s) { (void)m; (void)s; return 0; }
WIN_ABI gt6_handle LoadLibraryA(const char* s) { (void)s; return 0; }
WIN_ABI void Sleep(uint32_t ms) { (void)ms; }
WIN_ABI uintptr_t VirtualQuery(const void* a, gt6_mbi* b, uintptr_t sz)
{ (void)a; (void)b; (void)sz; return 0; }
WIN_ABI int WriteFile(gt6_handle f, const void* b, uint32_t sz, uint32_t* written, void* ov)
{ (void)f; (void)b; (void)sz; (void)written; (void)ov; return 0; }
