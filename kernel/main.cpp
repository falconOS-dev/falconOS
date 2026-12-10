#include "bootinfo.h"
#include "gdt.h"
#include "heap.h"
#include "idt.h"
#include "io.h"
#include "lib.h"
#include "paging.h"
#include "panic.h"
#include "pic.h"
#include "pmm.h"
#include "selftest.h"
#include "timer.h"

namespace {
bool rsdp_valid(U64 address) {
    if (address == 0) {
        return false;
    }
    const auto* bytes = reinterpret_cast<const U8*>(address);
    constexpr char kSignature[8] = {'R', 'S', 'D', ' ', 'P', 'T', 'R', ' '};
    for (int index = 0; index < 8; ++index) {
        if (bytes[index] != static_cast<U8>(kSignature[index])) {
            return false;
        }
    }
    return true;
}

void selftest_framebuffer(const FalconFramebuffer& framebuffer) {
    if (framebuffer.base == 0 || framebuffer.width == 0 ||
        framebuffer.height == 0 || framebuffer.stride < framebuffer.width) {
        panic("framebuffer: invalid geometry");
    }
    if (framebuffer.base >= 0x100000000ULL) {
        panic("framebuffer: outside 4 GiB identity map");
    }

    auto* pixels = reinterpret_cast<volatile U32*>(framebuffer.base);
    const U64 offset =
        static_cast<U64>(framebuffer.height / 2) * framebuffer.stride +
        framebuffer.width / 2;
    constexpr U32 kGreen = 0x0000FF00;
    pixels[offset] = kGreen;
    if (pixels[offset] != kGreen) {
        panic("framebuffer: readback failed");
    }

    serial_write("falconOS: M3 framebuffer OK ");
    serial_write_dec(framebuffer.width);
    serial_write("x");
    serial_write_dec(framebuffer.height);
    serial_write("\n");
}
}  // namespace

extern "C" void kernel_main(FalconBootInfo* boot_info) {
    serial_init();
    serial_write("falconOS: M3 kernel entered\n");

    if (boot_info == nullptr) {
        panic("null boot info");
    }
    if (boot_info->magic != FALCON_BOOTINFO_MAGIC) {
        panic("bad boot info magic");
    }
    if (boot_info->version != FALCON_BOOTINFO_VERSION) {
        panic("unsupported boot info version");
    }
    if (boot_info->memory_map.descriptor_count == 0) {
        panic("empty memory map");
    }
    if (!rsdp_valid(boot_info->acpi_rsdp)) {
        panic("ACPI RSDP missing or invalid");
    }

    serial_write("falconOS: kernel physical base=");
    serial_write_hex(boot_info->kernel_physical_base);
    serial_write("\n");

    paging_init();
    selftest_framebuffer(boot_info->framebuffer);

    gdt_init();
    idt_init();
    pmm_init(*boot_info);
    heap_init();

    pic_init();
    pit_init(100);
    interrupts_enable();

    selftest_pmm();
    selftest_heap();
    selftest_interrupts();
    selftest_scheduler();

    serial_write("falconOS: M3 core OK\n");
    for (;;) {
        cpu_halt();
    }
}
