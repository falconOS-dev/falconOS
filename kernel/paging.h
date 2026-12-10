#pragma once

#include "bootinfo.h"

// Userland lives in PML4 slot 1, far above the shared 4 GiB identity map.
constexpr U64 kUserBase = 0x0000008000000000ULL;       // 512 GiB
constexpr U64 kUserRegionSize = 0x0000000010000000ULL;  // 256 MiB
constexpr U64 kUserStacksBase = kUserBase + 0x01000000ULL;  // +16 MiB
constexpr U64 kUserStackSize = 64 * 1024;
constexpr U32 kUserStackSlots = 32;

void paging_init();
void paging_mark_uncached(U64 physical);

U64 paging_kernel_cr3();
U64 paging_clone_kernel();  // new PML4 sharing kernel maps, empty user slots

// Map device MMIO anywhere in physical address space into a kernel virtual
// page range (uncached); returns the mapped virtual address or 0.
U64 paging_map_mmio(U64 physical, U64 length);

// Maps one 4 KiB user page; allocates the page if none exists.
// Returns the physical address backing `vaddr`, or 0 on failure.
U64 paging_alloc_user_page(U64 pml4, U64 vaddr, bool writable);
U64 paging_user_physical(U64 pml4, U64 vaddr);  // physical frame or 0
