#ifndef GT6_WIN_MINIMAL_H
#define GT6_WIN_MINIMAL_H

#include <stdint.h>

/* Portable declarations of a few documented Win64 APIs. No Windows SDK. */
#define WIN_ABI __attribute__((ms_abi))
typedef void* gt6_handle;
typedef struct gt6_mbi {
    void* base_address;
    void* allocation_base;
    uint32_t allocation_protect;
    uint16_t partition_id;
    uint16_t reserved;
    uintptr_t region_size;
    uint32_t state;
    uint32_t protect;
    uint32_t type;
    uint32_t reserved_end;
} gt6_mbi;

extern WIN_ABI gt6_handle GetModuleHandleA(const char* module);
extern WIN_ABI gt6_handle LoadLibraryA(const char* module);
extern WIN_ABI void* GetProcAddress(gt6_handle module, const char* name);
extern WIN_ABI uint32_t GetModuleFileNameA(gt6_handle module, char* buffer, uint32_t capacity);
extern WIN_ABI uint32_t GetTempPathA(uint32_t capacity, char* buffer);
extern WIN_ABI gt6_handle CreateFileA(const char* name, uint32_t access, uint32_t share,
                                     void* security, uint32_t create, uint32_t attributes,
                                     gt6_handle template_file);
extern WIN_ABI int WriteFile(gt6_handle file, const void* buffer, uint32_t count,
                             uint32_t* written, void* overlapped);
extern WIN_ABI int ReadFile(gt6_handle file, void* buffer, uint32_t count,
                            uint32_t* read, void* overlapped);
extern WIN_ABI int CloseHandle(gt6_handle handle);
extern WIN_ABI gt6_handle CreateThread(void* security, uintptr_t stack_size,
                                      uint32_t (WIN_ABI *entry)(void*), void* argument,
                                      uint32_t flags, uint32_t* thread_id);
extern WIN_ABI void Sleep(uint32_t milliseconds);
extern WIN_ABI uint64_t GetTickCount64(void);
extern WIN_ABI uint32_t GetFileAttributesA(const char* path);
extern WIN_ABI uintptr_t VirtualQuery(const void* address, gt6_mbi* result, uintptr_t size);

#endif
