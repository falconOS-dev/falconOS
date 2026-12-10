#include "paging.h"
#include "io.h"
#include "lib.h"
#include "pmm.h"

namespace {
constexpr U64 kPresent = 1ULL << 0;
constexpr U64 kWritable = 1ULL << 1;
constexpr U64 kUser = 1ULL << 2;
constexpr U64 kHugePage = 1ULL << 7;
constexpr U64 kFrameMask = 0x000FFFFFFFFFF000ULL;
constexpr U32 kPageSize = 4096;

alignas(4096) U64 g_pml4[512];
alignas(4096) U64 g_pdpt[512];
alignas(4096) U64 g_pd[4][512];
}  // namespace

extern "C" void write_cr3(U64 value);
extern "C" U64 read_cr3();

void paging_mark_uncached(U64 physical) {
    const U32 directory = static_cast<U32>(physical >> 30);
    const U32 entry = static_cast<U32>((physical >> 21) & 0x1FF);
    if (directory >= 4) {
        return;
    }
    g_pd[directory][entry] |= (1ULL << 4) | (1ULL << 3);  // PCD | PWT
    write_cr3(read_cr3());
}

void paging_init() {
    memset(g_pml4, 0, sizeof(g_pml4));
    memset(g_pdpt, 0, sizeof(g_pdpt));
    memset(g_pd, 0, sizeof(g_pd));

    g_pml4[0] = reinterpret_cast<U64>(g_pdpt) | kPresent | kWritable;
    for (U32 index = 0; index < 4; ++index) {
        g_pdpt[index] =
            reinterpret_cast<U64>(g_pd[index]) | kPresent | kWritable;
        for (U32 entry = 0; entry < 512; ++entry) {
            const U64 address =
                (static_cast<U64>(index) << 30) |
                (static_cast<U64>(entry) << 21);
            g_pd[index][entry] = address | kPresent | kWritable | kHugePage;
        }
    }

    write_cr3(reinterpret_cast<U64>(g_pml4));
    serial_write("falconOS: paging identity map 4 GiB, 2 MiB pages\n");
}


U64 paging_kernel_cr3() {
    return reinterpret_cast<U64>(g_pml4);
}

U64 paging_clone_kernel() {
    const U64 new_pml4_phys = pmm_alloc_page();
    if (new_pml4_phys == 0) {
        return 0;
    }
    auto* new_pml4 = reinterpret_cast<U64*>(new_pml4_phys);  // identity map
    memcpy(new_pml4, g_pml4, kPageSize);
    return new_pml4_phys;
}

namespace {
// Returns pointer to `level` table entry for `vaddr`, allocating tables.
// `pml4` is a physical address equal to a kernel virtual address.
U64* page_table_entry(U64 pml4, U64 vaddr, bool create, bool writable,
                      bool* ok) {
    auto* pml4_table = reinterpret_cast<U64*>(pml4);
    const U32 pml4_index = static_cast<U32>((vaddr >> 39) & 0x1FF);
    const U32 pdpt_index = static_cast<U32>((vaddr >> 30) & 0x1FF);
    const U32 pd_index = static_cast<U32>((vaddr >> 21) & 0x1FF);
    const U32 pt_index = static_cast<U32>((vaddr >> 12) & 0x1FF);

    auto allocate_table = []() -> U64 {
        const U64 table = pmm_alloc_page();
        if (table != 0) {
            memset(reinterpret_cast<void*>(table), 0, kPageSize);
        }
        return table;
    };

    if ((pml4_table[pml4_index] & kPresent) == 0) {
        if (!create) {
            if (ok != nullptr) *ok = false;
            return nullptr;
        }
        const U64 table = allocate_table();
        if (table == 0) {
            if (ok != nullptr) *ok = false;
            return nullptr;
        }
        pml4_table[pml4_index] = table | kPresent | kWritable | kUser;
    }
    auto* pdpt_table =
        reinterpret_cast<U64*>(pml4_table[pml4_index] & kFrameMask);
    if (pml4_index != 0) {
        pml4_table[pml4_index] |= kUser;
    }

    if ((pdpt_table[pdpt_index] & kPresent) == 0) {
        if (!create) {
            if (ok != nullptr) *ok = false;
            return nullptr;
        }
        const U64 table = allocate_table();
        if (table == 0) {
            if (ok != nullptr) *ok = false;
            return nullptr;
        }
        pdpt_table[pdpt_index] = table | kPresent | kWritable | kUser;
    }
    if (pml4_index != 0 || pdpt_index >= 4) {
        pdpt_table[pdpt_index] |= kUser;
    }
    auto* pd_table = reinterpret_cast<U64*>(pdpt_table[pdpt_index] & kFrameMask);

    if ((pd_table[pd_index] & kPresent) == 0) {
        if (!create) {
            if (ok != nullptr) *ok = false;
            return nullptr;
        }
        const U64 table = allocate_table();
        if (table == 0) {
            if (ok != nullptr) *ok = false;
            return nullptr;
        }
        pd_table[pd_index] = table | kPresent | kWritable | kUser;
    } else if ((pd_table[pd_index] & kHugePage) != 0) {
        // Cannot split a shared 2 MiB kernel mapping.
        if (ok != nullptr) *ok = false;
        return nullptr;
    }
    if (pml4_index != 0 || pdpt_index >= 4) {
        pd_table[pd_index] |= kUser;
    }
    auto* pt_table = reinterpret_cast<U64*>(pd_table[pd_index] & kFrameMask);
    (void)writable;

    if (ok != nullptr) *ok = true;
    return &pt_table[pt_index];
}
}  // namespace

U64 paging_alloc_user_page(U64 pml4, U64 vaddr, bool writable) {
    bool ok = false;
    U64* pte = page_table_entry(pml4, vaddr & ~0xFFFULL, true, writable, &ok);
    if (!ok || pte == nullptr) {
        return 0;
    }

    if ((*pte & kPresent) != 0) {
        if (writable) {
            *pte |= kWritable;
        }
        *pte |= kUser;
        return *pte & kFrameMask;
    }

    const U64 page = pmm_alloc_page();
    if (page == 0) {
        return 0;
    }
    memset(reinterpret_cast<void*>(page), 0, kPageSize);
    *pte = page | kPresent | kUser | (writable ? kWritable : 0);
    return page;
}

U64 paging_user_physical(U64 pml4, U64 vaddr) {
    bool ok = false;
    U64* pte = page_table_entry(pml4, vaddr & ~0xFFFULL, false, false, &ok);
    if (!ok || pte == nullptr || (*pte & kPresent) == 0) {
        return 0;
    }
    return *pte & kFrameMask;
}
