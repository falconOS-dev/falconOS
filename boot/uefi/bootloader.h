#pragma once

#include "uefi.h"

bool falcon_read_file(EFI_BOOT_SERVICES* boot_services, EFI_HANDLE device,
                      const CHAR16* path, void** data, UINTN* size);

// True when `path` exists on the boot volume.  Quiet: a missing optional
// file is not an error.
bool falcon_file_exists(EFI_BOOT_SERVICES* boot_services, EFI_HANDLE device,
                        const CHAR16* path);

// Boot menu (menu.cpp).  Read-only: finds other boot managers and starts
// them through the firmware; never writes to a disk.
UINTN falcon_find_windows(EFI_BOOT_SERVICES* boot_services,
                          EFI_HANDLE* devices, UINTN capacity);
// Returns 0 for falconOS, or 1..windows_count for a Windows entry.
UINTN falcon_boot_menu(EFI_SYSTEM_TABLE* system_table, UINTN windows_count);
// Returns only on failure (a working Windows Boot Manager does not return).
bool falcon_chainload_windows(EFI_SYSTEM_TABLE* system_table,
                              EFI_HANDLE image_handle, EFI_HANDLE device);

bool falcon_load_elf(EFI_BOOT_SERVICES* boot_services, const void* image,
                     UINTN size, UINT64* entry, UINT64* physical_base);

void falcon_print_hex(UINT64 value);
void falcon_print(const char* text);
