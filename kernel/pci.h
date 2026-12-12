#pragma once

#include "bootinfo.h"

struct PciAddress {
    U8 bus;
    U8 device;
    U8 function;
};

// Parses ACPI MCFG, maps the ECAM window uncached, and enumerates every
// function on every bus in the first MCFG allocation.
void pci_init();
U32 pci_device_count();

// Enumeration order is bus/device/function.  Returns false past the end.
bool pci_device_at(U32 index, PciAddress* address, U16* vendor, U16* device);

bool pci_find(U16 vendor, U16 device, PciAddress* out);
bool pci_find_class(U8 class_code, U8 subclass, U8 prog_if, PciAddress* out);

U32 pci_read32(const PciAddress& address, U16 offset);
U16 pci_read16(const PciAddress& address, U16 offset);
U8 pci_read8(const PciAddress& address, U16 offset);
void pci_write16(const PciAddress& address, U16 offset, U16 value);
void pci_write8(const PciAddress& address, U16 offset, U8 value);

U64 pci_bar_address(const PciAddress& address, U32 index, bool* is_io);
void pci_enable_bus_master(const PciAddress& address);

U64 pci_ecam_base();
U8 pci_bus_start();
U8 pci_bus_end();
