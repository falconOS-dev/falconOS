#pragma once

#include "bootinfo.h"

// Per-process address space.  falconOS M5 has one shared-kernel, per-thread
// userspace; `UserSpace` is what scheduler threads point at.  Sockets, exec,
// and per-process teardown are intentionally not built yet.
struct UserSpace {
    U64 pml4;          // physical PML4 address (identity-mapped in kernel)
    U64 brk;           // current userland heap break (page-unaligned allowed)
    U64 brk_mapped_end;  // mapped break, page aligned upward
    U64 brk_max;       // hard cap
    bool active;
};

constexpr U32 kPageSize = 4096;

U64 usermode_sbrk(S64 increment);  // returns previous break, or (U64)-1

bool usermode_run_init();  // load embedded init.elf and join it

bool usermode_elf_load(U64 pml4, const void* image, U64 size, U64* entry_out,
                       U64* brk_out);
