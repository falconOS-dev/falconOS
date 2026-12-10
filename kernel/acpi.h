#pragma once

#include "bootinfo.h"

void acpi_init(U64 rsdp);
U32 acpi_cpu_count();
U32 acpi_cpu_apic_id(U32 index);
U64 acpi_local_apic_address();
bool acpi_has_ioapic();
U64 acpi_ioapic_address();
U32 acpi_ioapic_gsi_base();
U32 acpi_irq_to_gsi(U32 irq);
U16 acpi_irq_flags(U32 irq);
bool acpi_pcie_ecam(U64* base, U8* start_bus, U8* end_bus);
