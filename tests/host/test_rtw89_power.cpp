// Host test for kernel/rtw89_power.cpp against a simulated RTL8852B.
//
// QEMU cannot emulate this card, so this checks the sequencing logic itself:
// the order and width of every register write, polling and timeouts, and the
// failure paths.  It does NOT prove the real chip accepts the sequence; that
// only the laptop can show.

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

void expect_trace(const Chip& f, const Write* expected, int count, const char* name) {
    fake::trace_matches(f, expected, count, name, &g_failures);
}
// Hand-transcribed from rtw8852b_pwr_on_func (efuse not yet read).
const Write kPowerOnTrace[] = {
    {0x0228, 16},
    {0x0004, 32}, {0x0004, 32}, {0x0090, 32}, {0x0004, 32}, {0x0004, 32},
    {0x0020, 32},
    {0x0400, 32}, {0x0400, 32},
    {0x0004, 32}, {0x0004, 32},
    {0x0088, 8}, {0x0088, 8}, {0x0088, 8}, {0x0088, 8}, {0x0088, 8},
    {0x0070, 32},
    {0x0018, 32},
    {0x0270, 32},                       // GND_SHDN_WL
    {0x0018, 32},
    {0x0270, 32}, {0x0270, 32}, {0x0270, 32}, {0x0270, 32}, {0x0270, 32},
    {0x0270, 32}, {0x0270, 32}, {0x0270, 32}, {0x0270, 32}, {0x0270, 32},
    {0x00CC, 32}, {0x0000, 32}, {0x0000, 32},
    {0x0000, 32}, {0x00CC, 32},
    {0x8400, 32}, {0xC000, 32}, {0x02D8, 32},
};

// Hand-transcribed from rtw8852b_pwr_off_func.
const Write kPowerOffTrace[] = {
    {0x0228, 16},
    {0x0270, 32}, {0x0270, 32}, {0x0270, 32}, {0x0270, 32},
    {0x0270, 32}, {0x0270, 32}, {0x0270, 32}, {0x0270, 32},
    {0x0004, 32}, {0x02F0, 32}, {0x0002, 8}, {0x0018, 32},
    {0x0270, 32},                       // SHDN_WL
    {0x0018, 32},
    {0x0270, 32},                       // GND_SHDN_WL
    {0x0004, 32},                       // APFM_OFFMAC
    {0x0090, 32}, {0x0010, 32}, {0x0200, 32}, {0x0004, 32},
};

constexpr int kOn = sizeof(kPowerOnTrace) / sizeof(kPowerOnTrace[0]);
constexpr int kOff = sizeof(kPowerOffTrace) / sizeof(kPowerOffTrace[0]);

void test_power_on_from_off() {
    static Chip f;
    reset(f, kRtw89MacOff);
    reg(f, 0x0000) = 0x0000C000;  // ISO_CTRL with EV2EF B15/B14 set
    reg(f, 0x00CC) = 0;
    Rtw89Io io = make_io(f);

    check(rtw89_mac_power_state(io) == kRtw89MacOff, "starts OFF");
    const Rtw89PowerResult r = rtw89_power_on(io);
    check(r.ok, "power-on succeeds on a cooperative chip");
    expect_trace(f, kPowerOnTrace, kOn, "power-on");
    check(rtw89_mac_power_state(io) == kRtw89MacOn, "MAC reports ON afterwards");

    check(f.xtal[0x90] == 0x6F, "XTAL ANAPAR_WL ends at 0x6F");
    check((reg(f, 0x0000) & (1u << 8)) != 0, "ISO_EB2CORE set");
    check((reg(f, 0x0000) & (3u << 14)) == 0, "PWC_EV2EF B15/B14 cleared");
    check((reg(f, 0x00CC) & (1u << 2)) == 0, "PMC write-mask released again");
    check(reg(f, 0x8400) == 0x7FFF8000u, "DMAC_FUNC_EN set to the rtw89 mask");
    check(reg(f, 0xC000) == 0x7000803Fu, "CMAC_FUNC_EN set to the rtw89 mask");
    check((reg(f, 0x02D8) & 0xF0) == 0x10, "EESK pinmux = BT_LOG");
    check((reg(f, 0x0400) & 0x33) == 0x31, "SPS_DIG_OFF C1_L1=1, C3_L1=3");
    check(reg(f, 0x0228) == 0x4F42, "SPS_ANA_ON_CTRL2 default");
    check(f.time_us < 20000, "powered on well inside the poll timeouts");
}

void test_power_off_from_on() {
    static Chip f;
    reset(f, kRtw89MacOff);
    Rtw89Io io = make_io(f);
    check(rtw89_power_on(io).ok, "setup: power on");
    f.trace_len = 0;

    const Rtw89PowerResult r = rtw89_power_off(io);
    check(r.ok, "power-off succeeds");
    expect_trace(f, kPowerOffTrace, kOff, "power-off");
    check(rtw89_mac_power_state(io) == kRtw89MacOff, "MAC reports OFF afterwards");
    check(f.xtal[0x90] == 0x90, "XTAL ANAPAR_WL ends at 0x90");
    check(reg(f, 0x0090) == 0x0001A0B2u, "WLLPS_CTRL = SW_LPS_OPTION");
    check((reg(f, 0x0004) & (1u << 10)) != 0, "SWLPS set at the end");
    check((reg(f, 0x0200) & (3u << 17)) == (3u << 17), "REG_ZCDC_H = 3");
}

void test_power_cycle() {
    static Chip f;
    reset(f, kRtw89MacOff);
    Rtw89Io io = make_io(f);
    check(rtw89_power_on(io).ok, "cycle: first on");
    check(rtw89_power_off(io).ok, "cycle: off");
    check(rtw89_power_on(io).ok, "cycle: second on");
    check(rtw89_mac_power_state(io) == kRtw89MacOn, "cycle: ON again");
}

void test_ready_bit_never_appears() {
    static Chip f;
    reset(f, kRtw89MacOff);
    f.dead_rdy_syspwr = true;
    Rtw89Io io = make_io(f);
    const Rtw89PowerResult r = rtw89_power_on(io);
    check(!r.ok, "dead RDY_SYSPWR is reported as a failure");
    check(r.failed_step != nullptr &&
              strstr(r.failed_step, "RDY_SYSPWR") != nullptr,
          "failure names the RDY_SYSPWR step");
    check(r.reg == 0x0004, "failure points at SYS_PW_CTRL");
    check(f.time_us >= 20000 && f.time_us < 25000, "gave up after about 20 ms");
    check(f.trace_len == 6, "stopped writing after the failed wait");
}

void test_xtal_never_completes() {
    static Chip f;
    reset(f, kRtw89MacOff);
    f.xtal_stuck = true;
    Rtw89Io io = make_io(f);
    const Rtw89PowerResult r = rtw89_power_on(io);
    check(!r.ok, "stuck XTAL SI is reported as a failure");
    check(r.failed_step != nullptr && strstr(r.failed_step, "XTAL SI") != nullptr,
          "failure names an XTAL SI step");
    check(r.reg == 0x0270, "failure points at WLAN_XTAL_SI_CTRL");
}

void test_chip_disappears() {
    static Chip f;
    reset(f, kRtw89MacOff);
    f.gone_after_reads = 5;
    Rtw89Io io = make_io(f);
    const Rtw89PowerResult r = rtw89_power_on(io);
    check(!r.ok, "a chip that stops answering is a failure");
    check(r.failed_step != nullptr &&
              strstr(r.failed_step, "stopped responding") != nullptr,
          "failure says the chip stopped responding");
    check(f.time_us < 5000, "did not wait out a full timeout on all-ones");
}

void test_power_state_decode() {
    static Chip f;
    Rtw89Io io = make_io(f);
    reset(f, kRtw89MacLps);
    check(rtw89_mac_power_state(io) == kRtw89MacLps, "decodes LPS");
    reset(f, kRtw89MacOn);
    check(rtw89_mac_power_state(io) == kRtw89MacOn, "decodes ON");
    reset(f, kRtw89MacOff);
    reg(f, 0x03F0) = 0xFFFFFCFFu;  // other fields set, WLMAC field = 0
    check(rtw89_mac_power_state(io) == kRtw89MacOff, "ignores the other fields");
}
}  // namespace

int main() {
    test_power_on_from_off();
    test_power_off_from_on();
    test_power_cycle();
    test_ready_bit_never_appears();
    test_xtal_never_completes();
    test_chip_disappears();
    test_power_state_decode();

    if (g_failures != 0) {
        printf("test_rtw89_power: FAIL (%d)\n", g_failures);
        return 1;
    }
    printf("test_rtw89_power: PASS (on/off order, cycle, timeouts, dead chip)\n");
    return 0;
}
