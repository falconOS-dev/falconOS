#include "usermode.h"
#include "lib.h"
#include "paging.h"
#include "panic.h"
#include "pmm.h"
#include "sched.h"

extern "C" const U8 kUserInitElf[];
extern "C" const U64 kUserInitElfSize;

namespace {
constexpr U64 kPtLoad = 1;
constexpr U64 kPageMask = kPageSize - 1;

U64 page_align_up(U64 value) {
    return (value + kPageMask) & ~kPageMask;
}

struct Elf64Header {
    U8 ident[16];
    U16 type;
    U16 machine;
    U32 version;
    U64 entry;
    U64 phoff;
    U64 shoff;
    U32 flags;
    U16 ehsize;
    U16 phentsize;
    U16 phnum;
    U16 shentsize;
    U16 shnum;
    U16 shstrndx;
};

struct Elf64Phdr {
    U32 type;
    U32 flags;
    U64 offset;
    U64 vaddr;
    U64 paddr;
    U64 filesz;
    U64 memsz;
    U64 align;
};

static_assert(sizeof(Elf64Header) == 64, "ELF64 header size");
static_assert(sizeof(Elf64Phdr) == 56, "ELF64 program header size");
}  // namespace

bool usermode_elf_load(U64 pml4, const void* image, U64 size, U64* entry_out,
                       U64* brk_out) {
    const auto* file = static_cast<const U8*>(image);
    if (file == nullptr || size < sizeof(Elf64Header)) {
        return false;
    }
    const auto* header = reinterpret_cast<const Elf64Header*>(file);

    if (memcmp(header->ident, "\x7F" "ELF", 4) != 0) return false;
    if (header->ident[4] != 2 /*ELFCLASS64*/) return false;
    if (header->ident[5] != 1 /*ELFDATA2LSB*/) return false;
    if (header->ident[6] != 1 /*EV_CURRENT*/) return false;
    if (header->machine != 62 /*EM_X86_64*/) return false;
    if (header->type != 2 /*ET_EXEC*/) return false;
    if (header->phentsize < sizeof(Elf64Phdr)) return false;

    const U64 phoff = header->phoff;
    const U64 phnum = header->phnum;
    if (phoff + phnum * header->phentsize > size) return false;
    if (header->entry < kUserBase || header->entry >= kUserStacksBase) {
        return false;
    }

    U64 max_end = kUserBase;

    for (U64 index = 0; index < phnum; ++index) {
        const auto* ph = reinterpret_cast<const Elf64Phdr*>(
            file + phoff + index * header->phentsize);
        if (ph->type != kPtLoad) continue;

        if (ph->filesz > ph->memsz) return false;
        if (ph->offset + ph->filesz > size) return false;
        if (ph->vaddr < kUserBase) return false;
        if (ph->memsz == 0) continue;
        if (ph->vaddr + ph->memsz > kUserStacksBase) return false;

        for (U64 byte = 0; byte < ph->memsz; ++byte) {
            const U64 va = ph->vaddr + byte;
            const U64 physical =
                paging_alloc_user_page(pml4, va & ~kPageMask, true);
            if (physical == 0) return false;
            auto* destination = reinterpret_cast<U8*>(physical + (va & kPageMask));
            const U8 value = byte < ph->filesz
                                 ? file[ph->offset + byte]
                                 : static_cast<U8>(0);
            *destination = value;
        }

        if (ph->vaddr + ph->memsz > max_end) {
            max_end = ph->vaddr + ph->memsz;
        }
    }

    if (entry_out != nullptr) *entry_out = header->entry;
    if (brk_out != nullptr) *brk_out = page_align_up(max_end);
    return true;
}

U64 usermode_sbrk(S64 increment) {
    auto* space = static_cast<UserSpace*>(sched_current_space());
    if (space == nullptr || !space->active) {
        return static_cast<U64>(-1);
    }

    const U64 old_break = space->brk;
    if (increment == 0) return old_break;

    const S64 signed_old = static_cast<S64>(space->brk);
    const S64 signed_new = signed_old + increment;
    if (signed_new < static_cast<S64>(kUserBase) ||
        static_cast<U64>(signed_new) > space->brk_max) {
        return static_cast<U64>(-1);
    }
    const U64 new_break = static_cast<U64>(signed_new);

    if (new_break > space->brk_mapped_end) {
        const U64 target_end = page_align_up(new_break);
        for (U64 va = space->brk_mapped_end; va < target_end;
             va += kPageSize) {
            if (paging_alloc_user_page(space->pml4, va, true) == 0) {
                return static_cast<U64>(-1);
            }
        }
        space->brk_mapped_end = target_end;
    }

    space->brk = new_break;
    return old_break;
}

namespace {
UserSpace g_init_space;

void map_user_stack(U64 pml4, U64 id, U64* base_out, U64* top_out) {
    const U64 user_stack_base = kUserStacksBase + id * kUserStackSize;
    const U64 user_stack_top =
        (user_stack_base + kUserStackSize - 16) & ~0xFULL;
    for (U64 offset = 0; offset < kUserStackSize; offset += kPageSize) {
        if (paging_alloc_user_page(pml4, user_stack_base + offset, true) ==
            0) {
            panic("M5: user stack mapping failed");
        }
    }
    *base_out = user_stack_base;
    *top_out = user_stack_top;
}
}  // namespace

bool usermode_run_init() {
    U64 pml4 = paging_clone_kernel();
    if (pml4 == 0) {
        panic("M5: cannot clone kernel page tables");
    }

    memset(&g_init_space, 0, sizeof(g_init_space));
    g_init_space.pml4 = pml4;
    g_init_space.active = true;
    g_init_space.brk_max = kUserStacksBase;

    U64 entry = 0;
    U64 brk = 0;
    if (!usermode_elf_load(pml4, kUserInitElf, kUserInitElfSize, &entry,
                           &brk)) {
        panic("M5: embedded init.elf failed to load");
    }
    g_init_space.brk = brk;
    g_init_space.brk_mapped_end = brk;

    const U64 id = sched_next_id();
    U64 user_stack_base = 0;
    U64 user_stack_top = 0;
    map_user_stack(pml4, id, &user_stack_base, &user_stack_top);

    const U64 created = sched_create_user(entry, 0, user_stack_top,
                                          user_stack_base, kUserStackSize,
                                          pml4, &g_init_space, "init");
    if (created == 0) {
        panic("M5: sched_create_user failed");
    }

    sched_thread_join(created);
    return true;
}
