#pragma once

#include "bootinfo.h"

// RTL8852B MAC bring-up sequencing (M9 stages 2 and 3a).
//
// The sequences are written against a small register-access interface so the
// same code runs on the real chip (kernel/rtw89.cpp) and against a simulated
// chip in the host tests (tests/host/).  They follow the Linux rtw89 driver
// (BSD-3-Clause option; see third_party/rtw89/NOTICE.md).

struct Rtw89Io {
    void* ctx;
    U8 (*read8)(void* ctx, U32 offset);
    void (*write8)(void* ctx, U32 offset, U8 value);
    U16 (*read16)(void* ctx, U32 offset);
    void (*write16)(void* ctx, U32 offset, U16 value);
    U32 (*read32)(void* ctx, U32 offset);
    void (*write32)(void* ctx, U32 offset, U32 value);
    // PCI configuration space of this device (byte access).
    U8 (*cfg_read8)(void* ctx, U16 offset);
    void (*cfg_write8)(void* ctx, U16 offset, U8 value);
    U64 (*now_us)(void* ctx);
    void (*delay_us)(void* ctx, U32 microseconds);
};

constexpr U32 kRtw89MacOff = 0;
constexpr U32 kRtw89MacOn = 1;
constexpr U32 kRtw89MacLps = 2;

struct Rtw89PowerResult {
    bool ok;
    const char* failed_step;  // static string, null when ok
    U32 reg;                  // register involved in the failure
    U32 value;                // last value read from it
    const char* last_step;    // last phase that completed, for reporting
};

// IC_PWR_STATE.WLMAC: 0 off, 1 on, 2 low-power.
U32 rtw89_mac_power_state(const Rtw89Io& io);

Rtw89PowerResult rtw89_power_on(const Rtw89Io& io);
Rtw89PowerResult rtw89_power_off(const Rtw89Io& io);

// Stage 3a: everything rtw89 does before firmware download that is pure
// register work: host DMA enable, packet memory (DLE), flow control (HFC),
// PCIe link setup.  Leaves DMA stopped; the descriptor rings are stage 3b.
Rtw89PowerResult rtw89_dma_preinit(const Rtw89Io& io);

// ---- Stage 3b: descriptor rings --------------------------------------------
//
// The 8852B uses 7 TX rings (ACH0-3, CH8, CH9 and the firmware command
// channel CH12) and 2 RX rings (RXQ, RPQ), each 256 descriptors of 8 bytes.
constexpr U32 kRtw89TxRingCount = 7;
constexpr U32 kRtw89RxRingCount = 2;
constexpr U32 kRtw89TxRingFwCmd = 6;          // index of CH12 in the TX order
constexpr U32 kRtw89BdCount = 256;
constexpr U32 kRtw89BdSize = 8;
constexpr U32 kRtw89BdRingBytes = kRtw89BdCount * kRtw89BdSize;   // 2048
constexpr U32 kRtw89RxBufSize = 11454 + 40 + 4;                    // rtw89

// Bus addresses of the descriptor rings.  TX order: ACH0, ACH1, ACH2, ACH3,
// CH8, CH9, CH12.  RX order: RXQ, RPQ.  Each ring is kRtw89BdRingBytes long.
struct Rtw89RingLayout {
    U64 tx_bd[kRtw89TxRingCount];
    U64 rx_bd[kRtw89RxRingCount];
};

struct Rtw89RingRegs {
    U32 num;      // descriptor count (16-bit)
    U32 idx;      // host/hardware index
    U32 bdram;    // descriptor RAM allocation (TX only, 0 for RX)
    U32 desa_l;   // descriptor base address, low (high at +4)
};
const Rtw89RingRegs& rtw89_tx_ring_regs(U32 index);
const Rtw89RingRegs& rtw89_rx_ring_regs(U32 index);

// Program the rings and enable DMA with only the firmware command channel
// running.  Requires stage 3a.  Safe to repeat: it stops DMA first.
Rtw89PowerResult rtw89_rings_enable(const Rtw89Io& io,
                                    const Rtw89RingLayout& layout);

// Descriptor bytes, little-endian, as the chip reads them (rtw89 pci.h).
void rtw89_make_tx_bd(U8 out[kRtw89BdSize], U16 length, U64 dma, bool last);
void rtw89_make_rx_bd(U8 out[kRtw89BdSize], U16 buf_size, U64 dma);
