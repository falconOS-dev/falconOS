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
#include "pmm.h"
#include "rtw89_fw.h"
#include "rtw89_power.h"
#include "tsc.h"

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

// ---------------------------------------------------------------------------
// Stage 2: power the MAC on and off.
//
// Unlike the inspection above, this writes to the chip, so it only ever acts
// on a device whose PCI ID is a known RTL8852B.  There is no way to aim it at
// another device by address.

namespace {
U8 io_read8(void* ctx, U32 offset) {
    return *reinterpret_cast<volatile U8*>(reinterpret_cast<U64>(ctx) + offset);
}
void io_write8(void* ctx, U32 offset, U8 value) {
    *reinterpret_cast<volatile U8*>(reinterpret_cast<U64>(ctx) + offset) = value;
}
U16 io_read16(void* ctx, U32 offset) {
    return *reinterpret_cast<volatile U16*>(reinterpret_cast<U64>(ctx) + offset);
}
void io_write16(void* ctx, U32 offset, U16 value) {
    *reinterpret_cast<volatile U16*>(reinterpret_cast<U64>(ctx) + offset) = value;
}
U32 io_read32(void* ctx, U32 offset) {
    return *reinterpret_cast<volatile U32*>(reinterpret_cast<U64>(ctx) + offset);
}
void io_write32(void* ctx, U32 offset, U32 value) {
    *reinterpret_cast<volatile U32*>(reinterpret_cast<U64>(ctx) + offset) = value;
}
// PCI configuration space of the device attach_for_power() found.
PciAddress g_cfg_address;

U8 io_cfg_read8(void*, U16 offset) { return pci_read8(g_cfg_address, offset); }
void io_cfg_write8(void*, U16 offset, U8 value) {
    pci_write8(g_cfg_address, offset, value);
}
U64 io_now_us(void*) { return tsc_now_us(); }
void io_delay_us(void*, U32 microseconds) { tsc_delay_us(microseconds); }

const char* power_state_name(U32 state) {
    switch (state) {
        case kRtw89MacOff: return "OFF";
        case kRtw89MacOn: return "ON";
        case kRtw89MacLps: return "LOW-POWER";
        default: return "unknown";
    }
}

// Finds the RTL8852B by ID and maps its registers.  Never takes an address
// from the caller.
bool attach_for_power(TextBuf& out, Rtw89Io* io) {
    PciAddress address;
    bool found = pci_find(kVendorRealtek, kDevice8852BE, &address);
    if (!found) found = pci_find(kVendorRealtek, kDevice8852BE_Alt, &address);
    if (!found) {
        out.line("  not found: no PCI device 10ec:b852 or 10ec:b85b");
        return false;
    }
    out.str("  found at ");
    put_address(out, address);
    out.ch('\n');
    g_cfg_address = address;

    const U8 pm = find_capability(address, 0x01);
    if (pm != 0) {
        const U16 pmcsr = pci_read16(address, static_cast<U16>(pm + 4));
        if ((pmcsr & 3) != 0) {
            out.str("  refusing: PCI power state is D");
            out.dec(pmcsr & 3);
            out.line(", not D0");
            return false;
        }
    }

    bool is_io = false;
    const U64 bar = pci_bar_address(address, kBarMmio, &is_io);
    if (is_io || bar == 0) {
        out.line("  BAR2 is not a usable memory BAR: stopping");
        return false;
    }
    const U16 command = pci_read16(address, 0x04);
    if ((command & kCmdMemorySpace) == 0) {
        pci_write16(address, 0x04, static_cast<U16>(command | kCmdMemorySpace));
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
        return false;
    }
    if (!tsc_ready()) {
        out.line("  refusing: timing source not calibrated");
        return false;
    }

    io->ctx = reinterpret_cast<void*>(mapped);
    io->read8 = io_read8;
    io->write8 = io_write8;
    io->read16 = io_read16;
    io->write16 = io_write16;
    io->read32 = io_read32;
    io->write32 = io_write32;
    io->cfg_read8 = io_cfg_read8;
    io->cfg_write8 = io_cfg_write8;
    io->now_us = io_now_us;
    io->delay_us = io_delay_us;
    return true;
}

void put_power_registers(TextBuf& out, const Rtw89Io& io) {
    out.line("  registers:");
    put_register(out, "SYS_ISO_CTRL/FUNC_EN", 0x0000, io.read32(io.ctx, 0x0000));
    put_register(out, "SYS_PW_CTRL         ", 0x0004, io.read32(io.ctx, 0x0004));
    put_register(out, "PLATFORM_ENABLE     ", 0x0088, io.read32(io.ctx, 0x0088));
    put_register(out, "IC_PWR_STATE        ", 0x03F0, io.read32(io.ctx, 0x03F0));
    put_register(out, "DMAC_FUNC_EN        ", 0x8400, io.read32(io.ctx, 0x8400));
    put_register(out, "CMAC_FUNC_EN        ", 0xC000, io.read32(io.ctx, 0xC000));
}

void put_failure(TextBuf& out, const Rtw89PowerResult& result) {
    out.str("  FAILED: ");
    out.line(result.failed_step);
    out.str("    register ");
    out.hex0x(result.reg, 4);
    out.str(" last read ");
    out.hex0x(result.value, 8);
    out.ch('\n');
}
}  // namespace

void rtw89_power_command(bool on, TextBuf& out) {
    out.str("RTL8852BE power ");
    out.str(on ? "on" : "off");
    out.line(" (stage 2)");

    Rtw89Io io;
    if (!attach_for_power(out, &io)) {
        return;
    }

    const U32 before = rtw89_mac_power_state(io);
    out.str("  MAC power before: ");
    out.line(power_state_name(before));

    if (on) {
        // rtw89 refuses to power on a MAC that is already on, so it powers
        // off first and tries again.
        if (before == kRtw89MacOn) {
            out.line("  MAC already on: powering off first");
            const Rtw89PowerResult off = rtw89_power_off(io);
            if (!off.ok) {
                put_failure(out, off);
                return;
            }
        }
        out.line("  running power-on sequence");
        const Rtw89PowerResult result = rtw89_power_on(io);
        if (!result.ok) {
            put_failure(out, result);
            put_power_registers(out, io);
            out.line("  try 'wifi off' to return the chip to its idle state");
            return;
        }
    } else {
        if (before == kRtw89MacOff) {
            out.line("  already off: nothing to do");
            return;
        }
        out.line("  running power-off sequence");
        const Rtw89PowerResult result = rtw89_power_off(io);
        if (!result.ok) {
            put_failure(out, result);
            put_power_registers(out, io);
            return;
        }
    }

    const U32 after = rtw89_mac_power_state(io);
    out.str("  MAC power after: ");
    out.line(power_state_name(after));
    put_power_registers(out, io);
    if (on) {
        out.line(after == kRtw89MacOn
                     ? "  result: MAC is powered on"
                     : "  result: sequence ran but the MAC did not report ON");
    } else {
        out.line("  result: power-off sequence completed");
    }
}

// ---------------------------------------------------------------------------
// Stage 3a: DMA, packet-memory and flow-control pre-init.  Register work
// only; DMA is left stopped and no descriptor memory is handed to the chip.

void rtw89_dma_command(TextBuf& out) {
    out.line("RTL8852BE DMA pre-init (stage 3a)");

    Rtw89Io io;
    if (!attach_for_power(out, &io)) {
        return;
    }

    const U32 state = rtw89_mac_power_state(io);
    out.str("  MAC power: ");
    out.line(power_state_name(state));
    if (state != kRtw89MacOn) {
        out.line("  run 'wifi on' first");
        return;
    }

    const Rtw89PowerResult result = rtw89_dma_preinit(io);
    if (result.last_step != nullptr) {
        out.str("  last completed: ");
        out.line(result.last_step);
    }
    if (!result.ok) {
        put_failure(out, result);
    }

    out.line("  registers:");
    put_register(out, "HCI_FUNC_EN         ", 0x8380, io.read32(io.ctx, 0x8380));
    put_register(out, "DMAC_FUNC_EN        ", 0x8400, io.read32(io.ctx, 0x8400));
    put_register(out, "DMAC_CLK_EN         ", 0x8404, io.read32(io.ctx, 0x8404));
    put_register(out, "WDE_INI_STATUS      ", 0x8D00, io.read32(io.ctx, 0x8D00));
    put_register(out, "PLE_INI_STATUS      ", 0x9100, io.read32(io.ctx, 0x9100));
    put_register(out, "HCI_FC_CTRL         ", 0x8A00, io.read32(io.ctx, 0x8A00));
    put_register(out, "CH_PAGE_CTRL        ", 0x8A04, io.read32(io.ctx, 0x8A04));
    put_register(out, "PCIE_INIT_CFG1      ", 0x1000, io.read32(io.ctx, 0x1000));
    put_register(out, "PCIE_DMA_STOP1      ", 0x1010, io.read32(io.ctx, 0x1010));
    put_register(out, "PCIE_DMA_BUSY1      ", 0x101C, io.read32(io.ctx, 0x101C));

    out.line(result.ok
                 ? "  result: DMA pre-init complete (DMA stopped, no rings yet)"
                 : "  result: DMA pre-init FAILED, see above");
}

// ---------------------------------------------------------------------------
// Stage 3b: descriptor rings.
//
// This is the first stage that hands memory to the chip: it allocates the
// descriptor rings and receive buffers (below 4 GiB, so they are inside the
// kernel's identity map), enables PCI bus mastering, programs the ring
// addresses, and starts DMA with only the firmware command channel running.
// Nothing is transmitted and the receive rings stay empty until firmware is
// loaded.

namespace {
// rtw89 uses 11498-byte receive buffers; each gets 3 contiguous pages.
constexpr U64 kRxBufferStride = 3 * 4096;
constexpr U32 kRxBuffers = kRtw89RxRingCount * kRtw89BdCount;

struct RingMemory {
    bool ready;
    U64 tx_pool;
    U64 rx_pool;
    U64 rx_buffers;
    Rtw89RingLayout layout;
};
RingMemory g_ring_memory;

bool alloc_ring_memory(TextBuf& out) {
    if (g_ring_memory.ready) {
        return true;
    }
    const U64 tx_pool = pmm_alloc_pages(
        (kRtw89TxRingCount * kRtw89BdRingBytes + 4095) / 4096);
    const U64 rx_pool = pmm_alloc_pages(
        (kRtw89RxRingCount * kRtw89BdRingBytes + 4095) / 4096);
    const U64 rx_buffers = pmm_alloc_pages(
        static_cast<U64>(kRxBuffers) * kRxBufferStride / 4096);
    if (tx_pool == 0 || rx_pool == 0 || rx_buffers == 0) {
        if (tx_pool != 0) {
            pmm_free_pages(tx_pool, (kRtw89TxRingCount * kRtw89BdRingBytes + 4095) / 4096);
        }
        if (rx_pool != 0) {
            pmm_free_pages(rx_pool, (kRtw89RxRingCount * kRtw89BdRingBytes + 4095) / 4096);
        }
        if (rx_buffers != 0) {
            pmm_free_pages(rx_buffers,
                           static_cast<U64>(kRxBuffers) * kRxBufferStride / 4096);
        }
        out.line("  not enough free memory for the DMA rings");
        return false;
    }

    g_ring_memory.tx_pool = tx_pool;
    g_ring_memory.rx_pool = rx_pool;
    g_ring_memory.rx_buffers = rx_buffers;
    for (U32 i = 0; i < kRtw89TxRingCount; ++i) {
        g_ring_memory.layout.tx_bd[i] = tx_pool + i * kRtw89BdRingBytes;
    }
    for (U32 i = 0; i < kRtw89RxRingCount; ++i) {
        g_ring_memory.layout.rx_bd[i] = rx_pool + i * kRtw89BdRingBytes;
    }

    // Every receive descriptor points at its own buffer.  (The pages come
    // from the page allocator zeroed, so the TX rings start empty.)
    for (U32 ring = 0; ring < kRtw89RxRingCount; ++ring) {
        auto* descriptors =
            reinterpret_cast<U8*>(g_ring_memory.layout.rx_bd[ring]);
        for (U32 index = 0; index < kRtw89BdCount; ++index) {
            const U64 buffer = rx_buffers +
                (static_cast<U64>(ring) * kRtw89BdCount + index) * kRxBufferStride;
            rtw89_make_rx_bd(descriptors + index * kRtw89BdSize,
                             static_cast<U16>(kRtw89RxBufSize), buffer);
        }
    }
    g_ring_memory.ready = true;
    return true;
}
}  // namespace

void rtw89_rings_command(TextBuf& out) {
    out.line("RTL8852BE descriptor rings (stage 3b)");

    Rtw89Io io;
    if (!attach_for_power(out, &io)) {
        return;
    }

    const U32 state = rtw89_mac_power_state(io);
    out.str("  MAC power: ");
    out.line(power_state_name(state));
    if (state != kRtw89MacOn) {
        out.line("  run 'wifi on' and 'wifi dma' first");
        return;
    }

    if (!alloc_ring_memory(out)) {
        return;
    }
    out.str("  TX descriptor rings at ");
    out.hex0x(g_ring_memory.tx_pool, 8);
    out.str(", RX rings at ");
    out.hex0x(g_ring_memory.rx_pool, 8);
    out.str(", RX buffers at ");
    out.hex0x(g_ring_memory.rx_buffers, 8);
    out.ch('\n');

    // The chip fetches descriptors by DMA, so it must be a bus master.
    pci_enable_bus_master(g_cfg_address);
    out.str("  PCI command now ");
    out.hex0x(pci_read16(g_cfg_address, 0x04), 4);
    out.ch('\n');

    const Rtw89PowerResult result =
        rtw89_rings_enable(io, g_ring_memory.layout);
    if (result.last_step != nullptr) {
        out.str("  last completed: ");
        out.line(result.last_step);
    }
    if (!result.ok) {
        put_failure(out, result);
    }

    // Read back what the chip holds for each ring.
    out.line("  ring readback (base low / count):");
    bool mismatch = false;
    static const char* const kTxNames[kRtw89TxRingCount] = {
        "ACH0", "ACH1", "ACH2", "ACH3", "CH8 ", "CH9 ", "CH12"};
    for (U32 i = 0; i < kRtw89TxRingCount; ++i) {
        const Rtw89RingRegs& regs = rtw89_tx_ring_regs(i);
        const U32 base = io.read32(io.ctx, regs.desa_l);
        const U16 count = io.read16(io.ctx, regs.num);
        out.str("    TX ");
        out.str(kTxNames[i]);
        out.ch(' ');
        out.hex0x(base, 8);
        out.str(" / ");
        out.dec(count);
        if (result.ok && (base != static_cast<U32>(g_ring_memory.layout.tx_bd[i]) ||
                          count != kRtw89BdCount)) {
            out.str("  MISMATCH");
            mismatch = true;
        }
        out.ch('\n');
    }
    static const char* const kRxNames[kRtw89RxRingCount] = {"RXQ ", "RPQ "};
    for (U32 i = 0; i < kRtw89RxRingCount; ++i) {
        const Rtw89RingRegs& regs = rtw89_rx_ring_regs(i);
        const U32 base = io.read32(io.ctx, regs.desa_l);
        const U16 count = io.read16(io.ctx, regs.num);
        out.str("    RX ");
        out.str(kRxNames[i]);
        out.ch(' ');
        out.hex0x(base, 8);
        out.str(" / ");
        out.dec(count);
        if (result.ok && (base != static_cast<U32>(g_ring_memory.layout.rx_bd[i]) ||
                          count != kRtw89BdCount)) {
            out.str("  MISMATCH");
            mismatch = true;
        }
        out.ch('\n');
    }

    out.line("  registers:");
    put_register(out, "PCIE_INIT_CFG1      ", 0x1000, io.read32(io.ctx, 0x1000));
    put_register(out, "PCIE_DMA_STOP1      ", 0x1010, io.read32(io.ctx, 0x1010));
    put_register(out, "PCIE_DMA_BUSY1      ", 0x101C, io.read32(io.ctx, 0x101C));
    put_register(out, "CH12 TXBD_IDX       ",
                 rtw89_tx_ring_regs(kRtw89TxRingFwCmd).idx,
                 io.read32(io.ctx, rtw89_tx_ring_regs(kRtw89TxRingFwCmd).idx));

    if (!result.ok) {
        out.line("  result: ring setup FAILED, see above");
    } else if (mismatch) {
        out.line("  result: the chip did not keep the ring addresses");
    } else {
        out.line("  result: rings programmed; firmware command channel running");
    }
}

// ---------------------------------------------------------------------------
// Stage 4a: the firmware file.  Read-only: parses the file the bootloader put
// in memory and reports what the download will send.  Nothing is written to
// the chip.

namespace {
const U8* g_fw_data = nullptr;
U32 g_fw_size = 0;

void put_hex_u32(TextBuf& out, U32 value) { out.hex0x(value, 8); }
}  // namespace

void rtw89_set_firmware(U64 physical, U64 size) {
    g_fw_data = nullptr;
    g_fw_size = 0;
    // The kernel only maps the first 4 GiB, and a size that does not fit in
    // 32 bits is not a firmware file.
    if (physical == 0 || size == 0 || size > 0x10000000ULL ||
        physical + size > 0x100000000ULL) {
        return;
    }
    g_fw_data = reinterpret_cast<const U8*>(physical);
    g_fw_size = static_cast<U32>(size);
}

void rtw89_fw_command(TextBuf& out) {
    out.line("RTL8852BE firmware file (stage 4a, read-only)");

    if (g_fw_data == nullptr) {
        out.line("  no firmware file was loaded at boot");
        out.line("  the boot volume needs \\FALCON\\RTW8852B.FW; rebuild the");
        out.line("  live image with the firmware present (tools/fetch_rtw89_fw.py)");
        return;
    }

    out.str("  firmware file: ");
    out.dec(g_fw_size);
    out.str(" bytes, checksum ");
    put_hex_u32(out, rtw89_fw_fnv1a(g_fw_data, g_fw_size));
    out.ch('\n');

    // The chip revision selects which image to use.  Read it from the card
    // when it is there; without a card, parse as the newest revision so the
    // file itself can still be checked.
    U32 cv = 2;
    PciAddress address;
    bool have_card = pci_find(kVendorRealtek, kDevice8852BE, &address);
    if (!have_card) have_card = pci_find(kVendorRealtek, kDevice8852BE_Alt, &address);
    if (have_card) {
        bool is_io = false;
        const U64 bar = pci_bar_address(address, kBarMmio, &is_io);
        if (!is_io && bar != 0 && bar < 0x100000000ULL &&
            (pci_read16(address, 0x04) & kCmdMemorySpace) != 0) {
            paging_mark_uncached(bar);
            const U32 cfg1 = mmio_read32(bar, R_AX_SYS_CFG1);
            if (cfg1 != 0xFFFFFFFFu) {
                cv = (cfg1 >> 12) & 0xF;
                out.str("  chip revision (cv): ");
                out.dec(cv);
                out.line("  (read from the card)");
            } else {
                have_card = false;
            }
        } else {
            have_card = false;
        }
    }
    if (!have_card) {
        out.line("  no readable RTL8852BE: checking the file as revision 2");
    }

    Rtw89FwImage image;
    const char* error = nullptr;
    if (!rtw89_fw_select(g_fw_data, g_fw_size, cv, &image, &error)) {
        out.str("  FAILED: ");
        out.line(error != nullptr ? error : "unknown error");
        return;
    }

    out.str("  container: ");
    if (image.container_images == 0) {
        out.line("none (a single image)");
    } else {
        out.dec(image.container_images);
        out.str(" images, file version ");
        out.dec(image.container_ver[0]); out.ch('.');
        out.dec(image.container_ver[1]); out.ch('.');
        out.dec(image.container_ver[2]); out.ch('.');
        out.dec(image.container_ver[3]); out.ch('\n');
    }
    out.str("  selected image: type ");
    out.dec(image.type);
    out.str(image.type == kRtw89FwTypeNormalCe ? " (CE)" : " (normal)");
    out.str(", revision ");
    out.dec(image.cv);
    out.str(", at ");
    out.hex0x(image.offset, 6);
    out.str(", ");
    out.dec(image.size);
    out.line(" bytes");
    out.str("  firmware ");
    out.dec(image.major); out.ch('.');
    out.dec(image.minor); out.ch('.');
    out.dec(image.sub); out.ch('.');
    out.dec(image.index);
    out.str(" commit ");
    put_hex_u32(out, image.commit);
    out.str(", built ");
    out.dec(image.year); out.ch('-');
    out.dec(image.month / 10); out.dec(image.month % 10); out.ch('-');
    out.dec(image.day / 10); out.dec(image.day % 10); out.ch(' ');
    out.dec(image.hour / 10); out.dec(image.hour % 10); out.ch(':');
    out.dec(image.minute / 10); out.dec(image.minute % 10);
    out.str(", command version ");
    out.dec(image.cmd_ver);
    out.ch('\n');
    out.str("  header ");
    out.dec(image.hdr_len);
    out.str(" bytes (");
    out.dec(image.dynamic_hdr_len);
    out.str(" dynamic), ");
    out.dec(image.section_num);
    out.str(" sections, sent in ");
    out.dec(image.part_size);
    out.line("-byte packets");
    for (U32 i = 0; i < image.section_num; ++i) {
        const Rtw89FwSection& s = image.sections[i];
        out.str("    section ");
        out.dec(i);
        out.str(": type ");
        out.dec(s.type);
        out.str(s.type == kRtw89FwSectionTypeSecurity ? " (security)" : "");
        out.str("  chip address ");
        put_hex_u32(out, s.dladdr);
        out.str("  ");
        out.dec(s.len);
        out.str(" bytes, ");
        out.dec((s.len + image.part_size - 1) / image.part_size);
        out.line(" packets");
    }
    out.str("  total to download: ");
    out.dec(rtw89_fw_download_bytes(image));
    out.line(" bytes");
    out.line("  result: the firmware file is well formed; nothing was sent to the chip");
    out.line("  (secure-boot status is not checked until the download stage)");
}
