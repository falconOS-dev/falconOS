#pragma once

#include "bootinfo.h"

void ioapic_init(U64 base, U32 gsi_base);
void ioapic_mask_all();
void ioapic_route(U32 irq, U32 vector, U32 destination_apic_id);
void ioapic_route_timer(U32 vector, U32 destination_apic_id);
bool ioapic_timer_routed();
