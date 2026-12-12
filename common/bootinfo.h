#pragma once

// Shared between the UEFI loader and the kernel.  Keep this plain: no
// standard library, no compiler-specific packing that changes layout.

using U8 = unsigned char;
using U16 = unsigned short;
using U32 = unsigned int;
using U64 = unsigned long long;
using S64 = long long;
using UINTN = unsigned long long;

constexpr U64 FALCON_BOOTINFO_MAGIC = 0x46414C434F4E4F53ULL;  // "FALCONOS"
constexpr U64 FALCON_BOOTINFO_VERSION = 3;

// Runtime boot flags.  The loader sets LIVE when the boot volume contains
// \FALCON\LIVE: no milestone network/disk self-tests run, so a live USB can
// boot real hardware without a QEMU test peer or a scratch disk.
constexpr U32 FALCON_BOOT_FLAG_LIVE = 1u << 0;

struct FalconMemoryMap {
    U64 map_physical;       // EFI_MEMORY_DESCRIPTOR array
    U64 map_size;           // bytes
    U64 descriptor_size;    // bytes per descriptor
    U64 descriptor_count;
    U64 map_key;            // key at ExitBootServices
    U32 descriptor_version;
    U32 reserved;
};

struct FalconFramebuffer {
    U64 base;
    U64 size;
    U32 width;
    U32 height;
    U32 stride;             // pixels per scanline
    U32 pixel_format;       // EFI_GRAPHICS_OUTPUT_BLT_PIXEL_FORMAT
    U32 red_mask;           // valid for PixelBitMask
    U32 green_mask;
    U32 blue_mask;
    U32 reserved;
};

struct FalconBootInfo {
    U64 magic;
    U64 version;
    U64 kernel_physical_base;
    FalconMemoryMap memory_map;
    U64 acpi_rsdp;
    FalconFramebuffer framebuffer;
    // Retained source-media payloads for the in-OS installer.  The raw
    // BOOTX64.EFI + KERNEL.ELF bytes read by the loader are preserved in
    // memory; KERNEL.ELF cannot embed a copy of itself recursively.
    U64 kernel_file_physical;
    U64 kernel_file_size;
    U64 bootloader_file_physical;
    U64 bootloader_file_size;
    U32 flags;              // FALCON_BOOT_FLAG_*
    U32 reserved;
    // Optional Wi-Fi firmware file (\FALCON\RTW8852B.FW), read by the loader.
    // Zero when the boot volume has none.
    U64 wifi_fw_physical;
    U64 wifi_fw_size;
};

static_assert(sizeof(FalconMemoryMap) == 48, "memory map layout");
static_assert(sizeof(FalconFramebuffer) == 48, "framebuffer layout");
static_assert(sizeof(FalconBootInfo) == 184, "boot info layout");
