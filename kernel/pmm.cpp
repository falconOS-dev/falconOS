#include "pmm.h"
#include "io.h"
#include "lib.h"
#include "panic.h"

namespace {
constexpr U64 kPageSize = 4096;
constexpr U64 kMaxPages = (4ULL * 1024 * 1024 * 1024) / kPageSize;
constexpr U64 kBitmapWords = kMaxPages / 64;

constexpr U32 kEfiConventionalMemory = 7;

struct EfiMemoryDescriptor {
    U32 type;
    U32 pad;
    U64 physical_start;
    U64 virtual_start;
    U64 number_of_pages;
    U64 attribute;
};

U64 g_bitmap[kBitmapWords];
U64 g_max_pages = 0;
U64 g_free_pages = 0;

inline bool is_free(U64 page) {
    return (g_bitmap[page / 64] & (1ULL << (page % 64))) == 0;
}

void mark_used(U64 page) {
    if (page >= g_max_pages) {
        return;
    }
    const U64 mask = 1ULL << (page % 64);
    if ((g_bitmap[page / 64] & mask) == 0) {
        g_bitmap[page / 64] |= mask;
        if (g_free_pages != 0) {
            --g_free_pages;
        }
    }
}

void mark_free(U64 page) {
    if (page >= g_max_pages) {
        return;
    }
    const U64 mask = 1ULL << (page % 64);
    if ((g_bitmap[page / 64] & mask) != 0) {
        g_bitmap[page / 64] &= ~mask;
        ++g_free_pages;
    }
}

void reserve_range(U64 start, U64 size) {
    if (size == 0) {
        return;
    }
    U64 first = start / kPageSize;
    U64 last = (start + size + kPageSize - 1) / kPageSize;
    for (U64 page = first; page < last; ++page) {
        mark_used(page);
    }
}
}  // namespace

extern "C" U8 __kernel_start[];
extern "C" U8 __kernel_end[];

void pmm_init(const FalconBootInfo& info) {
    memset(g_bitmap, 0xFF, sizeof(g_bitmap));
    g_max_pages = 0;
    g_free_pages = 0;

    const U64 descriptor_size = info.memory_map.descriptor_size;
    const U64 descriptor_count = info.memory_map.descriptor_count;
    if (descriptor_size < sizeof(EfiMemoryDescriptor) ||
        info.memory_map.map_physical == 0 || descriptor_count == 0) {
        panic("PMM: invalid memory map");
    }

    U64 highest = 0;
    for (U64 index = 0; index < descriptor_count; ++index) {
        const auto* descriptor = reinterpret_cast<const EfiMemoryDescriptor*>(
            info.memory_map.map_physical + index * descriptor_size);
        const U64 end =
            descriptor->physical_start + descriptor->number_of_pages * kPageSize;
        if (end > highest) {
            highest = end;
        }
    }

    g_max_pages = (highest + kPageSize - 1) / kPageSize;
    if (g_max_pages > kMaxPages) {
        g_max_pages = kMaxPages;
    }

    for (U64 index = 0; index < descriptor_count; ++index) {
        const auto* descriptor = reinterpret_cast<const EfiMemoryDescriptor*>(
            info.memory_map.map_physical + index * descriptor_size);
        if (descriptor->type != kEfiConventionalMemory) {
            continue;
        }
        U64 first = descriptor->physical_start / kPageSize;
        U64 last = (descriptor->physical_start +
                    descriptor->number_of_pages * kPageSize) /
                   kPageSize;
        if (last > g_max_pages) {
            last = g_max_pages;
        }
        for (U64 page = first; page < last; ++page) {
            mark_free(page);
        }
    }

    reserve_range(0, 0x100000);
    reserve_range(reinterpret_cast<U64>(__kernel_start),
                  reinterpret_cast<U64>(__kernel_end) -
                      reinterpret_cast<U64>(__kernel_start));
    reserve_range(reinterpret_cast<U64>(&info), sizeof(info));
    reserve_range(info.memory_map.map_physical, info.memory_map.map_size);

    serial_write("falconOS: PMM free_pages=");
    serial_write_dec(g_free_pages);
    serial_write(" max_pages=");
    serial_write_dec(g_max_pages);
    serial_write("\n");
}

U64 pmm_alloc_page() {
    const U64 words = (g_max_pages + 63) / 64;
    for (U64 index = 0; index < words; ++index) {
        U64 candidates = ~g_bitmap[index];
        while (candidates != 0) {
            const U32 bit = static_cast<U32>(__builtin_ctzll(candidates));
            const U64 page = index * 64 + bit;
            if (page >= g_max_pages) {
                break;
            }
            if (is_free(page)) {
                mark_used(page);
                const U64 address = page * kPageSize;
                memset(reinterpret_cast<void*>(address), 0, kPageSize);
                return address;
            }
            candidates &= candidates - 1;
        }
    }
    return 0;
}

U64 pmm_alloc_pages(U64 count) {
    if (count == 0 || count > g_max_pages) {
        return 0;
    }

    U64 run = 0;
    U64 start = 0;
    for (U64 page = 0; page < g_max_pages; ++page) {
        if (!is_free(page)) {
            run = 0;
            continue;
        }
        if (run == 0) {
            start = page;
        }
        ++run;
        if (run == count) {
            for (U64 index = 0; index < count; ++index) {
                mark_used(start + index);
            }
            const U64 address = start * kPageSize;
            memset(reinterpret_cast<void*>(address), 0, count * kPageSize);
            return address;
        }
    }
    return 0;
}

void pmm_free_page(U64 address) {
    mark_free(address / kPageSize);
}

void pmm_free_pages(U64 address, U64 count) {
    for (U64 index = 0; index < count; ++index) {
        mark_free(address / kPageSize + index);
    }
}

U64 pmm_free_page_count() {
    return g_free_pages;
}
