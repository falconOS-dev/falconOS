#include "tsc.h"
#include "io.h"
#include "timer.h"

namespace {
U64 g_cycles_per_us = 0;

U64 read_tsc() {
    U32 low;
    U32 high;
    __asm__ volatile("rdtsc" : "=a"(low), "=d"(high));
    return (static_cast<U64>(high) << 32) | low;
}
}  // namespace

void tsc_calibrate() {
    constexpr U64 kTicks = 5;           // 5 x 10 ms at 100 Hz
    constexpr U64 kMicroseconds = kTicks * 10000;

    U64 edge = timer_ticks();
    while (timer_ticks() == edge) {
        __asm__ volatile("pause" ::: "memory");
    }
    const U64 start_tick = timer_ticks();
    const U64 start = read_tsc();
    while (timer_ticks() < start_tick + kTicks) {
        __asm__ volatile("pause" ::: "memory");
    }
    const U64 cycles = read_tsc() - start;
    g_cycles_per_us = cycles / kMicroseconds;

    serial_write("falconOS: tsc ");
    serial_write_dec(g_cycles_per_us);
    serial_write(" MHz\n");
}

bool tsc_ready() { return g_cycles_per_us != 0; }

U64 tsc_now_us() {
    return g_cycles_per_us == 0 ? 0 : read_tsc() / g_cycles_per_us;
}

void tsc_delay_us(U32 microseconds) {
    if (g_cycles_per_us == 0) {
        // Uncalibrated: spin generously rather than not at all.
        for (U64 i = 0; i < static_cast<U64>(microseconds) * 3000; ++i) {
            __asm__ volatile("pause" ::: "memory");
        }
        return;
    }
    const U64 end = read_tsc() + g_cycles_per_us * microseconds;
    while (read_tsc() < end) {
        __asm__ volatile("pause" ::: "memory");
    }
}
