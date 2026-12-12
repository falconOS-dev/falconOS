#pragma once

#include "uefi.h"

bool falcon_read_file(EFI_BOOT_SERVICES* boot_services, EFI_HANDLE device,
                      const CHAR16* path, void** data, UINTN* size);

// True when `path` exists on the boot volume.  Quiet: a missing optional
// file is not an error.
bool falcon_file_exists(EFI_BOOT_SERVICES* boot_services, EFI_HANDLE device,
                        const CHAR16* path);

bool falcon_load_elf(EFI_BOOT_SERVICES* boot_services, const void* image,
                     UINTN size, UINT64* entry, UINT64* physical_base);

void falcon_print_hex(UINT64 value);
void falcon_print(const char* text);
