#include "smp.h"
#include "acpi.h"
#include "gdt.h"
#include "idt.h"
#include "io.h"
#include "lapic.h"
#include "lib.h"
#include "panic.h"
#include "timer.h"

Cpu g_cpus[kMaxCpus];

namespace {
constexpr U64 kTrampolineBase = 0x8000;
constexpr U32 kTrampolineVector = 0x08;
constexpr U32 kKernelHz = 100;
constexpr U64 kWorkMagic = 0x5A5A1234ULL;

U32 g_bsp_apic_id = 0;

extern "C" void cpu_wait_interrupt();

extern "C" U8 ap_trampoline_start[];
extern "C" U8 ap_trampoline_end[];
extern "C" U64 read_cr3();

void ipi_worker(void* argument) {
    auto* cpu = static_cast<Cpu*>(argument);
    cpu->work_value = kWorkMagic;
}

// Number of CPU slots currently assigned.  APIC IDs are hardware identifiers,
// NOT dense array indices; an i5-8400 on B360 may expose IDs such as 0,4,8,
// 12,16,20.  g_cpus[] is keyed by dense slot; `apic_id` holds the real ID.
U32 g_registered_count = 0;

// Sentinel returned when no slot has `apic_id`.
constexpr U32 kNoCpuSlot = kMaxCpus;

U32 find_cpu_slot(U32 apic_id) {
    for (U32 slot = 0; slot < g_registered_count; ++slot) {
        if (g_cpus[slot].apic_id == apic_id) {
            return slot;
        }
    }
    return kNoCpuSlot;
}

U32 add_cpu_slot(U32 apic_id) {
    U32 slot = find_cpu_slot(apic_id);
    if (slot != kNoCpuSlot) {
        return slot;
    }
    if (g_registered_count >= kMaxCpus) {
        return kNoCpuSlot;
    }
    slot = g_registered_count++;
    g_cpus[slot].apic_id = apic_id;
    return slot;
}

bool all_cpus_online() {
    for (U32 slot = 0; slot < g_registered_count; ++slot) {
        if (!g_cpus[slot].online) {
            return false;
        }
    }
    return true;
}

bool all_work_done() {
    for (U32 index = 0; index < acpi_cpu_count(); ++index) {
        const U32 id = acpi_cpu_apic_id(index);
        if (id == g_bsp_apic_id) {
            continue;  // the BSP dispatches work but does not receive an IPI
        }
        const U32 slot = find_cpu_slot(id);
        if (slot == kNoCpuSlot || g_cpus[slot].work_value != kWorkMagic) {
            return false;
        }
    }
    return true;
}
}  // namespace

void smp_init_bsp() {
    memset(g_cpus, 0, sizeof(g_cpus));
    g_registered_count = 0;
    lapic_init(acpi_local_apic_address());

    g_bsp_apic_id = lapic_id();

    const U32 acpi_count = acpi_cpu_count();
    if (acpi_count > kMaxCpus) {
        panic("SMP: too many CPUs");
    }
    for (U32 index = 0; index < acpi_count; ++index) {
        // Any 8-bit xAPIC id is valid; ids need not be < kMaxCpus.
        add_cpu_slot(acpi_cpu_apic_id(index));
    }
    // The bootstrap processor must have a slot even if firmware omits it
    // from MADT; it is running already.
    const U32 bsp_slot = add_cpu_slot(g_bsp_apic_id);
    if (bsp_slot == kNoCpuSlot) {
        panic("SMP: too many CPUs");
    }
    g_cpus[bsp_slot].online = 1;

    serial_write("falconOS: M3b apic OK bsp=");
    serial_write_dec(g_bsp_apic_id);
    serial_write(" cpus=");
    serial_write_dec(acpi_cpu_count());
    serial_write("\n");
}

void smp_boot_aps() {
    const U64 size = static_cast<U64>(ap_trampoline_end - ap_trampoline_start);
    memset(reinterpret_cast<void*>(kTrampolineBase), 0, 0x1000);
    memcpy(reinterpret_cast<void*>(kTrampolineBase), ap_trampoline_start, size);

    *reinterpret_cast<volatile U64*>(kTrampolineBase + 0x0F10) =
        read_cr3() & ~0xFFFULL;
    *reinterpret_cast<volatile U64*>(kTrampolineBase + 0x0F18) = lapic_base();

    for (U32 index = 0; index < acpi_cpu_count(); ++index) {
        const U32 id = acpi_cpu_apic_id(index);
        if (id == g_bsp_apic_id) {
            continue;
        }
        const U32 slot = find_cpu_slot(id);
        if (slot == kNoCpuSlot) {
            panic("SMP: APIC id has no CPU slot");
        }
        g_cpus[slot].online = 0;

        lapic_send_init(id, true);
        timer_wait_ticks(2);
        lapic_send_init(id, false);
        timer_wait_ticks(2);
        lapic_send_sipi(id, kTrampolineVector);
        timer_wait_ticks(2);
        lapic_send_sipi(id, kTrampolineVector);
    }

    const U64 deadline = timer_ticks() + 200;
    while (timer_ticks() < deadline) {
        if (all_cpus_online()) {
            break;
        }
        cpu_wait_interrupt();
    }
    if (!all_cpus_online()) {
        serial_write("SMP: timeout online=");
        serial_write_dec(smp_online_count());
        serial_write(" registered=");
        serial_write_dec(g_registered_count);
        serial_write("\nSMP: per-cpu ");
        for (U32 slot = 0; slot < g_registered_count; ++slot) {
            serial_write_dec(g_cpus[slot].apic_id);
            serial_write(g_cpus[slot].online ? "+" : "-");
            serial_write(" ");
        }
        serial_write("\n");
        panic("SMP: not all APs came online");
    }

    serial_write("falconOS: M3b smp OK cpus=");
    serial_write_dec(smp_online_count());
    serial_write("\n");
}

void smp_ipi_test() {
    for (U32 index = 0; index < acpi_cpu_count(); ++index) {
        const U32 id = acpi_cpu_apic_id(index);
        if (id == g_bsp_apic_id) {
            continue;
        }
        const U32 slot = find_cpu_slot(id);
        if (slot == kNoCpuSlot) {
            panic("SMP: APIC id has no CPU slot");
        }
        Cpu& cpu = g_cpus[slot];
        cpu.work_value = 0;
        cpu.pending_call = ipi_worker;
        cpu.pending_arg = &cpu;
        cpu.pending = 1;
        __sync_synchronize();
        lapic_send_ipi(id, kIpiVector);
    }

    const U64 deadline = timer_ticks() + 200;
    while (timer_ticks() < deadline) {
        if (all_work_done()) {
            break;
        }
        cpu_wait_interrupt();
    }
    if (!all_work_done()) {
        panic("SMP: IPI work not completed");
    }

    timer_wait_ticks(10);
    for (U32 slot = 0; slot < g_registered_count; ++slot) {
        if (g_cpus[slot].lapic_ticks == 0) {
            panic("SMP: LAPIC timer did not tick");
        }
    }

    serial_write("falconOS: M3b lapic timer OK cpus=");
    serial_write_dec(smp_online_count());
    serial_write("\n");
}

U32 smp_online_count() {
    U32 count = 0;
    for (U32 slot = 0; slot < kMaxCpus; ++slot) {
        if (g_cpus[slot].online) {
            ++count;
        }
    }
    return count;
}

bool smp_all_online() {
    return all_cpus_online();
}

void lapic_timer_irq() {
    const U32 id = lapic_id();
    const U32 slot = find_cpu_slot(id);
    if (slot != kNoCpuSlot) {
        g_cpus[slot].lapic_ticks = g_cpus[slot].lapic_ticks + 1;
    }
}

void smp_ipi_irq() {
    const U32 id = lapic_id();
    const U32 slot = find_cpu_slot(id);
    if (slot == kNoCpuSlot) {
        return;
    }
    Cpu& cpu = g_cpus[slot];
    cpu.ipi_deliveries = cpu.ipi_deliveries + 1;
    if (cpu.pending != 0) {
        void (*call)(void*) = cpu.pending_call;
        void* argument = cpu.pending_arg;
        cpu.pending = 0;
        if (call != nullptr) {
            call(argument);
        }
    }
}

extern "C" void ap_main(U32 apic_id) {
    const U32 slot = find_cpu_slot(apic_id);
    if (slot == kNoCpuSlot) {
        for (;;) {
            cpu_wait_interrupt();
        }
    }

    gdt_reload();
    idt_reload();
    lapic_init(lapic_base());

    Cpu& cpu = g_cpus[slot];
    // `apic_id` preserves the hardware APIC id; slots are dense separately.
    cpu.apic_id = apic_id;
    lapic_timer_start(kKernelHz, kLapicTimerVector);

    __sync_synchronize();
    cpu.online = 1;
    __sync_synchronize();

    for (;;) {
        cpu_wait_interrupt();
    }
}
