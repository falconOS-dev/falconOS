// Realtek RTL8852B (Wi-Fi 6) PCIe adapter, stage 1: detect and inspect.
//
// This stage only reads.  It enables PCI memory decoding if firmware left it
// off, maps BAR2, and reads a few identification/status registers.  It does
// not power the chip on, load firmware, start DMA, or transmit.
//
// The register offsets, the BAR number (2), and the PCI device IDs
// (10ec:b852, 10ec:b85b) are taken from the Linux rtw89 driver
// (drivers/net/wireless/realtek/rtw89/{reg.h,pci.c,rtw8852be.c}),
// Copyright (c) Realtek Corporation, used under the BSD-3-Clause option of
// its "GPL-2.0 OR BSD-3-Clause" license.  See third_party/rtw89/NOTICE.md.

#include "rtw89.h"
#include "paging.h"
#include "pci.h"

namespace {
constexpr U16 kVendorRealtek = 0x10EC;
constexpr U16 kDevice8852BE = 0xB852;
constexpr U16 kDevice8852BE_Alt = 0xB85B;

constexpr U32 kBarMmio = 2;                 // rtw89: bar_id = 2
constexpr U64 kBarMapLength = 0x100000;     // 1 MiB register window

// rtw89 reg.h (AX generation)
// SYS_ISO_CTRL is the low 16 bits at 0x0000 and SYS_FUNC_EN the high 16 bits
// (offset 0x0002); both are shown as the one dword at 0x0000.
constexpr U32 R_AX_SYS_ISO_CTRL = 0x0000;
constexpr U32 R_AX_SYS_PW_CTRL = 0x0004;
constexpr U32 R_AX_SYS_CLK_CTRL = 0x0008;
constexpr U32 R_AX_SYS_CFG1 = 0x00F0;       // chip version in bits 15:12
constexpr U32 R_AX_SYS_STATUS1 = 0x00F4;    // HCI select in bits 5:3
constexpr U32 R_AX_WCPU_FW_CTRL = 0x01E0;

constexpr U16 kCmdMemorySpace = 0x0002;

U32 mmio_read32(U64 base, U32 offset) {
    return *reinterpret_cast<volatile U32*>(base + offset);
}

U8 find_capability(const PciAddress& address, U8 wanted) {
    if ((pci_read16(address, 0x06) & 0x0010) == 0) {
        return 0;
    }
    U8 pointer = pci_read8(address, 0x34) & 0xFC;
    for (U32 hops = 0; pointer != 0 && hops < 48; ++hops) {
        if (pci_read8(address, pointer) == wanted) {
            return pointer;
        }
        pointer = pci_read8(address, static_cast<U16>(pointer + 1)) & 0xFC;
    }
    return 0;
}

void put_address(TextBuf& out, const PciAddress& address) {
    out.hex(address.bus, 2);
    out.ch(':');
    out.hex(address.device, 2);
    out.ch('.');
    out.dec(address.function);
}

void put_register(TextBuf& out, const char* name, U32 offset, U32 value) {
    out.str("  ");
    out.str(name);
    out.str(" [");
    out.hex0x(offset, 4);
    out.str("] = ");
    out.hex0x(value, 8);
    out.ch('\n');
}

const char* link_speed(U32 code) {
    switch (code) {
        case 1: return "2.5 GT/s";
        case 2: return "5 GT/s";
        case 3: return "8 GT/s";
        case 4: return "16 GT/s";
        default: return "unknown";
    }
}
}  // namespace

bool rtw89_is_supported_id(U16 vendor, U16 device) {
    return vendor == kVendorRealtek &&
           (device == kDevice8852BE || device == kDevice8852BE_Alt);
}

void rtw89_report(TextBuf& out, const PciAddress* manual) {
    out.line("RTL8852BE Wi-Fi: stage 1 (read-only inspection)");

    PciAddress address;
    bool found = false;
    if (manual != nullptr) {
        // The caller named the device.  Its ID is not checked, so this also
        // works if the card reports an ID this driver does not know yet.
        address = *manual;
        found = pci_read32(address, 0x00) != 0xFFFFFFFF;
        if (!found) {
            out.line("  no PCI device at that address");
            return;
        }
        out.line("  using the device you named (ID not checked)");
    } else {
        found = pci_find(kVendorRealtek, kDevice8852BE, &address);
        if (!found) found = pci_find(kVendorRealtek, kDevice8852BE_Alt, &address);
        if (!found) {
            out.line("  not found: no PCI device 10ec:b852 or 10ec:b85b");
            out.line("  network/wireless devices the machine does report:");
            U32 listed = 0;
            for (U32 index = 0;; ++index) {
                PciAddress candidate;
                U16 vendor = 0;
                U16 device = 0;
                if (!pci_device_at(index, &candidate, &vendor, &device)) break;
                const U8 class_code = pci_read8(candidate, 0x0B);
                if (class_code != 0x02 && class_code != 0x0D) continue;
                out.str("    ");
                put_address(out, candidate);
                out.ch(' ');
                out.hex(vendor, 4);
                out.ch(':');
                out.hex(device, 4);
                out.ch(' ');
                out.hex(pci_read16(candidate, 0x0A), 4);
                out.ch('\n');
                ++listed;
            }
            if (listed == 0) {
                out.line("    (none: the card is not visible on the PCI bus)");
            }
            return;
        }
    }

    const U32 id = pci_read32(address, 0x00);
    const U32 class_rev = pci_read32(address, 0x08);
    const U32 subsystem = pci_read32(address, 0x2C);
    out.str("  found at ");
    put_address(out, address);
    out.str("  id ");
    out.hex(id & 0xFFFF, 4);
    out.ch(':');
    out.hex(id >> 16, 4);
    out.str("  subsystem ");
    out.hex(subsystem & 0xFFFF, 4);
    out.ch(':');
    out.hex(subsystem >> 16, 4);
    out.str("  class ");
    out.hex(class_rev >> 16, 4);
    out.str("  rev ");
    out.hex(class_rev & 0xFF, 2);
    out.ch('\n');

    U16 command = pci_read16(address, 0x04);
    out.str("  command ");
    out.hex0x(command, 4);
    out.str("  status ");
    out.hex0x(pci_read16(address, 0x06), 4);
    out.ch('\n');

    const U8 pm = find_capability(address, 0x01);
    if (pm != 0) {
        const U16 pmcsr = pci_read16(address, static_cast<U16>(pm + 4));
        out.str("  power state: D");
        out.dec(pmcsr & 3);
        out.ch('\n');
    } else {
        out.line("  power state: no PM capability");
    }

    const U8 express = find_capability(address, 0x10);
    if (express != 0) {
        const U16 link_cap = pci_read16(address, static_cast<U16>(express + 0x0C));
        const U16 link_sta = pci_read16(address, static_cast<U16>(express + 0x12));
        out.str("  PCIe link: ");
        out.str(link_speed(link_sta & 0xF));
        out.str(" x");
        out.dec((link_sta >> 4) & 0x3F);
        out.str(" (max ");
        out.str(link_speed(link_cap & 0xF));
        out.str(" x");
        out.dec((link_cap >> 4) & 0x3F);
        out.line(")");
    }

    out.str("  MSI: ");
    out.str(find_capability(address, 0x05) != 0 ? "yes" : "no");
    out.str("  MSI-X: ");
    out.line(find_capability(address, 0x11) != 0 ? "yes" : "no");

    for (U32 bar = 0; bar < 6; ++bar) {
        bool is_io = false;
        const U64 value = pci_bar_address(address, bar, &is_io);
        if (value == 0) continue;
        out.str("  BAR");
        out.dec(bar);
        out.str(is_io ? " io " : " mem ");
        out.hex0x(value, 12);
        out.ch('\n');
    }

    bool is_io = false;
    const U64 bar = pci_bar_address(address, kBarMmio, &is_io);
    if (is_io || bar == 0) {
        out.line("  BAR2 is not a usable memory BAR: stopping");
        return;
    }

    if ((command & kCmdMemorySpace) == 0) {
        pci_write16(address, 0x04, static_cast<U16>(command | kCmdMemorySpace));
        out.line("  enabled PCI memory decoding (firmware had it off)");
    }

    U64 mapped = 0;
    if (bar < 0x100000000ULL) {
        paging_mark_uncached(bar);
        mapped = bar;
    } else {
        mapped = paging_map_mmio(bar, kBarMapLength);
    }
    if (mapped == 0) {
        out.line("  could not map BAR2: stopping");
        return;
    }

    const U32 iso_func = mmio_read32(mapped, R_AX_SYS_ISO_CTRL);
    const U32 pw_ctrl = mmio_read32(mapped, R_AX_SYS_PW_CTRL);
    const U32 clk_ctrl = mmio_read32(mapped, R_AX_SYS_CLK_CTRL);
    const U32 cfg1 = mmio_read32(mapped, R_AX_SYS_CFG1);
    const U32 status1 = mmio_read32(mapped, R_AX_SYS_STATUS1);
    const U32 fw_ctrl = mmio_read32(mapped, R_AX_WCPU_FW_CTRL);

    out.line("  registers (read-only):");
    put_register(out, "SYS_ISO_CTRL/FUNC_EN", R_AX_SYS_ISO_CTRL, iso_func);
    put_register(out, "SYS_PW_CTRL         ", R_AX_SYS_PW_CTRL, pw_ctrl);
    put_register(out, "SYS_CLK_CTRL        ", R_AX_SYS_CLK_CTRL, clk_ctrl);
    put_register(out, "SYS_CFG1            ", R_AX_SYS_CFG1, cfg1);
    put_register(out, "SYS_STATUS1         ", R_AX_SYS_STATUS1, status1);
    put_register(out, "WCPU_FW_CTRL        ", R_AX_WCPU_FW_CTRL, fw_ctrl);

    if (cfg1 == 0xFFFFFFFF && status1 == 0xFFFFFFFF) {
        out.line("  result: registers read as all ones; the chip is not");
        out.line("  responding (powered down or wrong BAR). Next stage must");
        out.line("  bring it out of power-down before anything else.");
        return;
    }
    out.str("  chip version field: ");
    out.dec((cfg1 >> 12) & 0xF);
    out.str("  HCI select field: ");
    out.dec((status1 >> 3) & 0x7);
    out.ch('\n');
    out.line("  result: chip responds to register reads");
}
