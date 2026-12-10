#include "bootinfo.h"
#include "io.h"

namespace {
constexpr U32 kEfiConventionalMemory = 7;
constexpr U32 kEfiACPIReclaimMemory = 9;
constexpr U64 kPageSize = 0x1000;

struct EfiMemoryDescriptor {
    U32 type;
    U32 pad;
    U64 physical_start;
    U64 virtual_start;
    U64 number_of_pages;
    U64 attribute;
};

[[noreturn]] void panic(const char* message) {
    serial_write("falconOS: KERNEL PANIC: ");
    serial_write(message);
    serial_write("\n");
    for (;;) {
        cpu_halt();
    }
}

bool rsdp_valid(U64 address) {
    if (address == 0) {
        return false;
    }
    const auto* bytes = reinterpret_cast<const U8*>(address);
    constexpr char kSignature[8] = {'R', 'S', 'D', ' ', 'P', 'T', 'R', ' '};
    for (int i = 0; i < 8; ++i) {
        if (bytes[i] != static_cast<U8>(kSignature[i])) {
            return false;
        }
    }
    return true;
}

void report_memory_map(const FalconBootInfo& info, U64* usable_pages,
                       U64* acpi_pages) {
    const U64 descriptor_size = info.memory_map.descriptor_size;
    const U64 count = info.memory_map.descriptor_count;
    if (descriptor_size < sizeof(EfiMemoryDescriptor) ||
        info.memory_map.map_physical == 0 || count == 0) {
        panic("invalid UEFI memory map");
    }

    U64 usable = 0;
    U64 reclaim = 0;
    U64 total = 0;
    for (U64 index = 0; index < count; ++index) {
        const auto* descriptor = reinterpret_cast<const EfiMemoryDescriptor*>(
            info.memory_map.map_physical + index * descriptor_size);
        total += descriptor->number_of_pages;
        if (descriptor->type == kEfiConventionalMemory) {
            usable += descriptor->number_of_pages;
        } else if (descriptor->type == kEfiACPIReclaimMemory) {
            reclaim += descriptor->number_of_pages;
        }
    }

    if (usable == 0) {
        panic("no conventional memory in map");
    }

    serial_write("falconOS: memory map entries=");
    serial_write_dec(count);
    serial_write(" total_mib=");
    serial_write_dec((total * kPageSize) / (1024 * 1024));
    serial_write(" usable_mib=");
    serial_write_dec((usable * kPageSize) / (1024 * 1024));
    serial_write(" acpi_mib=");
    serial_write_dec((reclaim * kPageSize) / (1024 * 1024));
    serial_write("\n");

    *usable_pages = usable;
    *acpi_pages = reclaim;
}
}  // namespace

extern "C" void kernel_main(FalconBootInfo* boot_info) {
    serial_init();
    serial_write("falconOS: M2 kernel entered\n");

    if (boot_info == nullptr) {
        panic("null boot info");
    }
    if (boot_info->magic != FALCON_BOOTINFO_MAGIC) {
        panic("bad boot info magic");
    }
    if (boot_info->version != FALCON_BOOTINFO_VERSION) {
        panic("unsupported boot info version");
    }

    serial_write("falconOS: kernel physical base=");
    serial_write_hex(boot_info->kernel_physical_base);
    serial_write("\n");

    U64 usable_pages = 0;
    U64 acpi_pages = 0;
    report_memory_map(*boot_info, &usable_pages, &acpi_pages);

    if (!rsdp_valid(boot_info->acpi_rsdp)) {
        panic("ACPI RSDP missing or invalid");
    }
    serial_write("falconOS: ACPI RSDP=");
    serial_write_hex(boot_info->acpi_rsdp);
    serial_write(" revision=");
    serial_write_dec(reinterpret_cast<const U8*>(boot_info->acpi_rsdp)[15]);
    serial_write("\n");

    const FalconFramebuffer& framebuffer = boot_info->framebuffer;
    if (framebuffer.base == 0 || framebuffer.width == 0 ||
        framebuffer.height == 0 || framebuffer.stride < framebuffer.width) {
        panic("no usable framebuffer");
    }
    serial_write("falconOS: framebuffer ");
    serial_write_dec(framebuffer.width);
    serial_write("x");
    serial_write_dec(framebuffer.height);
    serial_write(" stride=");
    serial_write_dec(framebuffer.stride);
    serial_write(" format=");
    serial_write_dec(framebuffer.pixel_format);
    serial_write(" base=");
    serial_write_hex(framebuffer.base);
    serial_write("\n");

    serial_write("falconOS: M2 boot info OK\n");
    for (;;) {
        cpu_halt();
    }
}
