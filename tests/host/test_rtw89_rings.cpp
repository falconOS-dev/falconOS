// Host test for the stage 3b descriptor-ring setup in kernel/rtw89_dma.cpp
// against a simulated RTL8852B.  See fake_rtw89.h for what the simulation
// does and does not prove.

#include "fake_rtw89.h"

namespace {
using fake::Chip;
using fake::Write;
using fake::make_io;
using fake::reg;
using fake::reset;

int g_failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        printf("FAIL: %s\n", message);
        ++g_failures;
    }
}

// Descriptor ring bus addresses used by the tests (all different, some with
// a non-zero upper half to exercise DESA_H).
Rtw89RingLayout make_layout() {
    Rtw89RingLayout layout;
    for (U32 i = 0; i < kRtw89TxRingCount; ++i) {
        layout.tx_bd[i] = 0x10000000ull + i * 0x800ull;
    }
    layout.rx_bd[0] = 0x20000000ull;
    layout.rx_bd[1] = 0x1'30000000ull;          // above 4 GiB
    return layout;
}

// A powered-on chip that has completed stage 3a.
void ready_for_rings(Chip& f) {
    reset(f, kRtw89MacOff);
    Rtw89Io io = make_io(f);
    check(rtw89_power_on(io).ok, "setup: power on");
    f.phy[1][0x30 & 0x1F] = 0x2000;
    check(rtw89_dma_preinit(io).ok, "setup: DMA pre-init");
    f.trace_len = 0;
    f.reads = 0;
}

// Hand-transcribed from rtw89_pci_ops_mac_pre_init_ax after rtw89_pci_mode_op:
// rtw89_pci_ops_reset (rtw89_pci_reset_trx_rings), rtw89_pci_rst_bdram_ax,
// rtw89_pci_ctrl_txdma_ch_ax(false), rtw89_pci_ctrl_txdma_fw_ch_ax(true),
// rtw89_pci_ctrl_dma_all(true).  The leading stop/clear makes it repeatable.
const Write kExpected[] = {
    // stop DMA, clear indexes
    {0x1010, 32}, {0x1000, 32}, {0x1014, 32}, {0x1018, 32},
    // TX rings: num (16), bdram, desa_l, desa_h
    {0x1024, 16}, {0x1200, 32}, {0x1110, 32}, {0x1114, 32},   // ACH0
    {0x1026, 16}, {0x1204, 32}, {0x1118, 32}, {0x111C, 32},   // ACH1
    {0x1028, 16}, {0x1208, 32}, {0x1120, 32}, {0x1124, 32},   // ACH2
    {0x102A, 16}, {0x120C, 32}, {0x1128, 32}, {0x112C, 32},   // ACH3
    {0x1034, 16}, {0x1220, 32}, {0x1150, 32}, {0x1154, 32},   // CH8
    {0x1036, 16}, {0x1224, 32}, {0x1158, 32}, {0x115C, 32},   // CH9
    {0x1038, 16}, {0x1228, 32}, {0x1160, 32}, {0x1164, 32},   // CH12
    // RX rings: num (16), desa_l, desa_h
    {0x1020, 16}, {0x1100, 32}, {0x1104, 32},                 // RXQ
    {0x1022, 16}, {0x1108, 32}, {0x110C, 32},                 // RPQ
    // reset descriptor RAM
    {0x1000, 32},
    // stop every TX channel, release the firmware command channel
    {0x1010, 32}, {0x1010, 32},
    // PCIe IO on, host TX/RX DMA on
    {0x1010, 32}, {0x1000, 32},
};
constexpr int kExpectedCount = sizeof(kExpected) / sizeof(kExpected[0]);

void test_happy_path() {
    static Chip f;
    ready_for_rings(f);
    Rtw89Io io = make_io(f);
    const Rtw89RingLayout layout = make_layout();

    const Rtw89PowerResult r = rtw89_rings_enable(io, layout);
    check(r.ok, "ring setup succeeds on a cooperative chip");
    check(r.last_step != nullptr && strstr(r.last_step, "rings") != nullptr,
          "reports ring setup as the last phase");
    fake::trace_matches(f, kExpected, kExpectedCount, "ring setup", &g_failures);

    // every ring points at its own descriptor memory, count 256
    for (U32 i = 0; i < kRtw89TxRingCount; ++i) {
        const Rtw89RingRegs& regs = rtw89_tx_ring_regs(i);
        check(reg(f, regs.desa_l) == static_cast<U32>(layout.tx_bd[i]),
              "TX ring base (low) programmed");
        check(reg(f, regs.desa_l + 4) == 0, "TX ring base (high) programmed");
        const U32 word = reg(f, regs.num & ~3u);
        const U32 count = (regs.num & 2) ? (word >> 16) : (word & 0xFFFF);
        check(count == 256, "TX ring descriptor count 256");
    }
    for (U32 i = 0; i < kRtw89RxRingCount; ++i) {
        const Rtw89RingRegs& regs = rtw89_rx_ring_regs(i);
        check(reg(f, regs.desa_l) == static_cast<U32>(layout.rx_bd[i]),
              "RX ring base (low) programmed");
        check(reg(f, regs.desa_l + 4) == static_cast<U32>(layout.rx_bd[i] >> 32),
              "RX ring base (high) programmed");
        const U32 word = reg(f, regs.num & ~3u);
        const U32 count = (regs.num & 2) ? (word >> 16) : (word & 0xFFFF);
        check(count == 256, "RX ring descriptor count 256");
    }
    check(reg(f, 0x1164) == 0, "CH12 ring base (high) is zero");
    check(reg(f, 0x110C) == 1, "RPQ ring base above 4 GiB reaches DESA_H");

    // descriptor RAM allocation per channel: start | max<<8 | min<<16
    check(reg(f, 0x1200) == (0u | (5u << 8) | (2u << 16)), "ACH0 BD RAM");
    check(reg(f, 0x1204) == (5u | (5u << 8) | (2u << 16)), "ACH1 BD RAM");
    check(reg(f, 0x1208) == (10u | (5u << 8) | (2u << 16)), "ACH2 BD RAM");
    check(reg(f, 0x120C) == (15u | (5u << 8) | (2u << 16)), "ACH3 BD RAM");
    check(reg(f, 0x1220) == (20u | (4u << 8) | (1u << 16)), "CH8 BD RAM");
    check(reg(f, 0x1224) == (24u | (4u << 8) | (1u << 16)), "CH9 BD RAM");
    check(reg(f, 0x1228) == (28u | (4u << 8) | (1u << 16)), "CH12 BD RAM");

    // DMA state: only the firmware command channel runs
    check(reg(f, 0x1010) == 0x000B0F00u,
          "DMA_STOP1: WPDMA + ACH0-3 + CH8/9 stopped; CH12 and PCIe IO running");
    check((reg(f, 0x1010) & (1u << 18)) == 0, "firmware command channel not stopped");
    check((reg(f, 0x1010) & (1u << 20)) == 0, "PCIe IO running");
    check(reg(f, 0x1000) == 0x00C0FF00u,
          "INIT_CFG1: host TX/RX DMA on, descriptor RAM reset done");
    check(reg(f, 0x1014) == 0x0000070Fu && reg(f, 0x1018) == 0x3,
          "descriptor indexes cleared");
}

void test_repeatable() {
    static Chip f;
    ready_for_rings(f);
    Rtw89Io io = make_io(f);
    const Rtw89RingLayout layout = make_layout();
    check(rtw89_rings_enable(io, layout).ok, "first run");
    f.trace_len = 0;
    check(rtw89_rings_enable(io, layout).ok, "second run");
    fake::trace_matches(f, kExpected, kExpectedCount, "repeat ring setup",
                        &g_failures);
}

void test_requires_power() {
    static Chip f;
    reset(f, kRtw89MacOff);
    Rtw89Io io = make_io(f);
    const Rtw89PowerResult r = rtw89_rings_enable(io, make_layout());
    check(!r.ok, "refuses when the MAC is off");
    check(r.failed_step != nullptr && strstr(r.failed_step, "wifi on") != nullptr,
          "tells the user to run 'wifi on'");
    check(f.trace_len == 0, "writes nothing when the MAC is off");
}

void test_requires_dmac() {
    static Chip f;
    reset(f, kRtw89MacOn);                 // powered on, but 3a never ran
    Rtw89Io io = make_io(f);
    const Rtw89PowerResult r = rtw89_rings_enable(io, make_layout());
    check(!r.ok, "refuses when the DMAC is not enabled");
    check(f.trace_len == 0, "writes nothing when the DMAC is not enabled");
}

void test_bdram_never_finishes() {
    static Chip f;
    ready_for_rings(f);
    f.bdram_stuck = true;
    Rtw89Io io = make_io(f);
    const U64 started = f.time_us;
    const Rtw89PowerResult r = rtw89_rings_enable(io, make_layout());
    check(!r.ok, "a descriptor RAM reset that never finishes is a failure");
    check(r.failed_step != nullptr && strstr(r.failed_step, "descriptor RAM") != nullptr,
          "failure names the descriptor RAM reset");
    check(f.time_us - started >= 2000 && f.time_us - started < 3500,
          "gave up after about 2 ms");
    check((reg(f, 0x1000) & ((1u << 11) | (1u << 13))) == 0,
          "host DMA left disabled after a failure");
}

void test_dma_never_idle() {
    static Chip f;
    ready_for_rings(f);
    f.dma_stuck_busy = true;
    Rtw89Io io = make_io(f);
    const Rtw89PowerResult r = rtw89_rings_enable(io, make_layout());
    check(!r.ok, "DMA that will not go idle is a failure");
    check(f.trace_len == 2, "no ring registers touched while DMA is busy");
}

void test_chip_disappears() {
    static Chip f;
    ready_for_rings(f);
    f.gone_after_reads = 8;
    Rtw89Io io = make_io(f);
    check(!rtw89_rings_enable(io, make_layout()).ok,
          "a chip that stops answering is a failure");
}

void test_descriptor_bytes() {
    U8 bd[kRtw89BdSize];

    rtw89_make_tx_bd(bd, 0x0123, 0x00000000'89ABCDEFull, true);
    const U8 tx_low[8] = {0x23, 0x01, 0x00, 0x40, 0xEF, 0xCD, 0xAB, 0x89};
    check(memcmp(bd, tx_low, 8) == 0, "TX descriptor: length, LS bit, low address");

    rtw89_make_tx_bd(bd, 0x0040, 0x00000003'11223344ull, false);
    const U8 tx_high[8] = {0x40, 0x00, 0xC0, 0x00, 0x44, 0x33, 0x22, 0x11};
    check(memcmp(bd, tx_high, 8) == 0,
          "TX descriptor: address bits 32-39 go in option bits 13:6, no LS");

    rtw89_make_rx_bd(bd, 11498, 0x00000000'12345678ull);
    const U8 rx_low[8] = {0xEA, 0x2C, 0x00, 0x00, 0x78, 0x56, 0x34, 0x12};
    check(memcmp(bd, rx_low, 8) == 0, "RX descriptor: buffer size and address");

    rtw89_make_rx_bd(bd, 0x1000, 0x000000FF'00000010ull);
    const U8 rx_high[8] = {0x00, 0x10, 0xC0, 0x3F, 0x10, 0x00, 0x00, 0x00};
    check(memcmp(bd, rx_high, 8) == 0, "RX descriptor: high address bits");
}

void test_layout_constants() {
    check(kRtw89BdRingBytes == 2048, "256 descriptors of 8 bytes = 2048 bytes");
    check(kRtw89RxBufSize == 11498, "RX buffer size matches rtw89");
    check(kRtw89TxRingFwCmd == 6, "CH12 is the last TX ring");
    check(rtw89_tx_ring_regs(kRtw89TxRingFwCmd).desa_l == 0x1160,
          "CH12 base register");
}
}  // namespace

int main() {
    test_happy_path();
    test_repeatable();
    test_requires_power();
    test_requires_dmac();
    test_bdram_never_finishes();
    test_dma_never_idle();
    test_chip_disappears();
    test_descriptor_bytes();
    test_layout_constants();

    if (g_failures != 0) {
        printf("test_rtw89_rings: FAIL (%d)\n", g_failures);
        return 1;
    }
    printf("test_rtw89_rings: PASS (order, ring registers, repeat, failures, descriptor bytes)\n");
    return 0;
}
