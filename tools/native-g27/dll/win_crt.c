/* Tiny Win64 CRT shims required by the MIT portable USB/FFB core.
 * Compiled -fno-builtin so these routines do not self-call. */
#include <stddef.h>
#include <stdint.h>
#include "win_minimal.h"
extern WIN_ABI void* GetProcessHeap(void);
extern WIN_ABI void* HeapAlloc(void* heap, uint32_t flags, uintptr_t bytes);
extern WIN_ABI int HeapFree(void* heap, uint32_t flags, void* ptr);

void* memset(void* dst, int byte, size_t count)
{
    volatile unsigned char* p=(volatile unsigned char*)dst;
    for (size_t i=0; i<count; i++) p[i]=(unsigned char)byte;
    return dst;
}

void* memcpy(void* dst, const void* src, size_t count)
{
    unsigned char* d=(unsigned char*)dst;
    const unsigned char* s=(const unsigned char*)src;
    for (size_t i=0; i<count; i++) d[i]=s[i];
    return dst;
}

void* malloc(size_t bytes)
{
    return HeapAlloc(GetProcessHeap(), 0, bytes);
}

void* calloc(size_t count, size_t size)
{
    if (size && count > SIZE_MAX/size) return 0;
    return HeapAlloc(GetProcessHeap(), 8u, count*size);
}

void free(void* ptr)
{
    if (ptr) (void)HeapFree(GetProcessHeap(), 0, ptr);
}
