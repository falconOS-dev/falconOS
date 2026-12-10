#pragma once

#include "bootinfo.h"

void pit_init(U32 hz);
void timer_on_irq();
U64 timer_ticks();
void timer_wait_ticks(U64 count);
