#include "fat32.h"
#include "block.h"
#include "heap.h"
#include "lib.h"

namespace {
constexpr U32 kSectorSize = 512;
constexpr U32 kReservedSectors = 32;
constexpr U32 kNumFats = 2;
constexpr U32 kRootCluster = 2;
constexpr U32 kFsInfoSector = 1;
constexpr U32 kBackupBootSector = 6;
constexpr U32 kSectorsPerCluster = 1;
constexpr U32 kMinClusterCount = 65525;  // FAT32 minimum
constexpr U32 kEof = 0x0FFFFFFFu;

void put16(U8* out, U16 value) {
    out[0] = static_cast<U8>(value & 0xFF);
    out[1] = static_cast<U8>(value >> 8);
}
void put32(U8* out, U32 value) {
    out[0] = static_cast<U8>(value & 0xFF);
    out[1] = static_cast<U8>((value >> 8) & 0xFF);
    out[2] = static_cast<U8>((value >> 16) & 0xFF);
    out[3] = static_cast<U8>((value >> 24) & 0xFF);
}

bool write_abs(BlockDevice* device, U64 partition_lba, U64 relative_lba,
               const void* data) {
    return block_write(device, partition_lba + relative_lba, data);
}

void name83(U8* out, const char* base, const char* extension) {
    memset(out, ' ', 11);
    U32 i = 0;
    while (base[i] != '\0' && i < 8) { out[i] = (U8)base[i]; ++i; }
    U32 j = 0;
    while (extension[j] != '\0' && j < 3) { out[8 + j] = (U8)extension[j]; ++j; }
}

void dir_entry(U8* entry, const U8 name11[11], U8 attr, U32 cluster,
               U32 size) {
    memset(entry, 0, 32);
    memcpy(entry + 0, name11, 11);
    entry[11] = attr;
    put16(entry + 14, 0);  // creation time
    put16(entry + 16, 0);  // creation date
    put16(entry + 18, 0);  // access date
    put16(entry + 20, static_cast<U16>((cluster >> 16) & 0xFFFF));
    put16(entry + 22, 0);  // write time
    put16(entry + 24, 0);  // write date
    put16(entry + 26, static_cast<U16>(cluster & 0xFFFF));
    put32(entry + 28, size);
}

U8* dot_name(bool dotdot) {
    static U8 name[11];
    memset(name, ' ', 11);
    name[0] = '.';
    if (dotdot) name[1] = '.';
    return name;
}

void chain(U32* fat, U32 first, U32 count) {
    if (count == 0) return;
    for (U32 i = 0; i + 1 < count; ++i) fat[first + i] = first + i + 1;
    fat[first + count - 1] = kEof;
}

bool copy_file_data(BlockDevice* device, U64 partition_lba, U64 data_start,
                    U32 first_cluster, const void* source_data, U32 length) {
    const auto* source = static_cast<const U8*>(source_data);
    U32 remaining = length;
    U32 source_offset = 0;
    U32 cluster = first_cluster;
    U8 sector[kSectorSize];
    while (remaining != 0) {
        memset(sector, 0, sizeof(sector));
        U32 chunk = remaining;
        if (chunk > kSectorSize) chunk = kSectorSize;
        memcpy(sector, source + source_offset, chunk);
        const U64 cluster_lba =
            data_start + static_cast<U64>(cluster - kRootCluster);  // spc=1
        if (!write_abs(device, partition_lba, cluster_lba, sector)) return false;
        source_offset += chunk;
        remaining -= chunk;
        ++cluster;  // contiguous chain
    }
    return true;
}
}  // namespace

bool fat32_format_esp(BlockDevice* device, U64 partition_lba,
                      U64 partition_sectors, const void* bootx64_efi,
                      U32 bootx64_efi_size, const void* kernel_elf,
                      U32 kernel_elf_size) {
    if (device == nullptr || !device->active || device->read_only) return false;
    if (device->sector_size != kSectorSize) return false;
    if (partition_sectors < kReservedSectors + kNumFats + 4) return false;
    if (bootx64_efi == nullptr || bootx64_efi_size == 0 ||
        kernel_elf == nullptr || kernel_elf_size == 0)
        return false;

    // Solve FAT size; one sector per cluster.
    U64 fat_sectors = 1;
    U64 cluster_count = 0;
    for (U32 iteration = 0; iteration < 16; ++iteration) {
        if (partition_sectors < kReservedSectors + kNumFats * fat_sectors + 4)
            return false;
        cluster_count =
            partition_sectors - kReservedSectors - kNumFats * fat_sectors;
        const U64 needed = (cluster_count + 2 + 127) / 128;
        if (needed == fat_sectors) break;
        fat_sectors = needed;
    }
    if (fat_sectors == 0 || cluster_count < kMinClusterCount) return false;
    if (fat_sectors > 0xFFFFFFFFULL) return false;

    const U64 data_start = kReservedSectors + kNumFats * fat_sectors;
    const U64 total_data_clusters =
        partition_sectors - kReservedSectors - kNumFats * fat_sectors;
    if (total_data_clusters < kMinClusterCount) return false;

    const U32 bootx_clusters = (bootx64_efi_size + kSectorSize - 1) / kSectorSize;
    const U32 kernel_clusters = (kernel_elf_size + kSectorSize - 1) / kSectorSize;

    const U32 root_dir = kRootCluster;
    const U32 efi_dir = root_dir + 1;
    const U32 boot_dir = efi_dir + 1;
    const U32 falcon_dir = boot_dir + 1;
    const U32 bootx_first = falcon_dir + 1;
    const U32 kernel_first = bootx_first + bootx_clusters;
    const U32 last_needed = kernel_first + kernel_clusters - 1;
    if (last_needed >= kRootCluster + total_data_clusters) return false;

    const U64 fat_words = fat_sectors * 128;
    auto* fat = static_cast<U32*>(kmalloc(fat_words * sizeof(U32)));
    if (fat == nullptr) return false;
    memset(fat, 0, fat_words * sizeof(U32));
    fat[0] = 0x0FFFFFF8u;
    fat[1] = kEof;
    fat[root_dir] = kEof;
    fat[efi_dir] = kEof;
    fat[boot_dir] = kEof;
    fat[falcon_dir] = kEof;
    chain(fat, bootx_first, bootx_clusters);
    chain(fat, kernel_first, kernel_clusters);

    U8 sector[kSectorSize];
    bool ok = true;

    // Boot sector
    U8 boot[kSectorSize];
    memset(boot, 0, sizeof(boot));
    boot[0] = 0xEB; boot[1] = 0x58; boot[2] = 0x90;
    memcpy(boot + 3, "FALCONOS", 8);
    put16(boot + 11, kSectorSize);
    boot[13] = kSectorsPerCluster;
    put16(boot + 14, kReservedSectors);
    boot[16] = kNumFats;
    put16(boot + 17, 0);   // root entries (FAT32=0)
    put16(boot + 19, 0);   // total sectors 16
    boot[21] = 0xF8;       // media
    put16(boot + 22, 0);   // FAT16 size
    put16(boot + 24, 32);  // sectors per track
    put16(boot + 26, 64);  // heads
    put32(boot + 28, static_cast<U32>(partition_lba & 0xFFFFFFFFULL));  // hidden
    put32(boot + 32, static_cast<U32>(partition_sectors & 0xFFFFFFFFULL));
    put32(boot + 36, static_cast<U32>(fat_sectors));
    put16(boot + 40, 0);   // ext flags
    put16(boot + 42, 0);   // FAT32 version
    put32(boot + 44, kRootCluster);
    put16(boot + 48, kFsInfoSector);
    put16(boot + 50, kBackupBootSector);
    boot[64] = 0x80;       // drive
    boot[66] = 0x29;       // extended boot signature
    put32(boot + 67, 0xF41C0DE);  // volume id
    memcpy(boot + 71, "FALCONOS   ", 11);
    memcpy(boot + 82, "FAT32   ", 8);
    boot[510] = 0x55; boot[511] = 0xAA;

    U8 fsinfo[kSectorSize];
    memset(fsinfo, 0, sizeof(fsinfo));
    put32(fsinfo + 0, 0x41615252);
    put32(fsinfo + 484, 0x61417272);
    put32(fsinfo + 488, 0xFFFFFFFF);  // free count unknown
    put32(fsinfo + 492, 0xFFFFFFFF);  // next free hint
    put32(fsinfo + 508, 0xAA550000);

    // Clear reserved area, then write boot + FSINFO + backups.
    memset(sector, 0, sizeof(sector));
    for (U32 i = 0; i < kReservedSectors && ok; ++i)
        ok = write_abs(device, partition_lba, i, sector);
    if (ok) ok = write_abs(device, partition_lba, 0, boot);
    if (ok) ok = write_abs(device, partition_lba, kFsInfoSector, fsinfo);
    if (ok) ok = write_abs(device, partition_lba, kBackupBootSector, boot);
    if (ok) ok = write_abs(device, partition_lba, kBackupBootSector + 1, fsinfo);

    // FAT tables
    for (U32 copy = 0; copy < kNumFats && ok; ++copy) {
        const U64 fat_lba = kReservedSectors + copy * fat_sectors;
        for (U64 s = 0; s < fat_sectors && ok; ++s) {
            // FAT is little-endian U32 entries; kernel target is LE.
            const U32* words = fat + s * 128;
            // `memcpy` from our U32 table directly.
            // `fat_words` entries are in memory order for little-endian x86_64.
            memcpy(sector, words, kSectorSize);
            ok = write_abs(device, partition_lba, fat_lba + s, sector);
        }
    }

    // Directory clusters
    memset(sector, 0, sizeof(sector));
    U8 name[11];

    // root cluster 2: EFI + FALCON
    name83(name, "EFI", ""); dir_entry(sector + 0, name, 0x10, efi_dir, 0);
    name83(name, "FALCON", ""); dir_entry(sector + 32, name, 0x10, falcon_dir, 0);
    const U64 root_lba = data_start + root_dir - kRootCluster;
    if (ok) ok = write_abs(device, partition_lba, root_lba, sector);

    memset(sector, 0, sizeof(sector));
    dir_entry(sector + 0, dot_name(false), 0x10, efi_dir, 0);
    dir_entry(sector + 32, dot_name(true), 0x10, root_dir, 0);
    name83(name, "BOOT", ""); dir_entry(sector + 64, name, 0x10, boot_dir, 0);
    const U64 efi_lba = data_start + efi_dir - kRootCluster;
    if (ok) ok = write_abs(device, partition_lba, efi_lba, sector);

    memset(sector, 0, sizeof(sector));
    dir_entry(sector + 0, dot_name(false), 0x10, boot_dir, 0);
    dir_entry(sector + 32, dot_name(true), 0x10, efi_dir, 0);
    name83(name, "BOOTX64", "EFI");
    dir_entry(sector + 64, name, 0x20, bootx_first, bootx64_efi_size);
    const U64 boot_lba = data_start + boot_dir - kRootCluster;
    if (ok) ok = write_abs(device, partition_lba, boot_lba, sector);

    memset(sector, 0, sizeof(sector));
    dir_entry(sector + 0, dot_name(false), 0x10, falcon_dir, 0);
    dir_entry(sector + 32, dot_name(true), 0x10, root_dir, 0);
    name83(name, "KERNEL", "ELF");
    dir_entry(sector + 64, name, 0x20, kernel_first, kernel_elf_size);
    const U64 falcon_lba = data_start + falcon_dir - kRootCluster;
    if (ok) ok = write_abs(device, partition_lba, falcon_lba, sector);

    // File payloads.  FAT chains are contiguous; `copy_file_data` advances
    // cluster numbers; we pre-filled FAT for exactly that layout.
    if (ok) ok = copy_file_data(device, partition_lba, data_start, bootx_first,
                                bootx64_efi, bootx64_efi_size);
    if (ok) ok = copy_file_data(device, partition_lba, data_start, kernel_first,
                                kernel_elf, kernel_elf_size);

    kfree(fat);
    return ok;
}
