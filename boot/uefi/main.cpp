#include "bootinfo.h"
#include "bootloader.h"
#include "io.h"
#include "uefi.h"

namespace {
// The map must stay valid after ExitBootServices and while the kernel
// reads it, so it lives in the loader's .bss rather than a pool block.
constexpr UINTN kMaxMemoryDescriptors = 1024;
static EFI_MEMORY_DESCRIPTOR g_memory_map[kMaxMemoryDescriptors];

[[noreturn]] void boot_fail(const char* message) {
    falcon_print("falconOS: BOOT FAIL: ");
    falcon_print(message);
    falcon_print("\n");
    for (;;) {
        cpu_halt();
    }
}

void print_value(const char* label, UINT64 value) {
    falcon_print(label);
    falcon_print_hex(value);
    falcon_print("\n");
}

UINT64 find_acpi_rsdp(EFI_SYSTEM_TABLE* system_table) {
    if (system_table == nullptr || system_table->ConfigurationTable == nullptr) {
        return 0;
    }

    for (UINTN index = 0; index < system_table->NumberOfTableEntries; ++index) {
        const EFI_CONFIGURATION_TABLE& table =
            system_table->ConfigurationTable[index];
        if (guid_equal(table.VendorGuid, EFI_ACPI_20_TABLE_GUID)) {
            return reinterpret_cast<UINT64>(table.VendorTable);
        }
    }
    for (UINTN index = 0; index < system_table->NumberOfTableEntries; ++index) {
        const EFI_CONFIGURATION_TABLE& table =
            system_table->ConfigurationTable[index];
        if (guid_equal(table.VendorGuid, EFI_ACPI_TABLE_GUID)) {
            return reinterpret_cast<UINT64>(table.VendorTable);
        }
    }
    return 0;
}

void fill_framebuffer(EFI_BOOT_SERVICES* boot_services,
                      FalconBootInfo* boot_info) {
    EFI_GRAPHICS_OUTPUT_PROTOCOL* gop = nullptr;
    const EFI_STATUS status = boot_services->LocateProtocol(
        const_cast<EFI_GUID*>(&EFI_GRAPHICS_OUTPUT_PROTOCOL_GUID), nullptr,
        reinterpret_cast<void**>(&gop));
    if (efi_error(status) || gop == nullptr || gop->Mode == nullptr ||
        gop->Mode->Info == nullptr) {
        falcon_print("falconOS: no GOP framebuffer\n");
        return;
    }

    const EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE* mode = gop->Mode;
    boot_info->framebuffer.base = mode->FrameBufferBase;
    boot_info->framebuffer.size = mode->FrameBufferSize;
    boot_info->framebuffer.width = mode->Info->HorizontalResolution;
    boot_info->framebuffer.height = mode->Info->VerticalResolution;
    boot_info->framebuffer.stride = mode->Info->PixelsPerScanLine;
    boot_info->framebuffer.pixel_format = mode->Info->PixelFormat;
    boot_info->framebuffer.red_mask = mode->Info->PixelInformation[0];
    boot_info->framebuffer.green_mask = mode->Info->PixelInformation[1];
    boot_info->framebuffer.blue_mask = mode->Info->PixelInformation[2];
}

bool exit_boot_services(EFI_HANDLE image_handle,
                        EFI_BOOT_SERVICES* boot_services,
                        FalconBootInfo* boot_info) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        UINTN map_size = sizeof(g_memory_map);
        UINTN map_key = 0;
        UINTN descriptor_size = 0;
        UINT32 descriptor_version = 0;

        EFI_STATUS status = boot_services->GetMemoryMap(
            &map_size, g_memory_map, &map_key, &descriptor_size,
            &descriptor_version);
        if (status == EFI_BUFFER_TOO_SMALL) {
            falcon_print("falconOS: memory map exceeds static buffer\n");
            return false;
        }
        if (efi_error(status)) {
            falcon_print("falconOS: GetMemoryMap failed\n");
            return false;
        }
        if (descriptor_size < sizeof(EFI_MEMORY_DESCRIPTOR)) {
            falcon_print("falconOS: unexpected memory descriptor size\n");
            return false;
        }

        boot_info->memory_map.map_physical =
            reinterpret_cast<UINT64>(g_memory_map);
        boot_info->memory_map.map_size = map_size;
        boot_info->memory_map.descriptor_size = descriptor_size;
        boot_info->memory_map.descriptor_count =
            descriptor_size == 0 ? 0 : map_size / descriptor_size;
        boot_info->memory_map.map_key = map_key;
        boot_info->memory_map.descriptor_version = descriptor_version;

        status = boot_services->ExitBootServices(image_handle, map_key);
        if (!efi_error(status)) {
            return true;
        }
        falcon_print("falconOS: ExitBootServices retry\n");
    }

    return false;
}
}  // namespace

extern "C" EFI_STATUS EFIAPI efi_main(EFI_HANDLE image_handle,
                                      EFI_SYSTEM_TABLE* system_table) {
    serial_init();
    falcon_print("falconOS: bootloader alive\n");

    if (system_table == nullptr || system_table->Hdr.Signature !=
                                       EFI_SYSTEM_TABLE_SIGNATURE) {
        boot_fail("bad UEFI system table");
    }
    EFI_BOOT_SERVICES* boot_services = system_table->BootServices;
    if (boot_services == nullptr) {
        boot_fail("no boot services");
    }

    EFI_LOADED_IMAGE_PROTOCOL* loaded_image = nullptr;
    EFI_STATUS status = boot_services->HandleProtocol(
        image_handle,
        const_cast<EFI_GUID*>(&EFI_LOADED_IMAGE_PROTOCOL_GUID),
        reinterpret_cast<void**>(&loaded_image));
    if (efi_error(status) || loaded_image == nullptr ||
        loaded_image->DeviceHandle == nullptr) {
        boot_fail("no loaded image device handle");
    }

    // Offer a menu only when another OS is present, so a plain falconOS
    // boot (and every automated test) goes straight to the kernel.
    EFI_HANDLE windows_devices[8];
    const UINTN windows_count =
        falcon_find_windows(boot_services, windows_devices, 8);
    while (windows_count != 0) {
        const UINTN choice = falcon_boot_menu(system_table, windows_count);
        if (choice == 0) {
            break;
        }
        falcon_chainload_windows(system_table, image_handle,
                                 windows_devices[choice - 1]);
        // Only reached if Windows failed to start; show the menu again.
    }

    void* kernel_image = nullptr;
    UINTN kernel_size = 0;
    if (!falcon_read_file(boot_services, loaded_image->DeviceHandle,
                          u"\\FALCON\\KERNEL.ELF", &kernel_image,
                          &kernel_size)) {
        boot_fail("cannot read /FALCON/KERNEL.ELF");
    }
    print_value("falconOS: kernel file size=", kernel_size);

    UINT64 kernel_entry = 0;
    UINT64 kernel_base = 0;
    if (!falcon_load_elf(boot_services, kernel_image, kernel_size,
                         &kernel_entry, &kernel_base)) {
        boot_fail("ELF load failed");
    }
    // Keep the original KERNEL.ELF bytes for the in-OS installer.  The raw
    // source cannot be recovered later from loaded PT_LOAD segments.

    // Source BOOTX64.EFI for installer; best effort (boot doesn't require
    // it).  Booted CD/USB both expose \EFI\BOOT\BOOTX64.EFI.
    void* bootloader_image = nullptr;
    UINTN bootloader_size = 0;
    bool bootloader_source_ok = falcon_read_file(
        boot_services, loaded_image->DeviceHandle,
        u"\\EFI\\BOOT\\BOOTX64.EFI", &bootloader_image, &bootloader_size);
    if (!bootloader_source_ok) {
        bootloader_image = nullptr;
        bootloader_size = 0;
    }

    const UINT64 acpi_rsdp = find_acpi_rsdp(system_table);
    if (acpi_rsdp == 0) {
        falcon_print("falconOS: warning: no ACPI RSDP found\n");
    }

    FalconBootInfo* boot_info = nullptr;
    status = boot_services->AllocatePool(
        EfiLoaderData, sizeof(FalconBootInfo),
        reinterpret_cast<void**>(&boot_info));
    if (efi_error(status) || boot_info == nullptr) {
        boot_fail("boot info allocation failed");
    }
    *boot_info = FalconBootInfo{};
    boot_info->magic = FALCON_BOOTINFO_MAGIC;
    boot_info->version = FALCON_BOOTINFO_VERSION;
    boot_info->kernel_physical_base = kernel_base;
    boot_info->acpi_rsdp = acpi_rsdp;
    boot_info->kernel_file_physical = reinterpret_cast<UINT64>(kernel_image);
    boot_info->kernel_file_size = kernel_size;
    boot_info->bootloader_file_physical =
        reinterpret_cast<UINT64>(bootloader_image);
    boot_info->bootloader_file_size = bootloader_size;
    if (falcon_file_exists(boot_services, loaded_image->DeviceHandle,
                           u"\\FALCON\\LIVE")) {
        boot_info->flags |= FALCON_BOOT_FLAG_LIVE;
        falcon_print("falconOS: live boot flag set\n");
    }
    // Optional Wi-Fi firmware.  Missing is normal; it is only needed on
    // machines with the Realtek RTL8852B card.
    if (falcon_file_exists(boot_services, loaded_image->DeviceHandle,
                           u"\\FALCON\\RTW8852B.FW")) {
        void* wifi_fw = nullptr;
        UINTN wifi_fw_size = 0;
        if (falcon_read_file(boot_services, loaded_image->DeviceHandle,
                             u"\\FALCON\\RTW8852B.FW", &wifi_fw,
                             &wifi_fw_size)) {
            boot_info->wifi_fw_physical = reinterpret_cast<UINT64>(wifi_fw);
            boot_info->wifi_fw_size = wifi_fw_size;
            print_value("falconOS: wifi firmware size=", wifi_fw_size);
        }
    }
    fill_framebuffer(boot_services, boot_info);

    print_value("falconOS: kernel entry=", kernel_entry);
    print_value("falconOS: kernel base=", kernel_base);
    print_value("falconOS: acpi rsdp=", acpi_rsdp);
    print_value("falconOS: framebuffer=",
                static_cast<UINT64>(boot_info->framebuffer.width) << 32 |
                    boot_info->framebuffer.height);
    print_value("falconOS: framebuffer base=", boot_info->framebuffer.base);

    if (!exit_boot_services(image_handle, boot_services, boot_info)) {
        boot_fail("ExitBootServices failed");
    }

    falcon_print("falconOS: boot services exited, entering kernel\n");

    using KernelEntry =
        void (__attribute__((sysv_abi)) *)(FalconBootInfo*);
    auto entry = reinterpret_cast<KernelEntry>(kernel_entry);
    entry(boot_info);

    boot_fail("kernel returned");
}
