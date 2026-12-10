#pragma once

#include "bootinfo.h"

// Simple sector-oriented block devices.  Nothing here writes to a real disk;
// callers (and tests) choose scratch media explicitly.  No caching, no
// partitioning, no filesystem.
constexpr U32 kBlockMaxDevices = 8;
constexpr U32 kBlockMaxName = 24;

struct BlockDevice {
    bool active;
    bool read_only;
    U32 sector_size;     // bytes per sector (512 or 4096)
    U64 sector_count;    // total sectors
    char name[kBlockMaxName];
    void* context;
    bool (*read_sector)(BlockDevice* device, U64 lba, void* buffer);
    bool (*write_sector)(BlockDevice* device, U64 lba, const void* buffer);
};

bool block_register(BlockDevice* device);   // takes ownership of `device`
U32 block_count();
BlockDevice* block_find(const char* name);
BlockDevice* block_at(U32 index);

bool block_read(BlockDevice* device, U64 lba, void* buffer);
bool block_write(BlockDevice* device, U64 lba, const void* buffer);
bool block_read_at(BlockDevice* device, U64 byte_offset, void* buffer,
                   U64 length);  // convenience, unaligned-safe
