// RTL8852B MAC power sequencing.  See rtw89_power.h.
//
// Register offsets, bit positions, and the order of operations come from the
// Linux rtw89 driver: rtw89/reg.h, rtw89/mac.h (XTAL SI constants),
// rtw89/mac.c (rtw89_mac_write_xtal_si_ax) and rtw89/rtw8852b.c
// (rtw8852b_pwr_on_func / rtw8852b_pwr_off_func), Copyright (c) Realtek
// Corporation, used under the BSD-3-Clause option of "GPL-2.0 OR
// BSD-3-Clause".  See third_party/rtw89/NOTICE.md.
//
// This is the first power-on, before eFuse data is read (valid=false,
// rfe_type=0), so the eFuse-dependent voltage tuning branch is skipped exactly
// as rtw89 skips it.

#include "rtw89_power.h"

namespace {
constexpr U32 BIT(U32 n) { return 1u << n; }
constexpr U32 mask_bits(U32 high, U32 low) {
    return ((0xFFFFFFFFu >> (31 - high)) & (0xFFFFFFFFu << low));
}

// Registers
constexpr U32 R_SYS_ISO_CTRL = 0x0000;
constexpr U32 R_SYS_FUNC_EN = 0x0002;         // 8-bit
constexpr U32 R_SYS_PW_CTRL = 0x0004;
constexpr U32 R_SYS_SWR_CTRL1 = 0x0010;
constexpr U32 R_SYS_ADIE_PAD_PWR_CTRL = 0x0018;
constexpr U32 R_AFE_LDO_CTRL = 0x0020;
constexpr U32 R_SYS_SDIO_CTRL = 0x0070;
constexpr U32 R_PLATFORM_ENABLE = 0x0088;     // 8-bit
constexpr U32 R_WLLPS_CTRL = 0x0090;
constexpr U32 R_PMC_DBG_CTRL2 = 0x00CC;
constexpr U32 R_SPS_DIG_ON_CTRL0 = 0x0200;
constexpr U32 R_SPS_ANA_ON_CTRL2 = 0x0228;    // 16-bit
constexpr U32 R_WLAN_XTAL_SI_CTRL = 0x0270;
constexpr U32 R_EECS_EESK_FUNC_SEL = 0x02D8;
constexpr U32 R_WLRF_CTRL = 0x02F0;
constexpr U32 R_IC_PWR_STATE = 0x03F0;
constexpr U32 R_SPS_DIG_OFF_CTRL0 = 0x0400;
constexpr U32 R_DMAC_FUNC_EN = 0x8400;
constexpr U32 R_CMAC_FUNC_EN = 0xC000;

// SYS_ISO_CTRL
constexpr U32 B_ISO_EB2CORE = BIT(8);
constexpr U32 B_PWC_EV2EF_B14 = BIT(14);
constexpr U32 B_PWC_EV2EF_B15 = BIT(15);
// SYS_FUNC_EN (8-bit)
constexpr U8 B_FEN_BBRSTB = 0x01;
constexpr U8 B_FEN_BB_GLB_RSTN = 0x02;
// SYS_PW_CTRL
constexpr U32 B_APFN_ONMAC = BIT(8);
constexpr U32 B_APFM_OFFMAC = BIT(9);
constexpr U32 B_APFM_SWLPS = BIT(10);
constexpr U32 B_AFSM_WLSUS_EN = BIT(11);
constexpr U32 B_AFSM_PCIE_SUS_EN = BIT(12);
constexpr U32 B_APDM_HPDN = BIT(15);
constexpr U32 B_EN_WLON = BIT(16);
constexpr U32 B_RDY_SYSPWR = BIT(17);
constexpr U32 B_DIS_WLBT_PDNSUSEN_SOPC = BIT(18);
// misc
constexpr U32 B_SYM_CTRL_SPS_PWMFREQ = BIT(10);
constexpr U32 B_SYM_PADPDN_WL_RFC_1P3 = BIT(5);
constexpr U32 B_SYM_PADPDN_WL_PTA_1P3 = BIT(6);
constexpr U32 B_AON_OFF_PC_EN = BIT(23);
constexpr U32 B_PCIE_CALIB_EN_V1 = BIT(12);
constexpr U8 B_PLATFORM_EN = 0x01;
constexpr U32 B_DIS_WLBT_LPSEN_LOPC = BIT(1);
constexpr U32 B_SYSON_DIS_PMCR_AX_WRMSK = BIT(2);
constexpr U32 B_AFC_AFEDIG = BIT(17);
constexpr U32 M_REG_ZCDC_H = mask_bits(18, 17);
constexpr U32 M_C1_L1 = mask_bits(1, 0);
constexpr U32 M_C3_L1 = mask_bits(5, 4);
constexpr U32 M_PINMUX_EESK_FUNC_SEL = mask_bits(7, 4);
constexpr U32 M_WLMAC_PWR_STE = mask_bits(9, 8);

constexpr U16 kDefaultSpsAna = 0x4F42;        // RTL8852B_DEFAULT_SPS_ANA
constexpr U32 kSwLpsOption = 0x0001A0B2;      // SW_LPS_OPTION
constexpr U32 kPinmuxEeskBtLog = 0x1;

// DMAC_FUNC_EN bits
constexpr U32 kDmacFuncEn =
    BIT(30) |  // MAC_FUNC_EN
    BIT(29) |  // DMAC_FUNC_EN
    BIT(28) |  // MPDU_PROC_EN
    BIT(27) |  // WD_RLS_EN
    BIT(26) |  // DLE_WDE_EN
    BIT(25) |  // TXPKT_CTRL_EN
    BIT(24) |  // STA_SCH_EN
    BIT(23) |  // DLE_PLE_EN
    BIT(22) |  // PKT_BUF_EN
    BIT(21) |  // DMAC_TBL_EN
    BIT(20) |  // PKT_IN_EN
    BIT(19) |  // DLE_CPUIO_EN
    BIT(18) |  // DISPATCHER_EN
    BIT(17) |  // BBRPT_EN
    BIT(16) |  // MAC_SEC_EN
    BIT(15);   // DMACREG_GCKEN
// CMAC_FUNC_EN bits
constexpr U32 kCmacFuncEn =
    BIT(30) |  // CMAC_EN
    BIT(29) |  // CMAC_TXEN
    BIT(28) |  // CMAC_RXEN
    BIT(15) |  // FORCE_CMACREG_GCKEN
    BIT(5) |   // PHYINTF_EN
    BIT(4) |   // CMAC_DMA_EN
    BIT(3) |   // PTCLTOP_EN
    BIT(2) |   // SCHEDULER_EN
    BIT(1) |   // TMAC_EN
    BIT(0);    // RMAC_EN

// WLAN_XTAL_SI_CTRL fields
constexpr U32 B_WL_XTAL_SI_CMD_POLL = BIT(31);
constexpr U32 kXtalSiNormalWrite = 0x00;

// XTAL SI register offsets and bits (rtw89 mac.h)
constexpr U8 XTAL_SI_XTAL_XMD_2 = 0x24;
constexpr U8 XTAL_SI_XTAL_XMD_4 = 0x26;
constexpr U8 XTAL_SI_WL_RFC_S0 = 0x80;
constexpr U8 XTAL_SI_WL_RFC_S1 = 0x81;
constexpr U8 XTAL_SI_ANAPAR_WL = 0x90;
constexpr U8 XTAL_SI_SRAM_CTRL = 0xA1;
constexpr U8 XTAL_SI_SRAM2RFC = BIT(7);
constexpr U8 XTAL_SI_GND_SHDN_WL = BIT(6);
constexpr U8 XTAL_SI_SHDN_WL = BIT(5);
constexpr U8 XTAL_SI_RFC2RF = BIT(4);
constexpr U8 XTAL_SI_OFF_EI = BIT(3);
constexpr U8 XTAL_SI_OFF_WEI = BIT(2);
constexpr U8 XTAL_SI_PON_EI = BIT(1);
constexpr U8 XTAL_SI_PON_WEI = BIT(0);
constexpr U8 XTAL_SI_SRAM_DIS = BIT(1);
constexpr U8 XTAL_SI_LDO_LPS = 0x70;          // GENMASK(6, 4)
constexpr U8 XTAL_SI_LPS_CAP = 0x0F;          // GENMASK(3, 0)
constexpr U8 XTAL_SI_RF00 = BIT(0);
constexpr U8 XTAL_SI_RF10 = BIT(0);

constexpr U32 kPollIntervalUs = 200;
constexpr U32 kPollTimeoutUs = 20000;         // rtw89: 20 ms
constexpr U32 kXtalTimeoutUs = 50000;         // rtw89: 50 ms

U32 shift_of(U32 mask) {
    U32 shift = 0;
    while (shift < 31 && (mask & (1u << shift)) == 0) ++shift;
    return shift;
}

struct Seq {
    const Rtw89Io& io;
    Rtw89PowerResult result;

    explicit Seq(const Rtw89Io& hardware) : io(hardware) {
        result.ok = true;
        result.failed_step = nullptr;
        result.reg = 0;
        result.value = 0;
    }

    U8 r8(U32 a) { return io.read8(io.ctx, a); }
    U32 r32(U32 a) { return io.read32(io.ctx, a); }
    void w8(U32 a, U8 v) { io.write8(io.ctx, a, v); }
    void w16(U32 a, U16 v) { io.write16(io.ctx, a, v); }
    void w32(U32 a, U32 v) { io.write32(io.ctx, a, v); }

    void set32(U32 a, U32 bits) { w32(a, r32(a) | bits); }
    void clr32(U32 a, U32 bits) { w32(a, r32(a) & ~bits); }
    void mask32(U32 a, U32 mask, U32 value) {
        w32(a, (r32(a) & ~mask) | ((value << shift_of(mask)) & mask));
    }
    void set8(U32 a, U8 bits) { w8(a, static_cast<U8>(r8(a) | bits)); }
    void clr8(U32 a, U8 bits) { w8(a, static_cast<U8>(r8(a) & ~bits)); }

    bool fail(const char* step, U32 reg, U32 value) {
        result.ok = false;
        result.failed_step = step;
        result.reg = reg;
        result.value = value;
        return false;
    }

    // Wait until (reg & mask) == want.  An all-ones read means the chip has
    // stopped answering, which no amount of waiting will fix.
    bool poll32(const char* step, U32 reg, U32 mask, U32 want) {
        const U64 start = io.now_us(io.ctx);
        U32 value = 0;
        for (;;) {
            value = r32(reg);
            if ((value & mask) == want) return true;
            if (value == 0xFFFFFFFFu) {
                return fail("chip stopped responding", reg, value);
            }
            if (io.now_us(io.ctx) - start > kPollTimeoutUs) {
                return fail(step, reg, value);
            }
            io.delay_us(io.ctx, kPollIntervalUs);
        }
    }

    // Indirect write to the analog (XTAL) side through WLAN_XTAL_SI_CTRL.
    bool xtal(const char* step, U8 offset, U8 value, U8 mask) {
        const U32 command =
            static_cast<U32>(offset) |
            (static_cast<U32>(value) << 8) |
            (static_cast<U32>(mask) << 16) |
            (kXtalSiNormalWrite << 24) |
            B_WL_XTAL_SI_CMD_POLL;
        w32(R_WLAN_XTAL_SI_CTRL, command);

        const U64 start = io.now_us(io.ctx);
        U32 state = 0;
        for (;;) {
            state = r32(R_WLAN_XTAL_SI_CTRL);
            if ((state & B_WL_XTAL_SI_CMD_POLL) == 0) return true;
            if (state == 0xFFFFFFFFu) {
                return fail("chip stopped responding", R_WLAN_XTAL_SI_CTRL, state);
            }
            if (io.now_us(io.ctx) - start > kXtalTimeoutUs) {
                return fail(step, R_WLAN_XTAL_SI_CTRL, state);
            }
            io.delay_us(io.ctx, 50);
        }
    }
};
}  // namespace

U32 rtw89_mac_power_state(const Rtw89Io& io) {
    const U32 value = io.read32(io.ctx, R_IC_PWR_STATE);
    return (value & M_WLMAC_PWR_STE) >> shift_of(M_WLMAC_PWR_STE);
}

Rtw89PowerResult rtw89_power_on(const Rtw89Io& io) {
    Seq s(io);

    s.w16(R_SPS_ANA_ON_CTRL2, kDefaultSpsAna);

    s.clr32(R_SYS_PW_CTRL, B_AFSM_WLSUS_EN | B_AFSM_PCIE_SUS_EN);
    s.set32(R_SYS_PW_CTRL, B_DIS_WLBT_PDNSUSEN_SOPC);
    s.set32(R_WLLPS_CTRL, B_DIS_WLBT_LPSEN_LOPC);
    s.clr32(R_SYS_PW_CTRL, B_APDM_HPDN);
    s.clr32(R_SYS_PW_CTRL, B_APFM_SWLPS);

    if (!s.poll32("system power not ready (RDY_SYSPWR)", R_SYS_PW_CTRL,
                  B_RDY_SYSPWR, B_RDY_SYSPWR)) {
        return s.result;
    }

    s.set32(R_AFE_LDO_CTRL, B_AON_OFF_PC_EN);
    if (!s.poll32("AON power cut did not latch", R_AFE_LDO_CTRL,
                  B_AON_OFF_PC_EN, B_AON_OFF_PC_EN)) {
        return s.result;
    }

    // rfe_type != 5 branch of rtw8852b_pwr_sps_dig_off
    s.mask32(R_SPS_DIG_OFF_CTRL0, M_C1_L1, 0x1);
    s.mask32(R_SPS_DIG_OFF_CTRL0, M_C3_L1, 0x3);

    s.set32(R_SYS_PW_CTRL, B_EN_WLON);
    s.set32(R_SYS_PW_CTRL, B_APFN_ONMAC);
    if (!s.poll32("MAC power-on did not finish (APFN_ONMAC)", R_SYS_PW_CTRL,
                  B_APFN_ONMAC, 0)) {
        return s.result;
    }

    s.set8(R_PLATFORM_ENABLE, B_PLATFORM_EN);
    s.clr8(R_PLATFORM_ENABLE, B_PLATFORM_EN);
    s.set8(R_PLATFORM_ENABLE, B_PLATFORM_EN);
    s.clr8(R_PLATFORM_ENABLE, B_PLATFORM_EN);

    s.set8(R_PLATFORM_ENABLE, B_PLATFORM_EN);
    s.clr32(R_SYS_SDIO_CTRL, B_PCIE_CALIB_EN_V1);

    s.set32(R_SYS_ADIE_PAD_PWR_CTRL, B_SYM_PADPDN_WL_PTA_1P3);
    if (!s.xtal("XTAL SI GND_SHDN_WL", XTAL_SI_ANAPAR_WL,
                XTAL_SI_GND_SHDN_WL, XTAL_SI_GND_SHDN_WL)) return s.result;

    s.set32(R_SYS_ADIE_PAD_PWR_CTRL, B_SYM_PADPDN_WL_RFC_1P3);
    if (!s.xtal("XTAL SI SHDN_WL", XTAL_SI_ANAPAR_WL,
                XTAL_SI_SHDN_WL, XTAL_SI_SHDN_WL)) return s.result;
    if (!s.xtal("XTAL SI OFF_WEI", XTAL_SI_ANAPAR_WL,
                XTAL_SI_OFF_WEI, XTAL_SI_OFF_WEI)) return s.result;
    if (!s.xtal("XTAL SI OFF_EI", XTAL_SI_ANAPAR_WL,
                XTAL_SI_OFF_EI, XTAL_SI_OFF_EI)) return s.result;
    if (!s.xtal("XTAL SI RFC2RF", XTAL_SI_ANAPAR_WL,
                0, XTAL_SI_RFC2RF)) return s.result;
    if (!s.xtal("XTAL SI PON_WEI", XTAL_SI_ANAPAR_WL,
                XTAL_SI_PON_WEI, XTAL_SI_PON_WEI)) return s.result;
    if (!s.xtal("XTAL SI PON_EI", XTAL_SI_ANAPAR_WL,
                XTAL_SI_PON_EI, XTAL_SI_PON_EI)) return s.result;
    if (!s.xtal("XTAL SI SRAM2RFC", XTAL_SI_ANAPAR_WL,
                0, XTAL_SI_SRAM2RFC)) return s.result;
    if (!s.xtal("XTAL SI SRAM_DIS", XTAL_SI_SRAM_CTRL,
                0, XTAL_SI_SRAM_DIS)) return s.result;
    if (!s.xtal("XTAL SI LDO_LPS", XTAL_SI_XTAL_XMD_2,
                0, XTAL_SI_LDO_LPS)) return s.result;
    if (!s.xtal("XTAL SI LPS_CAP", XTAL_SI_XTAL_XMD_4,
                0, XTAL_SI_LPS_CAP)) return s.result;

    s.set32(R_PMC_DBG_CTRL2, B_SYSON_DIS_PMCR_AX_WRMSK);
    s.set32(R_SYS_ISO_CTRL, B_ISO_EB2CORE);
    s.clr32(R_SYS_ISO_CTRL, B_PWC_EV2EF_B15);

    io.delay_us(io.ctx, 1000);

    s.clr32(R_SYS_ISO_CTRL, B_PWC_EV2EF_B14);
    s.clr32(R_PMC_DBG_CTRL2, B_SYSON_DIS_PMCR_AX_WRMSK);

    // eFuse not read yet: rtw89 skips the voltage-tuning block (func_en).
    s.set32(R_DMAC_FUNC_EN, kDmacFuncEn);
    s.set32(R_CMAC_FUNC_EN, kCmacFuncEn);

    s.mask32(R_EECS_EESK_FUNC_SEL, M_PINMUX_EESK_FUNC_SEL, kPinmuxEeskBtLog);
    return s.result;
}

Rtw89PowerResult rtw89_power_off(const Rtw89Io& io) {
    Seq s(io);

    s.w16(R_SPS_ANA_ON_CTRL2, kDefaultSpsAna);

    if (!s.xtal("XTAL SI RFC2RF", XTAL_SI_ANAPAR_WL,
                XTAL_SI_RFC2RF, XTAL_SI_RFC2RF)) return s.result;
    if (!s.xtal("XTAL SI OFF_EI", XTAL_SI_ANAPAR_WL,
                0, XTAL_SI_OFF_EI)) return s.result;
    if (!s.xtal("XTAL SI OFF_WEI", XTAL_SI_ANAPAR_WL,
                0, XTAL_SI_OFF_WEI)) return s.result;
    if (!s.xtal("XTAL SI RF00", XTAL_SI_WL_RFC_S0,
                0, XTAL_SI_RF00)) return s.result;
    if (!s.xtal("XTAL SI RF10", XTAL_SI_WL_RFC_S1,
                0, XTAL_SI_RF10)) return s.result;
    if (!s.xtal("XTAL SI SRAM2RFC", XTAL_SI_ANAPAR_WL,
                XTAL_SI_SRAM2RFC, XTAL_SI_SRAM2RFC)) return s.result;
    if (!s.xtal("XTAL SI PON_EI", XTAL_SI_ANAPAR_WL,
                0, XTAL_SI_PON_EI)) return s.result;
    if (!s.xtal("XTAL SI PON_WEI", XTAL_SI_ANAPAR_WL,
                0, XTAL_SI_PON_WEI)) return s.result;

    s.set32(R_SYS_PW_CTRL, B_EN_WLON);
    s.clr32(R_WLRF_CTRL, B_AFC_AFEDIG);
    s.clr8(R_SYS_FUNC_EN, B_FEN_BB_GLB_RSTN | B_FEN_BBRSTB);
    s.clr32(R_SYS_ADIE_PAD_PWR_CTRL, B_SYM_PADPDN_WL_RFC_1P3);

    if (!s.xtal("XTAL SI SHDN_WL", XTAL_SI_ANAPAR_WL,
                0, XTAL_SI_SHDN_WL)) return s.result;

    s.clr32(R_SYS_ADIE_PAD_PWR_CTRL, B_SYM_PADPDN_WL_PTA_1P3);

    if (!s.xtal("XTAL SI GND_SHDN_WL", XTAL_SI_ANAPAR_WL,
                0, XTAL_SI_GND_SHDN_WL)) return s.result;

    s.set32(R_SYS_PW_CTRL, B_APFM_OFFMAC);
    if (!s.poll32("MAC power-off did not finish (APFM_OFFMAC)", R_SYS_PW_CTRL,
                  B_APFM_OFFMAC, 0)) {
        return s.result;
    }

    s.w32(R_WLLPS_CTRL, kSwLpsOption);   // PCIe
    s.set32(R_SYS_SWR_CTRL1, B_SYM_CTRL_SPS_PWMFREQ);
    s.mask32(R_SPS_DIG_ON_CTRL0, M_REG_ZCDC_H, 0x3);
    s.set32(R_SYS_PW_CTRL, B_APFM_SWLPS);
    return s.result;
}
