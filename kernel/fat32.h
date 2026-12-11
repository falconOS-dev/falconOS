#pragma once

#include "bootinfo.h"

// FAT32 (ESP) formatting + population for M7 in-OS installer.  Volumes are
// 512-byte sectors; one sector per cluster; two FATs; root cluster 2.  The
// tested populate targets EFI/BOOT/BOOTX64.EFI + FALCON/KERNEL.ELF.

bool fat32_format_esp(struct BlockDevice* device, U64 partition_lba,
                      U64 partition_sectors, const void* bootx64_efi,
                      U32 bootx64_efi_size, const void* kernel_elf,
                      U32 kernel_elf_size);