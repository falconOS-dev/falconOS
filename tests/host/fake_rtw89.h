#pragma once

// Simulated RTL8852B for the host tests.
//
// It models the behaviours the bring-up sequences wait on (ready bits that
// appear, bits that clear themselves, indirect-access commands that
// complete).  It encodes the author's reading of the Linux rtw89 driver, so
// a passing test shows the code follows that reading, not that the real chip
// accepts it.

#include <stdio.h>
#include <string.h>

#include "rtw89_power.h"

namespace fake {

constexpr U32 kRegWords = 0x10000;  // 256 KiB of registers

struct Write {
    U32 addr;
    int width;
};

struct Chip {
    U32 regs[kRegWords];
    Write trace[1024];
    int trace_len;
    U64 time_us;
    U8 xtal[256];

    // behaviour switches
    bool dead_rdy_syspwr;    // RDY_SYSPWR never appears
    bool xtal_stuck;         // XTAL SI command never completes
    int gone_after_reads;    // answers all ones after this many reads (-1 off)
    int reads;
    bool dle_never_ready;    // WDE/PLE INI_STATUS never reports ready
    bool mdio_stuck;         // MDIO command never completes
    bool dma_stuck_busy;     // DMA channels never go idle
    bool bdram_stuck;        // descriptor RAM reset never finishes

    // simulated delays, counted in reads
    int onmac_reads_left;
    int offmac_reads_left;
    int xtal_reads_left;
    int bdram_reads_left;

    // PCIe PHY behind MDIO: [page][register]
    U16 phy[4][32];
    int mdio_reads_left;

    // PCI configuration space
    U8 cfg[4096];
    int cfg_write_count;
    U16 cfg_write_addr[16];
    U8 cfg_write_value[16];
};

inline U32& reg(Chip& f, U32 addr) { return f.regs[addr / 4]; }

inline void reset(Chip& f, U32 mac_state) {
    memset(&f, 0, sizeof(f));
    f.gone_after_reads = -1;
    reg(f, 0x03F0) = mac_state << 8;
    f.cfg[0x82] = 1;        // PCIe gen1 link
    f.cfg[0x719] = 0x08;    // L1 enabled
}

inline bool gone(Chip& f) {
    ++f.reads;
    f.time_us += 1;
    return f.gone_after_reads >= 0 && f.reads > f.gone_after_reads;
}

inline U32 read32(void* ctx, U32 addr) {
    Chip& f = *static_cast<Chip*>(ctx);
    if (gone(f)) return 0xFFFFFFFFu;

    if (addr == 0x0004) {
        if (f.onmac_reads_left > 0 && --f.onmac_reads_left == 0) {
            reg(f, 0x0004) &= ~(1u << 8);          // APFN_ONMAC self-clears
            reg(f, 0x03F0) = kRtw89MacOn << 8;
        }
        if (f.offmac_reads_left > 0 && --f.offmac_reads_left == 0) {
            reg(f, 0x0004) &= ~(1u << 9);          // APFM_OFFMAC self-clears
            reg(f, 0x03F0) = kRtw89MacOff << 8;
        }
    }
    if (addr == 0x0270 && f.xtal_reads_left > 0 && !f.xtal_stuck &&
        --f.xtal_reads_left == 0) {
        reg(f, 0x0270) &= ~(1u << 31);             // CMD_POLL self-clears
    }
    if (addr == 0x1000 && f.bdram_reads_left > 0 && !f.bdram_stuck &&
        --f.bdram_reads_left == 0) {
        reg(f, 0x1000) &= ~(1u << 3);              // RST_BDRAM self-clears
    }
    if (addr == 0x8D00) {                          // WDE_INI_STATUS
        return (!f.dle_never_ready && (reg(f, 0x8400) & (1u << 26))) ? 3u : 0u;
    }
    if (addr == 0x9100) {                          // PLE_INI_STATUS
        return (!f.dle_never_ready && (reg(f, 0x8400) & (1u << 23))) ? 3u : 0u;
    }
    if (addr == 0x101C) {                          // PCIE_DMA_BUSY1
        return f.dma_stuck_busy ? 0x00070F03u : 0u;
    }
    if (addr == 0x10A0 && f.mdio_reads_left > 0 && !f.mdio_stuck &&
        --f.mdio_reads_left == 0) {
        // MDIO command completes: perform the PHY access, clear the flag.
        U32& cfg = reg(f, 0x10A0);
        const U32 phy_addr = cfg & 0x1F;
        const U32 page = (cfg >> 12) & 3;
        if (cfg & (1u << 9)) {                     // read
            U32& data = reg(f, 0x10A4);
            data = (data & 0x0000FFFFu) |
                   (static_cast<U32>(f.phy[page][phy_addr]) << 16);
            cfg &= ~(1u << 9);
        }
        if (cfg & (1u << 8)) {                     // write
            f.phy[page][phy_addr] = static_cast<U16>(reg(f, 0x10A4) & 0xFFFF);
            cfg &= ~(1u << 8);
        }
    }
    return reg(f, addr);
}

inline U8 read8(void* ctx, U32 addr) {
    return static_cast<U8>(read32(ctx, addr & ~3u) >> ((addr & 3) * 8));
}
inline U16 read16(void* ctx, U32 addr) {
    return static_cast<U16>(read32(ctx, addr & ~3u) >> ((addr & 2) * 8));
}

inline void record(Chip& f, U32 addr, int width) {
    if (f.trace_len < 1024) f.trace[f.trace_len++] = {addr, width};
}

inline void note_mdio_command(Chip& f, U32 addr) {
    if (addr / 4 == 0x10A0 / 4 && (reg(f, 0x10A0) & 0x300) != 0) {
        f.mdio_reads_left = 2;
    }
}

inline void write32(void* ctx, U32 addr, U32 value) {
    Chip& f = *static_cast<Chip*>(ctx);
    record(f, addr, 32);
    reg(f, addr) = value;
    if (addr == 0x0004) {
        const bool swlps = (value & (1u << 10)) != 0;
        const bool hpdn = (value & (1u << 15)) != 0;
        if (!swlps && !hpdn && !f.dead_rdy_syspwr) reg(f, 0x0004) |= 1u << 17;
        if (value & (1u << 8)) f.onmac_reads_left = 3;
        if (value & (1u << 9)) f.offmac_reads_left = 2;
    }
    if (addr == 0x0270 && (value & (1u << 31))) {
        const U8 offset = value & 0xFF;
        const U8 data = (value >> 8) & 0xFF;
        const U8 mask = (value >> 16) & 0xFF;
        f.xtal[offset] = static_cast<U8>((f.xtal[offset] & ~mask) | (data & mask));
        f.xtal_reads_left = 2;
    }
    if (addr == 0x1000 && (value & (1u << 3))) f.bdram_reads_left = 2;
    note_mdio_command(f, addr);
}

inline void write16(void* ctx, U32 addr, U16 value) {
    Chip& f = *static_cast<Chip*>(ctx);
    record(f, addr, 16);
    U32& word = reg(f, addr & ~3u);
    const U32 shift = (addr & 2) * 8;
    word = (word & ~(0xFFFFu << shift)) | (static_cast<U32>(value) << shift);
    note_mdio_command(f, addr);
}

inline void write8(void* ctx, U32 addr, U8 value) {
    Chip& f = *static_cast<Chip*>(ctx);
    record(f, addr, 8);
    U32& word = reg(f, addr & ~3u);
    const U32 shift = (addr & 3) * 8;
    word = (word & ~(0xFFu << shift)) | (static_cast<U32>(value) << shift);
}

inline U8 cfg_read8(void* ctx, U16 offset) {
    return static_cast<Chip*>(ctx)->cfg[offset];
}

inline void cfg_write8(void* ctx, U16 offset, U8 value) {
    Chip& f = *static_cast<Chip*>(ctx);
    if (f.cfg_write_count < 16) {
        f.cfg_write_addr[f.cfg_write_count] = offset;
        f.cfg_write_value[f.cfg_write_count] = value;
        ++f.cfg_write_count;
    }
    f.cfg[offset] = value;
}

inline U64 now_us(void* ctx) { return static_cast<Chip*>(ctx)->time_us; }
inline void delay_us(void* ctx, U32 us) { static_cast<Chip*>(ctx)->time_us += us; }

inline Rtw89Io make_io(Chip& f) {
    Rtw89Io io;
    io.ctx = &f;
    io.read8 = read8;
    io.write8 = write8;
    io.read16 = read16;
    io.write16 = write16;
    io.read32 = read32;
    io.write32 = write32;
    io.cfg_read8 = cfg_read8;
    io.cfg_write8 = cfg_write8;
    io.now_us = now_us;
    io.delay_us = delay_us;
    return io;
}

inline bool trace_matches(const Chip& f, const Write* expected, int count,
                          const char* name, int* g_failures) {
    bool same = f.trace_len == count;
    int first_bad = -1;
    for (int i = 0; i < count && i < f.trace_len; ++i) {
        if (f.trace[i].addr != expected[i].addr ||
            f.trace[i].width != expected[i].width) {
            same = false;
            first_bad = i;
            break;
        }
    }
    if (!same) {
        printf("FAIL: %s write order differs (got %d writes, want %d)\n", name,
               f.trace_len, count);
        if (first_bad >= 0) {
            printf("  first difference at #%d: got 0x%04x/%d want 0x%04x/%d\n",
                   first_bad, f.trace[first_bad].addr, f.trace[first_bad].width,
                   expected[first_bad].addr, expected[first_bad].width);
        }
        ++*g_failures;
    }
    return same;
}

}  // namespace fake
