#include "heap.h"
#include "io.h"
#include "lib.h"
#include "panic.h"
#include "pmm.h"

namespace {
constexpr U64 kHeapPages = 1024;  // 4 MiB
constexpr U64 kAlign = 16;
constexpr U64 kMagic = 0x46414C434F4E4845ULL;  // "FALCONHE"

struct alignas(16) Block {
    U64 size;
    Block* next;
    U64 magic;
    U32 free;
    U32 reserved;
};

static_assert(sizeof(Block) == 32, "heap block header size");

Block* g_head = nullptr;
U64 g_used = 0;
U64 g_total = 0;

U64 align_up(U64 value) {
    return (value + (kAlign - 1)) & ~(kAlign - 1);
}
}  // namespace

void heap_init() {
    const U64 arena = pmm_alloc_pages(kHeapPages);
    if (arena == 0) {
        panic("heap: cannot allocate arena");
    }

    g_head = reinterpret_cast<Block*>(arena);
    g_head->size = kHeapPages * 4096 - sizeof(Block);
    g_head->next = nullptr;
    g_head->magic = kMagic;
    g_head->free = 1;
    g_head->reserved = 0;
    g_used = 0;
    g_total = g_head->size;

    serial_write("falconOS: heap arena=");
    serial_write_dec(kHeapPages * 4);
    serial_write(" KiB\n");
}

void* kmalloc(U64 size) {
    if (size == 0) {
        return nullptr;
    }
    size = align_up(size);

    Block* block = g_head;
    while (block != nullptr) {
        if (block->free && block->size >= size) {
            if (block->size >= size + sizeof(Block) + kAlign) {
                auto* rest = reinterpret_cast<Block*>(
                    reinterpret_cast<U8*>(block + 1) + size);
                rest->size = block->size - size - sizeof(Block);
                rest->next = block->next;
                rest->magic = kMagic;
                rest->free = 1;
                rest->reserved = 0;
                block->size = size;
                block->next = rest;
            }
            block->free = 0;
            g_used += block->size;
            return block + 1;
        }
        block = block->next;
    }
    return nullptr;
}

void* kcalloc(U64 count, U64 size) {
    if (count != 0 && size > (~0ULL) / count) {
        return nullptr;
    }
    const U64 bytes = count * size;
    void* memory = kmalloc(bytes);
    if (memory != nullptr) {
        memset(memory, 0, bytes);
    }
    return memory;
}

void kfree(void* pointer) {
    if (pointer == nullptr) {
        return;
    }

    auto* block = static_cast<Block*>(pointer) - 1;
    if (block->magic != kMagic || block->free) {
        panic("heap: invalid free");
    }

    if (g_used >= block->size) {
        g_used -= block->size;
    }
    block->free = 1;

    if (block->next != nullptr && block->next->free) {
        block->size += sizeof(Block) + block->next->size;
        block->next = block->next->next;
    }

    Block* previous = g_head;
    while (previous != nullptr && previous->next != block) {
        previous = previous->next;
    }
    if (previous != nullptr && previous->free) {
        previous->size += sizeof(Block) + block->size;
        previous->next = block->next;
    }
}

U64 heap_used() {
    return g_used;
}

U64 heap_total() {
    return g_total;
}
