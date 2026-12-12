#include "pci.h"
#include "acpi.h"
#include "io.h"
#include "lib.h"
#include "paging.h"
#include "panic.h"

namespace {
constexpr U32 kMaxDevices = 128;  // real laptops expose 40+ functions

struct Entry {
    PciAddress address;
    U16 vendor;
    U16 device;
};

Entry g_entries[kMaxDevices];
U32 g_count = 0;
U64 g_ecam = 0;
U8 g_bus_start = 0;
U8 g_bus_end = 0;
bool g_ready = false;

U64 config_address(const PciAddress& address, U16 offset) {
    if (!g_ready || address.bus < g_bus_start || address.bus > g_bus_end) {
        return 0;
    }
    const U64 base = g_ecam +
                     (static_cast<U64>(address.bus - g_bus_start) << 20) +
                     (static_cast<U64>(address.device) << 15) +
                     (static_cast<U64>(address.function) << 12) +
                     (offset & 0xFFF);
    return base;
}
}  // namespace

void pci_init() {
    U8 start = 0;
    U8 end = 0;
    if (!acpi_pcie_ecam(&g_ecam, &start, &end)) {
        panic("PCI: ACPI MCFG table not found");
    }
    g_bus_start = start;
    g_bus_end = end;

    const U64 window = static_cast<U64>(end - start + 1) << 20;
    if (g_ecam >= 0x100000000ULL || g_ecam + window > 0x100000000ULL) {
        panic("PCI: ECAM window outside the 4 GiB identity map");
    }
    for (U64 address = g_ecam & ~0x1FFFFFULL; address < g_ecam + window;
         address += 0x200000ULL) {
        paging_mark_uncached(address);
    }
    g_ready = true;

    g_count = 0;
    for (U32 bus = g_bus_start; bus <= g_bus_end; ++bus) {
        for (U32 device = 0; device < 32; ++device) {
            for (U32 function = 0; function < 8; ++function) {
                PciAddress address;
                address.bus = static_cast<U8>(bus);
                address.device = static_cast<U8>(device);
                address.function = static_cast<U8>(function);

                const U32 id = pci_read32(address, 0);
                if (id == 0xFFFFFFFF) {
                    if (function == 0) {
                        break;  // no function 0 means no function at all
                    }
                    continue;
                }
                if (g_count < kMaxDevices) {
                    Entry& entry = g_entries[g_count++];
                    entry.address = address;
                    entry.vendor = static_cast<U16>(id & 0xFFFF);
                    entry.device = static_cast<U16>(id >> 16);
                }
                if (function == 0 &&
                    (pci_read8(address, 0x0E) & 0x80) == 0) {
                    break;  // single-function device
                }
            }
        }
    }

    serial_write("falconOS: M4 pcie OK ecam=");
    serial_write_hex(g_ecam);
    serial_write(" buses=");
    serial_write_dec(g_bus_start);
    serial_write("..");
    serial_write_dec(g_bus_end);
    serial_write(" devices=");
    serial_write_dec(g_count);
    serial_write("\n");
}

U32 pci_device_count() {
    return g_count;
}

bool pci_device_at(U32 index, PciAddress* address, U16* vendor, U16* device) {
    if (index >= g_count) {
        return false;
    }
    if (address != nullptr) *address = g_entries[index].address;
    if (vendor != nullptr) *vendor = g_entries[index].vendor;
    if (device != nullptr) *device = g_entries[index].device;
    return true;
}

bool pci_find(U16 vendor, U16 device, PciAddress* out) {
    for (U32 index = 0; index < g_count; ++index) {
        if (g_entries[index].vendor == vendor && g_entries[index].device == device) {
            if (out != nullptr) {
                *out = g_entries[index].address;
            }
            return true;
        }
    }
    return false;
}

bool pci_find_class(U8 class_code, U8 subclass, U8 prog_if, PciAddress* out) {
    for (U32 index = 0; index < g_count; ++index) {
        const PciAddress& address = g_entries[index].address;
        if (pci_read8(address, 0x0B) == class_code &&
            pci_read8(address, 0x0A) == subclass &&
            pci_read8(address, 0x09) == prog_if) {
            if (out != nullptr) *out = address;
            return true;
        }
    }
    return false;
}

U32 pci_read32(const PciAddress& address, U16 offset) {
    const U64 target = config_address(address, offset);
    if (target == 0) {
        return 0xFFFFFFFF;
    }
    return *reinterpret_cast<volatile U32*>(target);
}

U16 pci_read16(const PciAddress& address, U16 offset) {
    const U32 value = pci_read32(address, static_cast<U16>(offset & ~3));
    return static_cast<U16>(value >> ((offset & 2) * 8));
}

U8 pci_read8(const PciAddress& address, U16 offset) {
    const U32 value = pci_read32(address, static_cast<U16>(offset & ~3));
    return static_cast<U8>(value >> ((offset & 3) * 8));
}

void pci_write16(const PciAddress& address, U16 offset, U16 value) {
    const U64 target = config_address(address, static_cast<U16>(offset & ~3));
    if (target == 0) {
        return;
    }
    auto* pointer = reinterpret_cast<volatile U32*>(target);
    const U32 shift = (offset & 2) * 8;
    U32 current = *pointer;
    current &= ~(0xFFFFu << shift);
    current |= static_cast<U32>(value) << shift;
    *pointer = current;
}

void pci_write8(const PciAddress& address, U16 offset, U8 value) {
    const U64 target = config_address(address, offset);
    if (target == 0) {
        return;
    }
    *reinterpret_cast<volatile U8*>(target) = value;
}

U64 pci_bar_address(const PciAddress& address, U32 index, bool* is_io) {
    const U16 offset = static_cast<U16>(0x10 + index * 4);
    const U32 bar = pci_read32(address, offset);
    if (is_io != nullptr) {
        *is_io = (bar & 1) != 0;
    }
    if ((bar & 1) != 0) {
        return bar & ~0x3ULL;
    }
    if ((bar & 0x6) == 0x4 && index + 1 < 6) {
        const U32 high = pci_read32(address, static_cast<U16>(offset + 4));
        return (static_cast<U64>(high) << 32) | (bar & ~0xFULL);
    }
    return bar & ~0xFULL;
}

void pci_enable_bus_master(const PciAddress& address) {
    const U16 command = pci_read16(address, 0x04);
    pci_write16(address, 0x04, static_cast<U16>(command | 0x0002 | 0x0004));
}

U64 pci_ecam_base() {
    return g_ecam;
}

U8 pci_bus_start() {
    return g_bus_start;
}

U8 pci_bus_end() {
    return g_bus_end;
}
