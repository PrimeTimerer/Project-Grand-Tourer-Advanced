/* SPDX-License-Identifier: MIT
 * Compile against EXACT pinned ps3recomp after applying patch 0091:
 * cc -std=c11 -O1 -g -D_GNU_SOURCE -ffunction-sections -fdata-sections
 *    -I<ps3recomp>/include -I<ps3recomp>/runtime/syscalls
 *    <ps3recomp>/runtime/syscalls/sys_memory.c
 *    tests/test_guest_descriptor_allocator.c -Wl,--gc-sections -o /tmp/test_gt6_guest_alloc
 * This is an OPTIONAL integration test: make test does not have ps3recomp.
 * Reserve virtual guest space only; no 4 GiB physical memory is committed.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#include "sys_memory.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <stdint.h>

uint8_t *vm_base;
uint32_t ppu_vm_size;
uint32_t ppu_hle_inject_base = 0x0C000000u; /* outside user alloc range */
extern uint32_t gt6_native_guest_alloc_descriptor_page(void);

static uint64_t skip_loaded_elf(uint64_t start, uint64_t end)
{
    /* Synthetic ELF segment overlapping the allocator's first 192 KiB. */
    if (start < UINT64_C(0x10030000) && end > UINT64_C(0x10000000))
        return UINT64_C(0x10030000);
    return start;
}

int main(void)
{
    const size_t guest_space = (size_t)UINT64_C(0x100000000);
    vm_base = (uint8_t *)mmap(NULL, guest_space, PROT_NONE,
                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(vm_base != MAP_FAILED);
    ppu_vm_size = 0; /* matches Windows mode: vm_base != NULL signals ready */
    sys_memory_set_image_query(skip_loaded_elf);

    const uint32_t page = gt6_native_guest_alloc_descriptor_page();
    assert(page >= 0x10030000u && page < 0x20000000u);
    assert((page & 0xFFFFu) == 0);
    assert(g_sys_mem_allocs[0].active && g_sys_mem_allocs[0].addr == page &&
           g_sys_mem_allocs[0].size == 0x10000 &&
           g_sys_mem_allocs[0].page_size == 0x10000);
    for (size_t i=0;i<59;i++) assert(vm_base[page+i] == 0);
    memset(vm_base + page, 0xA7, 59);

    /* A normal game allocation must see the descriptor allocation and
     * never reuse its address. This exercises the same locked guest-memory
     * allocator as sys_memory_allocate, not a separate unrelated counter. */
    ppu_context guest = {0};
    guest.gpr[3] = 0x10000u;
    guest.gpr[4] = SYS_MEMORY_PAGE_SIZE_64K;
    guest.gpr[5] = 0;
    assert(sys_memory_allocate(&guest) == CELL_OK);
    assert(g_sys_mem_allocs[1].active &&
           g_sys_mem_allocs[1].addr != page &&
           g_sys_mem_allocs[1].addr >= page + 0x10000u);
    assert(vm_base[page] == 0xA7); /* game's allocation did not overwrite it */
    assert(vm_base[g_sys_mem_allocs[1].addr] == 0);

    assert(munmap(vm_base, guest_space) == 0);
    puts("GT6 pinned sys_memory descriptor allocation: tracked/non-overlap PASS");
    return 0;
}
