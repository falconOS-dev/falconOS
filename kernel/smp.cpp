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

bool all_cpus_online() {
    for (U32 index = 0; index < acpi_cpu_count(); ++index) {
        const U32 id = acpi_cpu_apic_id(index);
        if (id >= kMaxCpus || !g_cpus[id].online) {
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
        if (id >= kMaxCpus || g_cpus[id].work_value != kWorkMagic) {
            return false;
        }
    }
    return true;
}
}  // namespace

void smp_init_bsp() {
    memset(g_cpus, 0, sizeof(g_cpus));
    lapic_init(acpi_local_apic_address());

    g_bsp_apic_id = lapic_id();
    if (g_bsp_apic_id >= kMaxCpus) {
        panic("SMP: BSP APIC id out of range");
    }
    for (U32 index = 0; index < acpi_cpu_count(); ++index) {
        if (acpi_cpu_apic_id(index) >= kMaxCpus) {
            panic("SMP: APIC id out of range");
        }
    }

    Cpu& bsp = g_cpus[g_bsp_apic_id];
    bsp.apic_id = g_bsp_apic_id;
    bsp.online = 1;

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
        g_cpus[id].apic_id = id;
        g_cpus[id].online = 0;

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
        Cpu& cpu = g_cpus[id];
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
    for (U32 index = 0; index < acpi_cpu_count(); ++index) {
        const U32 id = acpi_cpu_apic_id(index);
        if (g_cpus[id].lapic_ticks == 0) {
            panic("SMP: LAPIC timer did not tick");
        }
    }

    serial_write("falconOS: M3b lapic timer OK cpus=");
    serial_write_dec(smp_online_count());
    serial_write("\n");
}

U32 smp_online_count() {
    U32 count = 0;
    for (U32 id = 0; id < kMaxCpus; ++id) {
        if (g_cpus[id].online) {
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
    if (id < kMaxCpus) {
        g_cpus[id].lapic_ticks = g_cpus[id].lapic_ticks + 1;
    }
}

void smp_ipi_irq() {
    const U32 id = lapic_id();
    if (id >= kMaxCpus) {
        return;
    }
    Cpu& cpu = g_cpus[id];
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
    if (apic_id >= kMaxCpus) {
        for (;;) {
            cpu_wait_interrupt();
        }
    }

    gdt_reload();
    idt_reload();
    lapic_init(lapic_base());

    Cpu& cpu = g_cpus[apic_id];
    cpu.apic_id = apic_id;
    lapic_timer_start(kKernelHz, kLapicTimerVector);

    __sync_synchronize();
    cpu.online = 1;
    __sync_synchronize();

    for (;;) {
        cpu_wait_interrupt();
    }
}
