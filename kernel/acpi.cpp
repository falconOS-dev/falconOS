#include "acpi.h"
#include "io.h"
#include "lib.h"
#include "panic.h"

namespace {
constexpr U32 kMaxCpus = 16;
constexpr U32 kMaxOverrides = 16;

U8 g_apic_ids[kMaxCpus];
U32 g_cpu_count = 0;
U64 g_lapic_base = 0;
U64 g_ioapic_base = 0;
U32 g_ioapic_gsi_base = 0;
bool g_has_ioapic = false;

struct Override {
    U8 irq;
    U32 gsi;
    U16 flags;
};

Override g_overrides[kMaxOverrides];
U32 g_override_count = 0;

U64 g_ecam_base = 0;
U8 g_ecam_start = 0;
U8 g_ecam_end = 0;
bool g_has_ecam = false;

U32 load32(const U8* pointer) {
    U32 value;
    memcpy(&value, pointer, sizeof(value));
    return value;
}

U16 load16(const U8* pointer) {
    U16 value;
    memcpy(&value, pointer, sizeof(value));
    return value;
}

U64 load64(const U8* pointer) {
    U64 value;
    memcpy(&value, pointer, sizeof(value));
    return value;
}

const U8* find_table(U64 rsdp, const char* signature) {
    const auto* root = reinterpret_cast<const U8*>(rsdp);
    const U8 revision = root[15];

    U64 table = 0;
    U32 entry_size = 0;
    if (revision >= 2) {
        table = load64(root + 24);
        entry_size = 8;
    }
    if (table == 0) {
        table = load32(root + 16);
        entry_size = 4;
    }
    if (table == 0) {
        return nullptr;
    }

    const auto* table_bytes = reinterpret_cast<const U8*>(table);
    const U32 length = load32(table_bytes + 4);
    if (length < 36) {
        return nullptr;
    }
    const U32 count = (length - 36) / entry_size;
    for (U32 index = 0; index < count; ++index) {
        U64 entry = 0;
        if (entry_size == 8) {
            entry = load64(table_bytes + 36 + index * 8);
        } else {
            entry = load32(table_bytes + 36 + index * 4);
        }
        const auto* candidate = reinterpret_cast<const U8*>(entry);
        if (memcmp(candidate, signature, 4) == 0) {
            return candidate;
        }
    }
    return nullptr;
}

void parse_madt(const U8* madt) {
    const U32 length = load32(madt + 4);
    g_lapic_base = load32(madt + 36);

    U32 offset = 44;
    while (offset + 2 <= length) {
        const U8 type = madt[offset];
        const U8 entry_length = madt[offset + 1];
        if (entry_length < 2 || offset + entry_length > length) {
            break;
        }
        const U8* entry = madt + offset;

        if (type == 0 && entry_length >= 8) {
            const U8 apic_id = entry[3];
            const U32 flags = load32(entry + 4);
            if ((flags & 1) != 0 && g_cpu_count < kMaxCpus) {
                g_apic_ids[g_cpu_count++] = apic_id;
            }
        } else if (type == 1 && entry_length >= 12) {
            if (!g_has_ioapic) {
                g_ioapic_base = load32(entry + 4);
                g_ioapic_gsi_base = load32(entry + 8);
                g_has_ioapic = true;
            }
        } else if (type == 2 && entry_length >= 10) {
            if (g_override_count < kMaxOverrides) {
                Override& override_entry = g_overrides[g_override_count++];
                override_entry.irq = entry[3];
                override_entry.gsi = load32(entry + 4);
                override_entry.flags = load16(entry + 8);
            }
        }

        offset += entry_length;
    }
}
}  // namespace

void acpi_init(U64 rsdp) {
    const U8* madt = find_table(rsdp, "APIC");
    if (madt == nullptr) {
        panic("ACPI: MADT not found");
    }
    parse_madt(madt);
    if (g_cpu_count == 0) {
        panic("ACPI: no enabled CPUs in MADT");
    }

    const U8* mcfg = find_table(rsdp, "MCFG");
    if (mcfg != nullptr) {
        const U32 mcfg_length = load32(mcfg + 4);
        if (mcfg_length >= 60) {
            g_ecam_base = load64(mcfg + 44);
            g_ecam_start = mcfg[54];
            g_ecam_end = mcfg[55];
            g_has_ecam = g_ecam_base != 0;
        }
    }

    serial_write("falconOS: ACPI MADT cpus=");
    serial_write_dec(g_cpu_count);
    serial_write(" lapic=");
    serial_write_hex(g_lapic_base);
    serial_write(" ioapic=");
    serial_write_hex(g_ioapic_base);
    serial_write("\n");
}

U32 acpi_cpu_count() {
    return g_cpu_count;
}

U32 acpi_cpu_apic_id(U32 index) {
    return index < g_cpu_count ? g_apic_ids[index] : 0;
}

U64 acpi_local_apic_address() {
    return g_lapic_base;
}

bool acpi_has_ioapic() {
    return g_has_ioapic;
}

U64 acpi_ioapic_address() {
    return g_ioapic_base;
}

U32 acpi_ioapic_gsi_base() {
    return g_ioapic_gsi_base;
}

U32 acpi_irq_to_gsi(U32 irq) {
    for (U32 index = 0; index < g_override_count; ++index) {
        if (g_overrides[index].irq == irq) {
            return g_overrides[index].gsi;
        }
    }
    return irq;
}

U16 acpi_irq_flags(U32 irq) {
    for (U32 index = 0; index < g_override_count; ++index) {
        if (g_overrides[index].irq == irq) {
            return g_overrides[index].flags;
        }
    }
    return 0;
}

bool acpi_pcie_ecam(U64* base, U8* start_bus, U8* end_bus) {
    if (!g_has_ecam) {
        return false;
    }
    if (base != nullptr) {
        *base = g_ecam_base;
    }
    if (start_bus != nullptr) {
        *start_bus = g_ecam_start;
    }
    if (end_bus != nullptr) {
        *end_bus = g_ecam_end;
    }
    return true;
}
