#include "ioapic.h"
#include "acpi.h"
#include "panic.h"

namespace {
constexpr U32 kRegId = 0x00;
constexpr U32 kRegVersion = 0x01;
constexpr U32 kRegRedirection = 0x10;

constexpr U32 kMasked = 1u << 16;
constexpr U32 kActiveLow = 1u << 13;
constexpr U32 kLevelTriggered = 1u << 15;

U64 g_base = 0;
U32 g_gsi_base = 0;
bool g_timer_routed = false;

U32 read_register(U32 reg) {
    *reinterpret_cast<volatile U32*>(g_base) = reg;
    return *reinterpret_cast<volatile U32*>(g_base + 0x10);
}

void write_register(U32 reg, U32 value) {
    *reinterpret_cast<volatile U32*>(g_base) = reg;
    *reinterpret_cast<volatile U32*>(g_base + 0x10) = value;
}

U32 max_redirection_entry() {
    return (read_register(kRegVersion) >> 16) & 0xFF;
}

void write_entry(U32 index, U32 low, U32 high) {
    write_register(kRegRedirection + index * 2, low);
    write_register(kRegRedirection + index * 2 + 1, high);
}
}  // namespace

void ioapic_init(U64 base, U32 gsi_base) {
    g_base = base;
    g_gsi_base = gsi_base;
    if (g_base == 0) {
        panic("IOAPIC: no base address");
    }
    (void)read_register(kRegId);
    ioapic_mask_all();
}

void ioapic_mask_all() {
    const U32 maximum = max_redirection_entry();
    for (U32 index = 0; index <= maximum; ++index) {
        write_entry(index, kMasked, 0);
    }
}

void ioapic_route(U32 irq, U32 vector, U32 destination_apic_id) {
    const U32 gsi = acpi_irq_to_gsi(irq);
    if (gsi < g_gsi_base) {
        panic("IOAPIC: GSI below base");
    }
    const U32 index = gsi - g_gsi_base;
    if (index > max_redirection_entry()) {
        panic("IOAPIC: GSI out of range");
    }

    const U16 flags = acpi_irq_flags(irq);
    U32 low = vector | kMasked;
    if ((flags & 0x3) == 0x3) {
        low |= kActiveLow;
    }
    if (((flags >> 2) & 0x3) == 0x3) {
        low |= kLevelTriggered;
    }
    const U32 high = destination_apic_id << 24;

    write_entry(index, low, high);
    write_entry(index, low & ~kMasked, high);
}

void ioapic_route_timer(U32 vector, U32 destination_apic_id) {
    ioapic_route(0, vector, destination_apic_id);
    g_timer_routed = true;
}

bool ioapic_timer_routed() {
    return g_timer_routed;
}
