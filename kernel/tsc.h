#pragma once

#include "bootinfo.h"

// Microsecond timing from the CPU timestamp counter.  Works with interrupts
// off (inside a syscall), unlike timer_ticks().  Calibrate once at boot,
// after the PIT is running and interrupts are enabled.
void tsc_calibrate();
bool tsc_ready();
U64 tsc_now_us();
void tsc_delay_us(U32 microseconds);
