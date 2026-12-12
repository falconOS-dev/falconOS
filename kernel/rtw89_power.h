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
