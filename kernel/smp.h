#pragma once

#include "bootinfo.h"

struct Cpu {
    U32 apic_id;
    volatile U32 online;
    volatile U64 lapic_ticks;
    volatile U64 ipi_deliveries;
    volatile U32 pending;
    void (*pending_call)(void*);
    void* pending_arg;
    volatile U64 work_value;
};

constexpr U32 kMaxCpus = 16;

extern Cpu g_cpus[kMaxCpus];

void smp_init_bsp();
void smp_boot_aps();
void smp_ipi_test();
void lapic_timer_irq();
void smp_ipi_irq();
U32 smp_online_count();
bool smp_all_online();
