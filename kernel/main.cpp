#include "bootinfo.h"
#include "acpi.h"
#include "gdt.h"
#include "heap.h"
#include "idt.h"
#include "io.h"
#include "ioapic.h"
#include "lapic.h"
#include "lib.h"
#include "m6_selftest.h"
#include "m7_selftest.h"
#include "m7_installer.h"
#include "m8_selftest.h"
#include "net.h"
#include "paging.h"
#include "panic.h"
#include "pic.h"
#include "pmm.h"
#include "selftest.h"
#include "smp.h"
#include "timer.h"
#include "usermode.h"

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
    acpi_init(boot_info->acpi_rsdp);

    pic_init();
    pit_init(100);
    interrupts_enable();

    selftest_pmm();
    selftest_heap();
    selftest_interrupts();

    // M3b: switch from the 8259/PIT pair to the local APIC and I/O APIC.
    smp_init_bsp();
    paging_mark_uncached(lapic_base());
    if (acpi_has_ioapic()) {
        paging_mark_uncached(acpi_ioapic_address());
        ioapic_init(acpi_ioapic_address(), acpi_ioapic_gsi_base());
    }

    lapic_timer_calibrate();
    lapic_timer_start(100, kLapicTimerVector);
    serial_write("falconOS: M3b lapic OK\n");

    if (acpi_has_ioapic()) {
        pic_mask_all();
        ioapic_route_timer(32, lapic_id());
        const U64 before = timer_ticks();
        timer_wait_ticks(5);
        if (timer_ticks() - before < 5) {
            panic("M3b: timer did not arrive through the I/O APIC");
        }
        // The PIC is masked and IRQ0 now arrives through the I/O APIC, so
        // LINT0 no longer has to carry legacy ExtINT interrupts.
        lapic_disable_legacy();
        serial_write("falconOS: M3b ioapic OK\n");
    }

    smp_boot_aps();
    smp_ipi_test();
    serial_write("falconOS: M3b core OK\n");

    selftest_scheduler();

    serial_write("falconOS: M3 core OK\n");

    net_selftest();

    // M6 USB + storage (QEMU scratch only; never a real disk).
    m6_storage_selftest();
    m6_xhci_selftest();

    // M7 filesystem + VFS + FalconFS + crash safety on marked QEMU scratch.
    m7_selftest();
    m7_installer_set_source(boot_info);

    // M8 TLS 1.3 client + signed package installer over the test network.
    m8_selftest();

    // M5 userland ABI + interactive shell.  M6/M7 are already up so shell
    // commands such as `install` see disks + FS state.
    usermode_run_init();

    for (;;) {
        cpu_halt();
    }
}
