#include "block.h"
#include "bootmode.h"
#include "lib.h"

namespace {
BlockDevice* g_block_devices[kBlockMaxDevices];
U32 g_block_count = 0;

bool name_equals(const char* a, const char* b) {
    U32 index = 0;
    while (a[index] != '\0' && b[index] != '\0') {
        if (a[index] != b[index]) return false;
        ++index;
    }
    return a[index] == b[index];
}
}  // namespace

bool block_register(BlockDevice* device) {
    if (device == nullptr || g_block_count >= kBlockMaxDevices) return false;
    device->active = true;
    g_block_devices[g_block_count++] = device;
    return true;
}

U32 block_count() { return g_block_count; }

BlockDevice* block_find(const char* name) {
    for (U32 index = 0; index < g_block_count; ++index) {
        if (name_equals(g_block_devices[index]->name, name))
            return g_block_devices[index];
    }
    return nullptr;
}

BlockDevice* block_at(U32 index) {
    return index < g_block_count ? g_block_devices[index] : nullptr;
}

bool block_read(BlockDevice* device, U64 lba, void* buffer) {
    if (device == nullptr || buffer == nullptr || !device->active ||
        device->read_sector == nullptr || lba >= device->sector_count)
        return false;
    return device->read_sector(device, lba, buffer);
}

bool block_write(BlockDevice* device, U64 lba, const void* buffer) {
    // Live-USB hard stop: in live mode nothing may write any disk, marked
    // scratch or not, internal or removable.  Every disk write in the
    // kernel funnels through here.
    if (bootmode_live()) return false;
    if (device == nullptr || buffer == nullptr || !device->active ||
        device->read_only || device->write_sector == nullptr ||
        lba >= device->sector_count)
        return false;
    return device->write_sector(device, lba, buffer);
}

bool block_read_at(BlockDevice* device, U64 byte_offset, void* buffer,
                   U64 length) {
    if (device == nullptr || buffer == nullptr) return false;
    if (length == 0) return true;
    const U32 sector_size = device->sector_size;
    U64 remaining = length;
    auto* out = static_cast<U8*>(buffer);
    U64 position = byte_offset;

    // scratch sector for unaligned reads; caller buffer may start unaligned
    while (remaining != 0) {
        const U64 lba = position / sector_size;
        const U32 in_sector = static_cast<U32>(position % sector_size);
        if (lba >= device->sector_count) return false;

        // full aligned sector fast path
        if (in_sector == 0 && remaining >= sector_size) {
            if (!block_read(device, lba, out)) return false;
            out += sector_size;
            remaining -= sector_size;
            position += sector_size;
            continue;
        }
        // partial sector: read + copy
        U8 scratch[4096];
        if (sector_size > sizeof(scratch)) return false;
        if (!block_read(device, lba, scratch)) return false;
        U64 chunk = remaining;
        const U64 sector_available = sector_size - in_sector;
        if (chunk > sector_available) chunk = sector_available;
        memcpy(out, scratch + in_sector, chunk);
        out += chunk;
        remaining -= chunk;
        position += chunk;
    }
    return true;
}
