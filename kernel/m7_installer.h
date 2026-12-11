#pragma once

#include "bootinfo.h"

// Full in-OS scratch-disk installer.  Builds GPT + FAT32 ESP + FalconFS
// root partition on one explicitly marked scratch block device.  Requires
// typed confirmation.  No real-disk path is enabled in this checkpoint.

constexpr char kM7InstallConfirmation[] = "ERASE FALCONOS";
constexpr char kM7ScratchMagic[] = "FALCON-M6-QEMU-SCRATCH-ONLY";

void m7_installer_set_source(const FalconBootInfo* boot_info);
bool m7_installer_source_ready();

void m7_installer_list_disks();
bool m7_installer_install(U32 disk_index, const char* typed_confirmation);
bool m7_installer_install_syscall(U32 disk_index, const char* typed_confirmation);

// Reopen a FalconFS partition produced by m7_installer_install.  `device`
// must be a 512-byte block device.  Partition is selected by FalconFS type
// GUID in GPT.  Returns mounted VFS + persistent FalconFS partition.
bool m7_mount_falconfs_disk(struct BlockDevice* device);
bool m7_mount_falconfs_disk_index(U32 disk_index);

// Kernel API test (QEMU scratch only); uses exact typed confirmation.
void m7_installer_selftest(U32 disk_index);