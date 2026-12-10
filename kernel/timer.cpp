#include "timer.h"
#include "io.h"

namespace {
constexpr U32 kPitFrequency = 1193182;
constexpr U16 kChannel0 = 0x40;
constexpr U16 kCommand = 0x43;

volatile U64 g_ticks = 0;
}  // namespace

extern "C" void cpu_wait_interrupt();

void pit_init(U32 hz) {
    if (hz == 0) {
        hz = 100;
    }
    const U32 divisor = kPitFrequency / hz;
    outb(kCommand, 0x36);  // channel 0, lobyte/hibyte, mode 3
    outb(kChannel0, static_cast<U8>(divisor & 0xFF));
    outb(kChannel0, static_cast<U8>((divisor >> 8) & 0xFF));
}

void timer_on_irq() {
    g_ticks = g_ticks + 1;
}

U64 timer_ticks() {
    return g_ticks;
}

void timer_wait_ticks(U64 count) {
    const U64 target = g_ticks + count;
    while (g_ticks < target) {
        cpu_wait_interrupt();
    }
}
