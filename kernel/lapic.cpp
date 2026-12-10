#include "lapic.h"
#include "io.h"
#include "panic.h"
#include "timer.h"

namespace {
constexpr U32 kRegId = 0x20;
constexpr U32 kRegTpr = 0x80;
constexpr U32 kRegEoi = 0xB0;
constexpr U32 kRegSvr = 0xF0;
constexpr U32 kRegIcrLow = 0x300;
constexpr U32 kRegIcrHigh = 0x310;
constexpr U32 kRegLvtTimer = 0x320;
constexpr U32 kRegLvtLint0 = 0x350;
constexpr U32 kRegLvtLint1 = 0x360;
constexpr U32 kRegLvtError = 0x370;
constexpr U32 kRegTimerInitial = 0x380;
constexpr U32 kRegTimerCurrent = 0x390;
constexpr U32 kRegTimerDivide = 0x3E0;

constexpr U32 kDeliveryStatus = 1u << 12;
constexpr U32 kMasked = 1u << 16;
constexpr U32 kTimerPeriodic = 1u << 17;
constexpr U32 kExtInt = 0x700;  // delivery mode 7, unmasked, vector 0

constexpr U32 kMsrApicBase = 0x1B;

U64 g_base = 0;
U64 g_counts_per_second = 0;

extern "C" void cpu_wait_interrupt();

U64 read_msr(U32 msr) {
    U32 low;
    U32 high;
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
    return (static_cast<U64>(high) << 32) | low;
}

void write_msr(U32 msr, U64 value) {
    __asm__ volatile("wrmsr"
                     :
                     : "c"(msr), "a"(static_cast<U32>(value)),
                       "d"(static_cast<U32>(value >> 32))
                     : "memory");
}

U32 read_register(U32 offset) {
    return *reinterpret_cast<volatile U32*>(g_base + offset);
}

void write_register(U32 offset, U32 value) {
    *reinterpret_cast<volatile U32*>(g_base + offset) = value;
}

void wait_for_icr() {
    for (U32 spins = 0; spins < 1000000; ++spins) {
        if ((read_register(kRegIcrLow) & kDeliveryStatus) == 0) {
            return;
        }
        __asm__ volatile("pause" ::: "memory");
    }
    panic("LAPIC: ICR delivery timeout");
}
}  // namespace

void lapic_init(U64 base) {
    g_base = base != 0 ? base : 0xFEE00000ULL;

    // Enable the xAPIC through IA32_APIC_BASE and point it at the MADT base.
    U64 apic_base = read_msr(kMsrApicBase);
    apic_base &= 0xFFFULL;                    // keep BSP/reserved low bits
    apic_base |= g_base & 0x000FFFFFFFFFF000ULL;
    apic_base |= 1ULL << 11;                  // global enable
    apic_base &= ~(1ULL << 10);               // xAPIC, not x2APIC
    write_msr(kMsrApicBase, apic_base);

    write_register(kRegTpr, 0);
    // The 8259 PIC still feeds this CPU through LINT0 until the I/O APIC
    // takes over IRQ0, so LINT0 must stay in ExtINT virtual-wire mode.
    write_register(kRegLvtLint0, kExtInt);
    write_register(kRegLvtLint1, kMasked);
    write_register(kRegLvtError, kMasked);
    write_register(kRegLvtTimer, kLapicTimerVector | kMasked);
    write_register(kRegSvr, 0x100 | kSpuriousVector);
}

void lapic_disable_legacy() {
    write_register(kRegLvtLint0, kMasked);
}

U64 lapic_base() {
    return g_base;
}

U32 lapic_id() {
    return read_register(kRegId) >> 24;
}

void lapic_eoi() {
    write_register(kRegEoi, 0);
}

void lapic_send_ipi(U32 destination_apic_id, U32 vector) {
    wait_for_icr();
    write_register(kRegIcrHigh, destination_apic_id << 24);
    write_register(kRegIcrLow, vector);
}

void lapic_send_init(U32 destination_apic_id, bool assert) {
    wait_for_icr();
    write_register(kRegIcrHigh, destination_apic_id << 24);
    write_register(kRegIcrLow, assert ? 0x4500u : 0x0500u);
}

void lapic_send_sipi(U32 destination_apic_id, U32 vector) {
    wait_for_icr();
    write_register(kRegIcrHigh, destination_apic_id << 24);
    write_register(kRegIcrLow, 0x0600u | (vector & 0xFF));
}

void lapic_timer_calibrate() {
    write_register(kRegTimerDivide, 0x0B);  // divide by 1
    write_register(kRegLvtTimer, kLapicTimerVector | kMasked);
    write_register(kRegTimerInitial, 0xFFFFFFFF);

    write_register(kRegLvtTimer, kLapicTimerVector);  // one-shot
    const U64 start = timer_ticks();
    while (timer_ticks() - start < 20) {
        cpu_wait_interrupt();
    }
    const U32 remaining = read_register(kRegTimerCurrent);
    write_register(kRegLvtTimer, kLapicTimerVector | kMasked);

    const U32 elapsed = 0xFFFFFFFF - remaining;
    if (elapsed == 0) {
        panic("LAPIC: timer calibration failed");
    }
    g_counts_per_second = static_cast<U64>(elapsed) * 5;  // 20 PIT ticks
}

void lapic_timer_start(U32 hz, U32 vector) {
    if (hz == 0 || g_counts_per_second == 0) {
        panic("LAPIC: timer not calibrated");
    }
    const U64 per_tick = g_counts_per_second / hz;
    if (per_tick == 0 || per_tick > 0xFFFFFFFFULL) {
        panic("LAPIC: timer period out of range");
    }

    write_register(kRegTimerDivide, 0x0B);
    write_register(kRegLvtTimer, vector | kTimerPeriodic);
    write_register(kRegTimerInitial, static_cast<U32>(per_tick));
}
