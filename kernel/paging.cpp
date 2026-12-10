#include "paging.h"
#include "io.h"
#include "lib.h"

namespace {
constexpr U64 kPresent = 1ULL << 0;
constexpr U64 kWritable = 1ULL << 1;
constexpr U64 kHugePage = 1ULL << 7;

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
