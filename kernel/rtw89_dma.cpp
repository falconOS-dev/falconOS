// RTL8852B pre-firmware DMA/memory bring-up (M9 stage 3a).
//
// Follows rtw89_mac_partial_init up to, but not including, the descriptor
// ring setup and the firmware download:
//
//   1. enable host TX/RX DMA            (rtw89_mac_ctrl_hci_dma_trx)
//   2. DMAC pre-init                    (rtw89_mac_dmac_pre_init)
//        - DMAC function enable + dispatcher clock
//        - DLE: on-chip packet memory in the firmware-download layout
//        - HFC: flow control, host-to-chip command channel only
//   3. PCIe MAC pre-init, link/DMA setup (rtw89_pci_ops_mac_pre_init_ax),
//      stopping once DMA is stopped, indexes cleared and the bus mode set
//
// Register offsets, bit positions, table values (the firmware-download
// packet-memory layout, the flow-control precedence values) and the order of
// operations come from the Linux rtw89 driver: mac.c, mac.h, pci.c, pci.h,
// reg.h, rtw8852b.c, Copyright (c) Realtek Corporation, used under the
// BSD-3-Clause option of "GPL-2.0 OR BSD-3-Clause".  See
// third_party/rtw89/NOTICE.md.
//
// Chip-specific branches that do not apply to the RTL8852B (other chips'
// tuning, a PCI quirk list that is empty for the 8852BE) are omitted, as
// they are in rtw89 when it runs on this chip.

#include "rtw89_seq.h"

namespace {
// ---- registers -----------------------------------------------------------
constexpr U32 R_SYS_PW_CTRL = 0x0004;
constexpr U32 R_SYS_SDIO_CTRL = 0x0070;
constexpr U32 R_HCI_OPT_CTRL = 0x0074;
constexpr U32 R_HCI_FUNC_EN = 0x8380;
constexpr U32 R_DMAC_FUNC_EN = 0x8400;
constexpr U32 R_DMAC_CLK_EN = 0x8404;
constexpr U32 R_HCI_FC_CTRL = 0x8A00;
constexpr U32 R_CH_PAGE_CTRL = 0x8A04;
constexpr U32 R_WDE_PKTBUF_CFG = 0x8C08;
constexpr U32 R_WDE_QTA0_CFG = 0x8C40;
constexpr U32 R_WDE_QTA1_CFG = 0x8C44;
constexpr U32 R_WDE_QTA3_CFG = 0x8C4C;
constexpr U32 R_WDE_QTA4_CFG = 0x8C50;
constexpr U32 R_WDE_INI_STATUS = 0x8D00;
constexpr U32 R_PLE_PKTBUF_CFG = 0x9008;
constexpr U32 R_PLE_QTA0_CFG = 0x9040;        // QTA1..QTA10 follow at +4
constexpr U32 R_PLE_INI_STATUS = 0x9100;
constexpr U32 R_TX_ADDRESS_INFO_MODE_SETTING = 0x8810;
constexpr U32 R_PKTIN_SETTING = 0x9A00;

constexpr U32 R_PCIE_INIT_CFG1 = 0x1000;
constexpr U32 R_PCIE_INIT_CFG2 = 0x1004;
constexpr U32 R_PCIE_PS_CTRL = 0x1008;
constexpr U32 R_PCIE_DMA_STOP1 = 0x1010;
constexpr U32 R_TXBD_RWPTR_CLR1 = 0x1014;
constexpr U32 R_RXBD_RWPTR_CLR = 0x1018;
constexpr U32 R_PCIE_DMA_BUSY1 = 0x101C;
constexpr U32 R_MDIO_CFG = 0x10A0;
constexpr U32 R_MDIO_WDATA = 0x10A4;
constexpr U32 R_MDIO_RDATA = 0x10A6;
constexpr U32 R_PCIE_DBG_CTRL = 0x11C0;
constexpr U32 R_LBC_WATCHDOG = 0x11D8;
constexpr U32 R_PCIE_EXP_CTRL = 0x13F0;

// ---- bits ----------------------------------------------------------------
constexpr U32 B_PSUS_OFF_CAPC_EN = BIT(14);              // SYS_PW_CTRL
constexpr U32 B_PCIE_DIS_L2_CTRL_LDO_HCI = BIT(15);      // SYS_SDIO_CTRL
constexpr U32 B_PCIE_DIS_WLSUS_AFT_PDN = BIT(14);
constexpr U32 BIT_WAKE_CTRL = BIT(5);                    // HCI_OPT_CTRL

constexpr U32 B_HCI_TXDMA_EN = BIT(0);
constexpr U32 B_HCI_RXDMA_EN = BIT(1);

constexpr U32 B_DLE_WDE_EN = BIT(26);
constexpr U32 B_DLE_PLE_EN = BIT(23);
constexpr U32 B_MAC_FUNC_EN = BIT(30);
constexpr U32 B_DMAC_FUNC_EN = BIT(29);
constexpr U32 B_PKT_BUF_EN = BIT(22);
constexpr U32 B_DISPATCHER_EN = BIT(18);
constexpr U32 B_DISPATCHER_CLK_EN = BIT(18);
constexpr U32 B_DLE_WDE_CLK_EN = BIT(26);
constexpr U32 B_DLE_PLE_CLK_EN = BIT(23);

constexpr U32 B_HCI_FC_EN = BIT(0);
constexpr U32 B_HCI_FC_CH12_EN = BIT(3);
constexpr U32 M_HCI_FC_CH12_FULL_COND = mask_bits(11, 10);
constexpr U32 M_PREC_PAGE_CH12 = mask_bits(24, 16);

constexpr U32 M_PAGE_SEL = mask_bits(1, 0);              // WDE and PLE
constexpr U32 M_START_BOUND = mask_bits(13, 8);
constexpr U32 M_FREE_PAGE_NUM = mask_bits(28, 16);
constexpr U32 M_QTA_MIN_SIZE = mask_bits(11, 0);
constexpr U32 M_QTA_MAX_SIZE = mask_bits(27, 16);
constexpr U32 kIniRdy = BIT(1) | BIT(0);                 // Q_MGN | BUF_MGN

constexpr U32 B_PCIE_TXRST_KEEP_REG = BIT(22);
constexpr U32 B_PCIE_RXRST_KEEP_REG = BIT(23);
constexpr U32 B_RXBD_MODE = BIT(18);
constexpr U32 B_TXHCI_EN = BIT(11);
constexpr U32 B_RXHCI_EN = BIT(13);
constexpr U32 B_LATENCY_CONTROL = BIT(12);
constexpr U32 M_PCIE_MAX_TXDMA = mask_bits(10, 8);
constexpr U32 M_PCIE_MAX_RXDMA = mask_bits(16, 14);
constexpr U32 M_WD_ITVL_IDLE = mask_bits(27, 24);
constexpr U32 M_WD_ITVL_ACT = mask_bits(19, 16);
constexpr U32 B_L1OFF_PWR_OFF_EN = BIT(5);               // PCIE_PS_CTRL
constexpr U32 B_SIC_EN_FORCE_CLKREQ = BIT(4);            // PCIE_EXP_CTRL
constexpr U32 M_MAX_TAG_NUM = mask_bits(18, 16);
constexpr U32 B_EN_STUCK_DBG = BIT(0);
constexpr U32 B_ASFF_FULL_NO_STK = BIT(1);
constexpr U32 M_LBC_TIMER = mask_bits(7, 4);
constexpr U32 B_LBC_FLAG = BIT(1);
constexpr U32 B_LBC_EN = BIT(0);
constexpr U32 B_HOST_ADDR_INFO_8B_SEL = BIT(0);
constexpr U32 B_WD_ADDR_INFO_LENGTH = BIT(1);

constexpr U32 B_STOP_PCIEIO = BIT(20);
constexpr U32 B_STOP_WPDMA = BIT(19);
constexpr U32 B_ACH0_BUSY = BIT(8);
constexpr U32 B_ACH1_BUSY = BIT(9);
constexpr U32 B_ACH2_BUSY = BIT(10);
constexpr U32 B_ACH3_BUSY = BIT(11);
constexpr U32 B_CH8_BUSY = BIT(16);
constexpr U32 B_CH9_BUSY = BIT(17);
constexpr U32 B_CH12_BUSY = BIT(18);
constexpr U32 B_RXQ_BUSY = BIT(0);
constexpr U32 B_RPQ_BUSY = BIT(1);
// DMA_BUSY1_CHECK_V1 for the 8852B
constexpr U32 kDmaBusy1CheckV1 = B_ACH0_BUSY | B_ACH1_BUSY | B_ACH2_BUSY |
                                 B_ACH3_BUSY | B_CH8_BUSY | B_CH9_BUSY |
                                 B_CH12_BUSY;
// TXBD index clears: ACH0-3, CH8, CH9, CH12
constexpr U32 kTxbdClr1 = BIT(0) | BIT(1) | BIT(2) | BIT(3) | BIT(8) |
                          BIT(9) | BIT(10);
constexpr U32 kRxbdClr = BIT(0) | BIT(1);                // RXQ, RPQ

// ---- stage 3b: descriptor rings (rtw89 pci.h / pci.c, 8852B) ----
constexpr U32 B_RST_BDRAM = BIT(3);                      // PCIE_INIT_CFG1
constexpr U32 B_STOP_CH12 = BIT(18);                     // DMA_STOP1
// B_AX_TX_STOP1_MASK_V1: ACH0-3, CH8, CH9, CH12
constexpr U32 kTxStop1MaskV1 = BIT(8) | BIT(9) | BIT(10) | BIT(11) |
                               BIT(16) | BIT(17) | BIT(18);

struct TxRingDef {
    Rtw89RingRegs regs;
    U32 start_idx;   // rtw89_bd_ram_table_single
    U32 max_num;
    U32 min_num;
};
constexpr TxRingDef kTxRings[kRtw89TxRingCount] = {
    {{0x1024, 0x1058, 0x1200, 0x1110}, 0, 5, 2},    // ACH0
    {{0x1026, 0x105C, 0x1204, 0x1118}, 5, 5, 2},    // ACH1
    {{0x1028, 0x1060, 0x1208, 0x1120}, 10, 5, 2},   // ACH2
    {{0x102A, 0x1064, 0x120C, 0x1128}, 15, 5, 2},   // ACH3
    {{0x1034, 0x1078, 0x1220, 0x1150}, 20, 4, 1},   // CH8
    {{0x1036, 0x107C, 0x1224, 0x1158}, 24, 4, 1},   // CH9
    {{0x1038, 0x1080, 0x1228, 0x1160}, 28, 4, 1},   // CH12 (firmware commands)
};
constexpr Rtw89RingRegs kRxRings[kRtw89RxRingCount] = {
    {0x1020, 0x1050, 0, 0x1100},                         // RXQ
    {0x1022, 0x1054, 0, 0x1108},                         // RPQ
};

constexpr U32 B_MDIO_RFLAG = BIT(9);
constexpr U32 B_MDIO_WFLAG = BIT(8);
constexpr U32 M_MDIO_PHY_ADDR = mask_bits(13, 12);

// ---- PCIe PHY (MDIO) -----------------------------------------------------
constexpr U8 PCIE_PHY_GEN1 = 0;
constexpr U8 PCIE_PHY_GEN2 = 1;
constexpr U8 RAC_REG_REV2 = 0x1B;
constexpr U16 M_CMU_EN_DLY = 0xF000;                     // GENMASK(15, 12)
constexpr U16 kDphyDelay25us = 0x1;
constexpr U8 RAC_REG_FLD_0 = 0x1D;
constexpr U16 M_AUTOK_N = 0x000C;                        // GENMASK(3, 2)
constexpr U16 kAutok4 = 0x3;
constexpr U8 RAC_CTRL_PPR_V1 = 0x30;
constexpr U16 B_CALIB_EN = 0x2000;                       // BIT(13)

// PCI configuration-space bytes (rtw89 pci.h)
constexpr U16 kCfgPhyRate = 0x82;
constexpr U8 kCfgPhyRateMask = 0x03;
constexpr U16 kCfgL1Ctrl = 0x0719;
constexpr U8 kCfgBitL1 = 0x08;                           // BIT(3)

// ---- 8852B PCIe parameters (rtw8852be.c, rtw89_pci_info) ----------------
constexpr U32 kTxBurst2048B = 7;                         // MAC_AX_TX_BURST_2048B
constexpr U32 kRxBurst128B = 3;                          // MAC_AX_RX_BURST_128B
constexpr U32 kWdDmaIntvl256ns = 1;                      // MAC_AX_WD_DMA_INTVL_256NS
constexpr U32 kMultiTagNum8 = 7;                         // MAC_AX_TAG_NUM_8
constexpr U32 kLbcTimer2ms = 8;                          // MAC_AX_LBC_TMR_2MS

// ---- packet memory (DLE) layout for firmware download --------------------
// rtw89_mac_size: wde_size9 {64-byte pages, 0 linked, 1024 unlinked},
// ple_size8 {128-byte pages, 64 linked, 960 unlinked}.
constexpr U32 kWdePageSize = 64;
constexpr U32 kWdeLinked = 0;
constexpr U32 kWdeUnlinked = 1024;
constexpr U32 kPlePageSize = 128;
constexpr U32 kPleLinked = 64;
constexpr U32 kPleUnlinked = 960;
constexpr U32 kDleBoundUnit = 8 * 1024;
constexpr U32 kFifoSize = 196608;                        // 8852B fifo_size
static_assert(kWdePageSize * (kWdeLinked + kWdeUnlinked) +
                      kPlePageSize * (kPleLinked + kPleUnlinked) == kFifoSize,
              "firmware-download packet memory must use the whole FIFO");
constexpr U32 kWdePageSel64 = 0;                         // S_AX_WDE_PAGE_SEL_64
constexpr U32 kPlePageSel128 = 1;                        // S_AX_PLE_PAGE_SEL_128

// Quotas for the firmware-download layout: min == max.  Only c2h (16) and
// h2c (48) are non-zero (rtw89_mac_size.ple_qt13); every WDE quota is zero
// (wde_qt4).  The WDE WCPU minimum is borrowed from the standard layout
// (wde_qt7.wcpu = 48), because rtw89 passes the "ext" mode's value.
constexpr U32 kPleC2hQuota = 16;
constexpr U32 kPleH2cQuota = 48;
constexpr U32 kWdeWcpuMinFromScc = 48;

// ---- flow control (HFC), PCIe, firmware-download mode -------------------
// rtw89_mac_size.hfc_preccfg_pcie = {2, 40, 0, 0, 1, 0, 0, 0}
constexpr U32 kHfcH2cPrec = 40;
constexpr U32 kHfcH2cFullCond = 0;

constexpr U32 kRegDead = 0xDEADBEEFu;
constexpr U32 kRegEa = 0xEAEAEAEAu;

struct DmaSeq : Seq {
    explicit DmaSeq(const Rtw89Io& hardware) : Seq(hardware) {}

    // ---- MDIO access to the PCIe PHY ----
    bool mdio_check(U8 addr, U8 speed, U16 rw_bit) {
        w8(R_MDIO_CFG, static_cast<U8>(addr & 0x1F));
        U16 val = r16(R_MDIO_CFG);
        U32 page;
        if (speed == PCIE_PHY_GEN1) {
            page = addr < 0x20 ? 0 : 1;      // MDIO_PG0_G1 / MDIO_PG1_G1
        } else {
            page = addr < 0x20 ? 2 : 3;      // MDIO_PG0_G2 / MDIO_PG1_G2
        }
        val = static_cast<U16>((val & ~M_MDIO_PHY_ADDR) |
                               ((page << shift_of(M_MDIO_PHY_ADDR)) &
                                M_MDIO_PHY_ADDR));
        w16(R_MDIO_CFG, val);
        set16(R_MDIO_CFG, rw_bit);
        return poll16_clear("PCIe PHY (MDIO) access did not complete",
                            R_MDIO_CFG, rw_bit, 2000, 10);
    }

    bool mdio_read16(U8 addr, U8 speed, U16* value) {
        if (!mdio_check(addr, speed, B_MDIO_RFLAG)) return false;
        *value = r16(R_MDIO_RDATA);
        return true;
    }

    bool mdio_write16(U8 addr, U16 data, U8 speed) {
        w16(R_MDIO_WDATA, data);
        return mdio_check(addr, speed, B_MDIO_WFLAG);
    }

    bool mdio_write_mask(U8 addr, U16 mask, U16 data, U8 speed) {
        U16 val = 0;
        if (!mdio_read16(addr, speed, &val)) return false;
        val = static_cast<U16>(val & ~mask);
        val = static_cast<U16>(val | ((data << shift_of(mask)) & mask));
        return mdio_write16(addr, val, speed);
    }

    // ---- steps ----
    bool check_dmac_enabled(const char* step) {
        const U32 value = r32(R_DMAC_FUNC_EN);
        const U32 need = B_MAC_FUNC_EN | B_DMAC_FUNC_EN;
        if (value == kRegEa || value == kRegDead || (value & need) != need) {
            return fail(step, R_DMAC_FUNC_EN, value);
        }
        return true;
    }

    bool dle_init() {
        if (!check_dmac_enabled("DMAC not enabled before DLE init")) return false;

        clr32(R_DMAC_FUNC_EN, B_DLE_WDE_EN | B_DLE_PLE_EN);       // func off
        set32(R_DMAC_CLK_EN, B_DLE_WDE_CLK_EN | B_DLE_PLE_CLK_EN);  // clock on

        // WDE: page size, start bound 0, free pages = linked pages
        U32 val = r32(R_WDE_PKTBUF_CFG);
        val = (val & ~M_PAGE_SEL) | ((kWdePageSel64 << shift_of(M_PAGE_SEL)) & M_PAGE_SEL);
        val = (val & ~M_START_BOUND);    // bound = 0
        val = (val & ~M_FREE_PAGE_NUM) |
              ((kWdeLinked << shift_of(M_FREE_PAGE_NUM)) & M_FREE_PAGE_NUM);
        w32(R_WDE_PKTBUF_CFG, val);

        // PLE starts where WDE ends, in 8 KiB units
        const U32 bound = (kWdeLinked + kWdeUnlinked) * kWdePageSize / kDleBoundUnit;
        val = r32(R_PLE_PKTBUF_CFG);
        val = (val & ~M_PAGE_SEL) | ((kPlePageSel128 << shift_of(M_PAGE_SEL)) & M_PAGE_SEL);
        val = (val & ~M_START_BOUND) |
              ((bound << shift_of(M_START_BOUND)) & M_START_BOUND);
        val = (val & ~M_FREE_PAGE_NUM) |
              ((kPleLinked << shift_of(M_FREE_PAGE_NUM)) & M_FREE_PAGE_NUM);
        w32(R_PLE_PKTBUF_CFG, val);

        // WDE quotas (min | max<<16): all zero except WCPU's borrowed minimum
        w32(R_WDE_QTA0_CFG, 0);
        w32(R_WDE_QTA1_CFG, kWdeWcpuMinFromScc & M_QTA_MIN_SIZE);
        w32(R_WDE_QTA3_CFG, 0);
        w32(R_WDE_QTA4_CFG, 0);

        // PLE quotas QTA0..QTA10 in rtw89 order; min == max
        for (U32 index = 0; index <= 10; ++index) {
            U32 quota = 0;
            if (index == 2) quota = kPleC2hQuota;
            if (index == 3) quota = kPleH2cQuota;
            w32(R_PLE_QTA0_CFG + index * 4,
                (quota & M_QTA_MIN_SIZE) |
                    ((quota << shift_of(M_QTA_MAX_SIZE)) & M_QTA_MAX_SIZE));
        }

        set32(R_DMAC_FUNC_EN, B_DLE_WDE_EN | B_DLE_PLE_EN);        // func on

        if (!poll32("WDE packet memory did not become ready", R_WDE_INI_STATUS,
                    kIniRdy, kIniRdy, 2000, 20)) return false;
        return poll32("PLE packet memory did not become ready", R_PLE_INI_STATUS,
                      kIniRdy, kIniRdy, 2000, 20);
    }

    // hfc_init(reset=true, en=false, h2c_en=true): only the host-to-chip
    // command channel is configured for firmware download.
    bool hfc_init() {
        if (!check_dmac_enabled("DMAC not enabled before HFC init")) return false;

        clr32(R_HCI_FC_CTRL, B_HCI_FC_EN | B_HCI_FC_CH12_EN);      // hfc off
        w32(R_CH_PAGE_CTRL,
            (kHfcH2cPrec << shift_of(M_PREC_PAGE_CH12)) & M_PREC_PAGE_CH12);
        mask32(R_HCI_FC_CTRL, M_HCI_FC_CH12_FULL_COND, kHfcH2cFullCond);
        U32 val = r32(R_HCI_FC_CTRL);
        val &= ~B_HCI_FC_EN;                                        // en = false
        val |= B_HCI_FC_CH12_EN;                                    // h2c_en = true
        w32(R_HCI_FC_CTRL, val);
        return true;
    }

    // ---- PCIe pre-init helpers ----
    bool refclk_cal_off() {
        // rtw89_pci_auto_refclk_cal(rtwdev, false): reads the link rate,
        // makes sure the PHY calibration-enable bit is off, and leaves the
        // L1 control byte as it found it.
        const U8 rate = static_cast<U8>(io.cfg_read8(io.ctx, kCfgPhyRate) & kCfgPhyRateMask);
        U8 phy;
        if (rate == 1) {
            phy = PCIE_PHY_GEN1;
        } else if (rate == 2) {
            phy = PCIE_PHY_GEN2;
        } else {
            return fail("PCIe PHY rate not supported", kCfgPhyRate, rate);
        }

        const U8 l1_original = io.cfg_read8(io.ctx, kCfgL1Ctrl);
        bool l1_changed = false;
        if ((l1_original & kCfgBitL1) != 0) {
            io.cfg_write8(io.ctx, kCfgL1Ctrl, static_cast<U8>(l1_original & ~kCfgBitL1));
            l1_changed = true;
        }

        bool ok = true;
        U16 val = 0;
        if (!mdio_read16(RAC_CTRL_PPR_V1, phy, &val)) {
            ok = false;
        } else if ((val & B_CALIB_EN) != 0) {
            ok = mdio_write16(RAC_CTRL_PPR_V1, static_cast<U16>(val & ~B_CALIB_EN), phy);
        }

        if (l1_changed) {
            io.cfg_write8(io.ctx, kCfgL1Ctrl, l1_original);
        }
        return ok;
    }

    bool dma_idle() {
        if (!poll32("PCIe TX DMA channels did not go idle", R_PCIE_DMA_BUSY1,
                    kDmaBusy1CheckV1, 0, 2000, 10)) return false;
        return poll32("PCIe RX DMA channels did not go idle", R_PCIE_DMA_BUSY1,
                      B_RXQ_BUSY | B_RPQ_BUSY, 0, 2000, 10);
    }

    void bus_mode() {
        // rtw89_pci_mode_op for the 8852B (BD truncate, packet RX BD mode,
        // multi-tag, 2048-byte TX burst, 128-byte RX burst, 256 ns WD DMA).
        clr32(R_PCIE_INIT_CFG1, B_RXBD_MODE);
        mask32(R_PCIE_INIT_CFG1, M_PCIE_MAX_TXDMA, kTxBurst2048B);
        mask32(R_PCIE_INIT_CFG1, M_PCIE_MAX_RXDMA, kRxBurst128B);
        w32(R_PCIE_INIT_CFG1, r32(R_PCIE_INIT_CFG1) | B_LATENCY_CONTROL);
        mask32(R_PCIE_EXP_CTRL, M_MAX_TAG_NUM, kMultiTagNum8);
        mask32(R_PCIE_INIT_CFG2, M_WD_ITVL_IDLE, kWdDmaIntvl256ns);
        mask32(R_PCIE_INIT_CFG2, M_WD_ITVL_ACT, kWdDmaIntvl256ns);
        set32(R_TX_ADDRESS_INFO_MODE_SETTING, B_HOST_ADDR_INFO_8B_SEL);
        clr32(R_PKTIN_SETTING, B_WD_ADDR_INFO_LENGTH);
    }

    bool pci_mac_pre_init() {
        clr32(R_PCIE_PS_CTRL, B_L1OFF_PWR_OFF_EN);                  // l1off_pwroff
        clr32(R_SYS_PW_CTRL, B_PSUS_OFF_CAPC_EN);                   // aphy_pwrcut
        set32(R_SYS_SDIO_CTRL, B_PCIE_DIS_L2_CTRL_LDO_HCI);         // hci_ldo
        clr32(R_SYS_SDIO_CTRL, B_PCIE_DIS_WLSUS_AFT_PDN);

        if (!mdio_write_mask(RAC_REG_REV2, M_CMU_EN_DLY, kDphyDelay25us,
                             PCIE_PHY_GEN1)) return false;          // dphy_delay
        if (!mdio_write_mask(RAC_REG_FLD_0, M_AUTOK_N, kAutok4,
                             PCIE_PHY_GEN1)) return false;          // autok_x
        if (!refclk_cal_off()) return false;                        // auto_refclk_cal

        set32(R_HCI_OPT_CTRL, BIT_WAKE_CTRL);                       // power_wake
        clr32(R_PCIE_EXP_CTRL, B_SIC_EN_FORCE_CLKREQ);              // set_sic

        // set_lbc
        U32 lbc = r32(R_LBC_WATCHDOG);
        lbc = (lbc & ~M_LBC_TIMER) |
              ((kLbcTimer2ms << shift_of(M_LBC_TIMER)) & M_LBC_TIMER);
        lbc |= B_LBC_FLAG | B_LBC_EN;
        w32(R_LBC_WATCHDOG, lbc);
        set32(R_LBC_WATCHDOG, lbc);

        // set_dbg
        set32(R_PCIE_DBG_CTRL, B_ASFF_FULL_NO_STK | B_EN_STUCK_DBG);
        mask32(R_PCIE_EXP_CTRL, B_EN_STUCK_DBG | B_ASFF_FULL_NO_STK,
               B_EN_STUCK_DBG);

        set32(R_PCIE_INIT_CFG1, B_PCIE_TXRST_KEEP_REG | B_PCIE_RXRST_KEEP_REG);

        set32(R_PCIE_DMA_STOP1, B_STOP_WPDMA);

        // stop DMA activity
        set32(R_PCIE_DMA_STOP1, B_STOP_PCIEIO);                     // dma_io off
        clr32(R_PCIE_INIT_CFG1, B_RXHCI_EN | B_TXHCI_EN);           // trx off

        if (!dma_idle()) return false;

        // clr_idx_all: clear the descriptor read/write indexes
        set32(R_TXBD_RWPTR_CLR1, kTxbdClr1);
        set32(R_RXBD_RWPTR_CLR, kRxbdClr);

        bus_mode();
        return true;
    }
    // ---- stage 3b ----
    bool rings_enable(const Rtw89RingLayout& layout) {
        if (!check_dmac_enabled("DMAC not enabled before ring setup")) return false;

        // Stop DMA and clear the indexes first, so this can be repeated.
        set32(R_PCIE_DMA_STOP1, B_STOP_PCIEIO);
        clr32(R_PCIE_INIT_CFG1, B_RXHCI_EN | B_TXHCI_EN);
        if (!dma_idle()) return false;
        set32(R_TXBD_RWPTR_CLR1, kTxbdClr1);
        set32(R_RXBD_RWPTR_CLR, kRxbdClr);

        // rtw89_pci_reset_trx_rings
        for (U32 i = 0; i < kRtw89TxRingCount; ++i) {
            const TxRingDef& ring = kTxRings[i];
            w16(ring.regs.num, static_cast<U16>(kRtw89BdCount));
            w32(ring.regs.bdram, ring.start_idx | (ring.max_num << 8) |
                                     (ring.min_num << 16));
            w32(ring.regs.desa_l, static_cast<U32>(layout.tx_bd[i]));
            w32(ring.regs.desa_l + 4, static_cast<U32>(layout.tx_bd[i] >> 32));
        }
        for (U32 i = 0; i < kRtw89RxRingCount; ++i) {
            const Rtw89RingRegs& ring = kRxRings[i];
            w16(ring.num, static_cast<U16>(kRtw89BdCount));
            w32(ring.desa_l, static_cast<U32>(layout.rx_bd[i]));
            w32(ring.desa_l + 4, static_cast<U32>(layout.rx_bd[i] >> 32));
        }

        // rtw89_pci_rst_bdram_ax
        set32(R_PCIE_INIT_CFG1, B_RST_BDRAM);
        if (!poll32("descriptor RAM reset did not finish", R_PCIE_INIT_CFG1,
                    B_RST_BDRAM, 0, 2000, 1)) return false;

        // Only the firmware command channel runs until the firmware is up.
        set32(R_PCIE_DMA_STOP1, kTxStop1MaskV1);   // ctrl_txdma_ch(false)
        clr32(R_PCIE_DMA_STOP1, B_STOP_CH12);      // ctrl_txdma_fw_ch(true)

        // ctrl_dma_all(true)
        clr32(R_PCIE_DMA_STOP1, B_STOP_PCIEIO);
        set32(R_PCIE_INIT_CFG1, B_RXHCI_EN | B_TXHCI_EN);
        return true;
    }
};
}  // namespace

Rtw89PowerResult rtw89_dma_preinit(const Rtw89Io& io) {
    DmaSeq s(io);

    if (rtw89_mac_power_state(io) != kRtw89MacOn) {
        s.fail("MAC is not powered on (run 'wifi on' first)", 0x03F0,
               io.read32(io.ctx, 0x03F0));
        return s.result;
    }

    // rtw89_mac_ctrl_hci_dma_trx(true)
    s.set32(R_HCI_FUNC_EN, B_HCI_TXDMA_EN | B_HCI_RXDMA_EN);
    s.done("host DMA enabled");

    // rtw89_mac_dmac_pre_init: hci_func_en, dmac_func_pre_en, DLE, HFC
    s.w32(R_DMAC_FUNC_EN,
          B_MAC_FUNC_EN | B_DMAC_FUNC_EN | B_DISPATCHER_EN | B_PKT_BUF_EN);
    s.w32(R_DMAC_CLK_EN, B_DISPATCHER_CLK_EN);
    s.done("DMAC functions enabled");

    if (!s.dle_init()) return s.result;
    s.done("packet memory (DLE) ready");

    if (!s.hfc_init()) return s.result;
    s.done("flow control (HFC) set for the command channel");

    if (!s.pci_mac_pre_init()) return s.result;
    s.done("PCIe link and DMA mode set; DMA stopped, indexes cleared");
    return s.result;
}

Rtw89PowerResult rtw89_rings_enable(const Rtw89Io& io,
                                    const Rtw89RingLayout& layout) {
    DmaSeq s(io);

    if (rtw89_mac_power_state(io) != kRtw89MacOn) {
        s.fail("MAC is not powered on (run 'wifi on' first)", 0x03F0,
               io.read32(io.ctx, 0x03F0));
        return s.result;
    }
    if (!s.rings_enable(layout)) return s.result;
    s.done("descriptor rings programmed; firmware command channel running");
    return s.result;
}

const Rtw89RingRegs& rtw89_tx_ring_regs(U32 index) {
    return kTxRings[index < kRtw89TxRingCount ? index : 0].regs;
}

const Rtw89RingRegs& rtw89_rx_ring_regs(U32 index) {
    return kRxRings[index < kRtw89RxRingCount ? index : 0];
}

static void put_le16(U8* out, U16 value) {
    out[0] = static_cast<U8>(value & 0xFF);
    out[1] = static_cast<U8>(value >> 8);
}

static void put_le32(U8* out, U32 value) {
    out[0] = static_cast<U8>(value & 0xFF);
    out[1] = static_cast<U8>((value >> 8) & 0xFF);
    out[2] = static_cast<U8>((value >> 16) & 0xFF);
    out[3] = static_cast<U8>(value >> 24);
}

// rtw89_pci_tx_bd_32 {length, opt, dma}; opt = LS(bit 14) | dma high (13:6)
void rtw89_make_tx_bd(U8 out[kRtw89BdSize], U16 length, U64 dma, bool last) {
    const U16 high = static_cast<U16>((dma >> 32) & 0xFF);
    put_le16(out + 0, length);
    put_le16(out + 2, static_cast<U16>((last ? BIT(14) : 0) | (high << 6)));
    put_le32(out + 4, static_cast<U32>(dma));
}

// rtw89_pci_rx_bd_32 {buf_size, opt, dma}; opt = dma high (13:6)
void rtw89_make_rx_bd(U8 out[kRtw89BdSize], U16 buf_size, U64 dma) {
    const U16 high = static_cast<U16>((dma >> 32) & 0xFF);
    put_le16(out + 0, buf_size);
    put_le16(out + 2, static_cast<U16>(high << 6));
    put_le32(out + 4, static_cast<U32>(dma));
}