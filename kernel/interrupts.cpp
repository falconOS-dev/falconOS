#include "idt.h"
#include "io.h"
#include "ioapic.h"
#include "lapic.h"
#include "pic.h"
#include "sched.h"
#include "smp.h"
#include "syscalls.h"
#include "timer.h"

extern "C" U64 read_cr2();

namespace {
volatile U64 g_breakpoints = 0;

[[noreturn]] void exception_halt(const InterruptFrame& frame) {
    serial_write("falconOS: KERNEL EXCEPTION vector=");
    serial_write_dec(frame.vector);
    serial_write(" error=");
    serial_write_hex(frame.error);
    serial_write(" rip=");
    serial_write_hex(frame.rip);
    serial_write(" cs=");
    serial_write_hex(frame.cs);
    serial_write(" rflags=");
    serial_write_hex(frame.rflags);
    if (frame.vector == 14) {
        serial_write(" cr2=");
        serial_write_hex(read_cr2());
    }
    serial_write("\n");
    for (;;) {
        cpu_halt();
    }
}
}  // namespace

extern "C" void isr_dispatch(InterruptFrame* frame) {
    if (frame == nullptr) {
        return;
    }

    if (frame->vector < 32) {
        if (frame->vector == 3) {
            g_breakpoints = g_breakpoints + 1;
            return;
        }
        exception_halt(*frame);
    }

    if (frame->vector == 0x30) {
        schedule_from_frame(frame);
        return;
    }

    // M5: ring-3 system calls.
    if (frame->vector == 0x80) {
        syscall_dispatch(frame);
        return;
    }

    if (frame->vector == kLapicTimerVector) {
        lapic_timer_irq();
        lapic_eoi();
        return;
    }

    if (frame->vector == kIpiVector) {
        smp_ipi_irq();
        lapic_eoi();
        return;
    }

    if (frame->vector == kSpuriousVector) {
        return;  // a spurious APIC interrupt must not be acknowledged
    }

    if (frame->vector >= 32 && frame->vector < 48) {
        const U32 irq = static_cast<U32>(frame->vector - 32);
        if (irq == 0) {
            timer_on_irq();
            if (ioapic_timer_routed()) {
                lapic_eoi();
            } else {
                pic_send_eoi(irq);
            }
            if (sched_preempt_due()) {
                schedule_from_frame(frame);
            }
            return;
        }
        pic_send_eoi(irq);
        return;
    }

    serial_write("falconOS: KERNEL unhandled interrupt vector=");
    serial_write_dec(frame->vector);
    serial_write("\n");
}

U64 breakpoint_count() {
    return g_breakpoints;
}
