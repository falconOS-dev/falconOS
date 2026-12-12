#pragma once

#include "bootinfo.h"

// RTL8852B MAC power-on / power-off sequencing (M9 stage 2).
//
// The sequences are written against a small register-access interface so the
// same code runs on the real chip (kernel/rtw89.cpp) and against a simulated
// chip in the host test (tests/host/test_rtw89_power.cpp).  The sequence
// follows rtw8852b_pwr_on_func / rtw8852b_pwr_off_func from the Linux rtw89
// driver (BSD-3-Clause option; see third_party/rtw89/NOTICE.md).

struct Rtw89Io {
    void* ctx;
    U8 (*read8)(void* ctx, U32 offset);
    void (*write8)(void* ctx, U32 offset, U8 value);
    U16 (*read16)(void* ctx, U32 offset);
    void (*write16)(void* ctx, U32 offset, U16 value);
    U32 (*read32)(void* ctx, U32 offset);
    void (*write32)(void* ctx, U32 offset, U32 value);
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
};

// IC_PWR_STATE.WLMAC: 0 off, 1 on, 2 low-power.
U32 rtw89_mac_power_state(const Rtw89Io& io);

Rtw89PowerResult rtw89_power_on(const Rtw89Io& io);
Rtw89PowerResult rtw89_power_off(const Rtw89Io& io);
