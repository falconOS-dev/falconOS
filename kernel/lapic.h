#pragma once

#include "bootinfo.h"

// Vectors above the legacy PIC range, installed by idt.cpp.
constexpr U32 kLapicTimerVector = 0x40;
constexpr U32 kIpiVector = 0x41;
constexpr U32 kSpuriousVector = 0x42;

void lapic_init(U64 base);
void lapic_disable_legacy();
U64 lapic_base();
U32 lapic_id();
void lapic_eoi();
void lapic_send_ipi(U32 destination_apic_id, U32 vector);
void lapic_send_init(U32 destination_apic_id, bool assert);
void lapic_send_sipi(U32 destination_apic_id, U32 vector);
void lapic_timer_calibrate();
void lapic_timer_start(U32 hz, U32 vector);
