#include "m7_installer.h"
#include "block.h"
#include "bootmode.h"
#include "fat32.h"
#include "heap.h"
#include "io.h"
#include "lib.h"
#include "panic.h"
#include "pmm.h"
#include "vfs.h"

namespace {
constexpr U32 kSectorSize = 512;
constexpr U32 kGptEntries = 128;
constexpr U32 kGptEntrySize = 128;
constexpr U32 kGptEntrySectors = kGptEntries * kGptEntrySize / kSectorSize;
constexpr U32 kGptEntriesLba = 2;
constexpr U32 kEspFirstLba = 2048;
constexpr U32 kEspSectors = 131072;      // 64 MiB FAT32 ESP
constexpr U32 kFalconFsSectors = 32768;  // 16 MiB FalconFS
constexpr U32 kFalconFsFirstLba = kEspFirstLba + kEspSectors;

const U8 kEspTypeGuid[16] = {
    40, 115, 42, 193, 31, 248, 210, 17, 186, 75, 0, 160, 201, 62, 201, 59,
};
const U8 kFalconFsTypeGuid[16] = {
    0, 13, 28, 244, 55, 77, 55, 77, 128, 0, 0, 0, 0, 0, 0, 3,
};
const U8 kDiskGuid[16] = {
    0, 13, 28, 244, 55, 77, 55, 77, 128, 0, 0, 0, 0, 0, 0, 1,
};
const U8 kEspPartitionGuid[16] = {
    0, 13, 28, 244, 55, 77, 55, 77, 128, 0, 0, 0, 0, 0, 0, 2,
};
const U8 kFalconFsPartitionGuid[16] = {
    0, 13, 28, 244, 55, 77, 55, 77, 128, 0, 0, 0, 0, 0, 0, 4,
};

const U8* g_bootloader = nullptr;
U32 g_bootloader_size = 0;
const U8* g_kernel = nullptr;
U32 g_kernel_size = 0;
bool g_source_ready = false;

void put32(U8* out, U32 value) {
    out[0] = static_cast<U8>(value & 0xFF);
    out[1] = static_cast<U8>((value >> 8) & 0xFF);
    out[2] = static_cast<U8>((value >> 16) & 0xFF);
    out[3] = static_cast<U8>((value >> 24) & 0xFF);
}
void put64(U8* out, U64 value) {
    for (U32 i = 0; i < 8; ++i) out[i] = static_cast<U8>((value >> (i * 8)) & 0xFF);
}
U32 get32(const U8* in) {
    return static_cast<U32>(in[0]) | (static_cast<U32>(in[1]) << 8) |
           (static_cast<U32>(in[2]) << 16) | (static_cast<U32>(in[3]) << 24);
}
U64 get64(const U8* in) {
    U64 value = 0;
    for (U32 i = 0; i < 8; ++i) value |= static_cast<U64>(in[i]) << (i * 8);
    return value;
}

U32 crc32_update(U32 state, const U8* data, U32 length) {
    for (U32 i = 0; i < length; ++i) {
        state ^= data[i];
        for (U32 bit = 0; bit < 8; ++bit)
            state = (state >> 1) ^ (0xEDB88320u & (0u - (state & 1u)));
    }
    return state;
}
U32 crc32(const U8* data, U32 length) { return ~crc32_update(0xFFFFFFFFu, data, length); }

bool equals(const char* a, const char* b) {
    while (*a != '\0' && *b != '\0') { if (*a++ != *b++) return false; }
    return *a == *b;
}

bool scratch_marked(BlockDevice* device) {
    if (device == nullptr || device->sector_size != kSectorSize) return false;
    if (device->sector_count < kFalconFsFirstLba + kFalconFsSectors + 34)
        return false;
    U8 sector[kSectorSize];
    if (!block_read(device, 2, sector)) return false;
    return memcmp(sector, kM7ScratchMagic, sizeof(kM7ScratchMagic) - 1) == 0;
}

void set_gpt_name(U8* entry, const char* name) {
    for (U32 i = 0; i < 36; ++i) { entry[56 + i * 2] = 0; entry[56 + i * 2 + 1] = 0; }
    U32 i = 0;
    while (name[i] != '\0' && i < 35) { entry[56 + i * 2] = (U8)name[i]; ++i; }
}

void make_partition(U8* entry, const U8 type_guid[16], const U8 unique_guid[16],
                    U64 first_lba, U64 last_lba, const char* name) {
    memset(entry, 0, kGptEntrySize);
    memcpy(entry + 0, type_guid, 16);
    memcpy(entry + 16, unique_guid, 16);
    put64(entry + 32, first_lba);
    put64(entry + 40, last_lba);
    put64(entry + 48, 0);  // attributes
    set_gpt_name(entry, name);
}

bool write_gpt(BlockDevice* target, U64 disk_sectors) {
    if (disk_sectors < kFalconFsFirstLba + kFalconFsSectors + 34) return false;

    const U32 backup_header_lba = static_cast<U32>(disk_sectors - 1);
    const U32 backup_entries_lba = backup_header_lba - kGptEntrySectors;
    const U32 first_usable_lba = kGptEntriesLba + kGptEntrySectors;
    const U32 last_usable_lba = backup_entries_lba - 1;
    const U64 falconfs_last = kFalconFsFirstLba + kFalconFsSectors - 1;
    if (falconfs_last > last_usable_lba) return false;

    const U32 entries_len = kGptEntries * kGptEntrySize;
    auto* entries = static_cast<U8*>(kmalloc(entries_len));
    if (entries == nullptr) return false;
    memset(entries, 0, entries_len);

    make_partition(entries + 0 * kGptEntrySize, kEspTypeGuid, kEspPartitionGuid,
                   kEspFirstLba, kEspFirstLba + kEspSectors - 1, "falconOS ESP");
    make_partition(entries + 1 * kGptEntrySize, kFalconFsTypeGuid,
                   kFalconFsPartitionGuid, kFalconFsFirstLba, falconfs_last,
                   "FalconFS");

    const U32 entries_crc = crc32(entries, entries_len);

    U8 mbr[kSectorSize];
    memset(mbr, 0, sizeof(mbr));
    mbr[446 + 4] = 0xEE;
    put32(mbr + 446 + 8, 1);
    put32(mbr + 446 + 12, disk_sectors - 1 > 0xFFFFFFFFULL ? 0xFFFFFFFF : (U32)(disk_sectors - 1));
    mbr[510] = 0x55; mbr[511] = 0xAA;
    bool ok = block_write(target, 0, mbr);

    U8 header[kSectorSize];
    auto emit_header = [&](U32 current_lba, U32 backup_lba, U32 entries_lba,
                           U32 out_lba) -> bool {
        memset(header, 0, sizeof(header));
        memcpy(header + 0, "EFI PART", 8);
        put32(header + 8, 0x00010000);   // revision 1.0
        put32(header + 12, 92);          // header size
        put32(header + 16, 0);           // CRC placeholder
        put32(header + 20, 0);           // reserved
        put64(header + 24, current_lba);
        put64(header + 32, backup_lba);
        put64(header + 40, first_usable_lba);
        put64(header + 48, last_usable_lba);
        memcpy(header + 56, kDiskGuid, 16);
        put64(header + 72, entries_lba);
        put32(header + 80, kGptEntries);
        put32(header + 84, kGptEntrySize);
        put32(header + 88, entries_crc);
        put32(header + 16, crc32(header, 92));
        return block_write(target, out_lba, header);
    };

    if (ok) ok = emit_header(1, backup_header_lba, kGptEntriesLba, 1);
    // entries to primary + backup
    if (ok) {
        U8 empty[kSectorSize]; memset(empty,0,sizeof(empty));
        (void)empty;
    }
    // Write primary + backup entry arrays one sector at a time.
    for (U32 s = 0; s < kGptEntrySectors && ok; ++s) {
        ok = block_write(target, kGptEntriesLba + s, entries + s * kSectorSize);
    }
    for (U32 s = 0; s < kGptEntrySectors && ok; ++s) {
        ok = block_write(target, backup_entries_lba + s, entries + s * kSectorSize);
    }
    if (ok) ok = emit_header(backup_header_lba, 1, backup_entries_lba, backup_header_lba);

    kfree(entries);
    return ok;
}

/* ------------------------- partition view ---------------------------- */

struct PartitionContext {
    BlockDevice* parent;
    U64 start_lba;
};

PartitionContext g_partition_ctx;
BlockDevice g_partition_device;
PartitionContext g_mount_ctx;
BlockDevice g_mount_device;

bool part_read(BlockDevice* device, U64 lba, void* buffer) {
    auto* ctx = static_cast<PartitionContext*>(device->context);
    if (ctx == nullptr || ctx->parent == nullptr || lba >= device->sector_count)
        return false;
    return block_read(ctx->parent, ctx->start_lba + lba, buffer);
}
bool part_write(BlockDevice* device, U64 lba, const void* buffer) {
    auto* ctx = static_cast<PartitionContext*>(device->context);
    if (ctx == nullptr || ctx->parent == nullptr || lba >= device->sector_count)
        return false;
    return block_write(ctx->parent, ctx->start_lba + lba, buffer);
}

void init_partition(BlockDevice* partition, PartitionContext* ctx,
                    BlockDevice* parent, U64 start_lba, U64 sector_count,
                    const char* name) {
    memset(partition, 0, sizeof(*partition));
    memset(ctx, 0, sizeof(*ctx));
    ctx->parent = parent;
    ctx->start_lba = start_lba;
    partition->active = true;
    partition->read_only = false;
    partition->sector_size = kSectorSize;
    partition->sector_count = sector_count;
    partition->context = ctx;
    partition->read_sector = part_read;
    partition->write_sector = part_write;
    // `name` fields in BlockDevice
    U32 i = 0;
    while (name[i] != '\0' && i + 1 < kBlockMaxName) { partition->name[i] = name[i]; ++i; }
    partition->name[i] = '\0';
}

bool find_gpt_partition(BlockDevice* target, const U8 type_guid[16],
                        U64* first_lba_out, U64* last_lba_out) {
    if (target == nullptr || !target->active || target->sector_size != kSectorSize)
        return false;
    U8 header[kSectorSize];
    if (!block_read(target, 1, header)) return false;
    if (memcmp(header + 0, "EFI PART", 8) != 0) return false;
    const U32 entries_lba = static_cast<U32>(get64(header + 72));
    const U32 entry_count = get32(header + 80);
    const U32 entry_size = get32(header + 84);
    if (entry_count == 0 || entry_count > 256 || entry_size != kGptEntrySize)
        return false;

    U8* entries = static_cast<U8*>(kmalloc(entry_count * entry_size));
    if (entries == nullptr) return false;
    bool found = false;
    U32 sectors = (entry_count * entry_size + kSectorSize - 1) / kSectorSize;
    bool ok = true;
    for (U32 s = 0; s < sectors; ++s) {
        if (!block_read(target, entries_lba + s, entries + s * kSectorSize)) { ok = false; break; }
    }
    if (ok) {
        for (U32 i = 0; i < entry_count; ++i) {
            U8* entry = entries + i * entry_size;
            if (memcmp(entry + 0, type_guid, 16) != 0) continue;
            *first_lba_out = get64(entry + 32);
            *last_lba_out = get64(entry + 40);
            found = true;
            break;
        }
    }
    kfree(entries);
    return found;
}
}  // namespace

void m7_installer_set_source(const FalconBootInfo* boot_info) {
    g_bootloader = nullptr;
    g_kernel = nullptr;
    g_bootloader_size = 0;
    g_kernel_size = 0;
    g_source_ready = false;
    if (boot_info == nullptr) return;

    if (boot_info->kernel_file_physical != 0 &&
        boot_info->kernel_file_size != 0 &&
        boot_info->kernel_file_size <= 0xFFFFFFFFULL &&
        boot_info->kernel_file_physical < 0x100000000ULL) {
        g_kernel = reinterpret_cast<const U8*>(boot_info->kernel_file_physical);
        g_kernel_size = static_cast<U32>(boot_info->kernel_file_size);
    }
    if (boot_info->bootloader_file_physical != 0 &&
        boot_info->bootloader_file_size != 0 &&
        boot_info->bootloader_file_size <= 0xFFFFFFFFULL &&
        boot_info->bootloader_file_physical < 0x100000000ULL) {
        g_bootloader = reinterpret_cast<const U8*>(boot_info->bootloader_file_physical);
        g_bootloader_size = static_cast<U32>(boot_info->bootloader_file_size);
    }
    g_source_ready = g_bootloader != nullptr && g_bootloader_size != 0 &&
                     g_kernel != nullptr && g_kernel_size != 0;
}

bool m7_installer_source_ready() { return g_source_ready; }

void m7_installer_list_disks() {
    serial_write("falconOS installer disks:\n");
    const U32 count = block_count();
    if (count == 0) serial_write("  (no block devices)\n");
    for (U32 i = 0; i < count; ++i) {
        BlockDevice* device = block_at(i);
        if (device == nullptr) continue;
        serial_write("  "); serial_write_dec(i); serial_write(": ");
        serial_write(device->name);
        serial_write(" sectors="); serial_write_dec(device->sector_count);
        serial_write(" sector_size="); serial_write_dec(device->sector_size);
        serial_write(" read_only="); serial_write_dec(device->read_only ? 1 : 0);
        serial_write(" scratch_marked="); serial_write_dec(scratch_marked(device) ? 1 : 0);
        serial_write("\n");
    }
    serial_write("Required confirmation: "); serial_write(kM7InstallConfirmation); serial_write("\n");
}

bool m7_installer_install(U32 disk_index, const char* typed_confirmation) {
    if (bootmode_live()) {
        serial_write("installer: refused; live mode never installs\n");
        return false;
    }
    if (typed_confirmation == nullptr ||
        !equals(typed_confirmation, kM7InstallConfirmation)) {
        serial_write("installer: refused; type exactly ERASE FALCONOS\n");
        return false;
    }
    if (!g_source_ready) {
        serial_write("installer: refused; boot source BOOTX64.EFI + KERNEL.ELF not retained\n");
        return false;
    }
    BlockDevice* target = block_at(disk_index);
    if (target == nullptr || !target->active || target->read_only ||
        target->write_sector == nullptr || target->read_sector == nullptr ||
        target->sector_size != kSectorSize) {
        serial_write("installer: refused; target is not a writable 512-byte block device\n");
        return false;
    }
    if (!scratch_marked(target)) {
        serial_write("installer: refused; target not explicitly marked QEMU scratch\n");
        return false;
    }

    serial_write("installer: erasing + partitioning explicitly marked scratch disk '");
    serial_write(target->name); serial_write("'\n");

    fs_unmount();
    if (!write_gpt(target, target->sector_count)) {
        serial_write("installer: GPT write failed\n"); return false;
    }

    if (!fat32_format_esp(target, kEspFirstLba, kEspSectors, g_bootloader,
                          g_bootloader_size, g_kernel, g_kernel_size)) {
        serial_write("installer: FAT32 ESP format/populate failed\n"); return false;
    }

    init_partition(&g_partition_device, &g_partition_ctx, target,
                   kFalconFsFirstLba, kFalconFsSectors, "falconfs-root");
    if (!falconfs_format(&g_partition_device, true)) {
        serial_write("installer: FalconFS format failed\n"); return false;
    }

    serial_write("falconOS: M7 inos installer OK\n");
    return true;
}

bool m7_installer_install_syscall(U32 disk_index, const char* typed_confirmation) {
    return m7_installer_install(disk_index, typed_confirmation);
}

bool m7_mount_falconfs_disk(BlockDevice* target) {
    U64 first = 0;
    U64 last = 0;
    if (!find_gpt_partition(target, kFalconFsTypeGuid, &first, &last)) return false;
    if (first == 0 || last < first || last - first + 1 < 8) return false;

    fs_unmount();
    init_partition(&g_mount_device, &g_mount_ctx, target, first,
                   last - first + 1, "falconfs-root");
    return fs_mount(&g_mount_device);
}

bool m7_mount_falconfs_disk_index(U32 disk_index) {
    return m7_mount_falconfs_disk(block_at(disk_index));
}

void m7_installer_selftest(U32 disk_index) {
    bool refused = !m7_installer_install(disk_index, "erase");
    bool ok = refused && m7_installer_install(disk_index, kM7InstallConfirmation);
    serial_write(ok ? "falconOS: M7 inos test OK\n"
                    : "falconOS: M7 inos test FAILED\n");
}
