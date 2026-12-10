#include "idt.h"
#include "lib.h"
#include "io.h"

namespace {
struct __attribute__((packed)) IdtEntry {
    U16 offset_low;
    U16 selector;
    U8 ist;
    U8 type_attr;
    U16 offset_mid;
    U32 offset_high;
    U32 zero;
};

struct __attribute__((packed)) IdtPointer {
    U16 limit;
    U64 base;
};

static_assert(sizeof(IdtEntry) == 16, "IDT entry size");

alignas(16) static IdtEntry g_idt[256];

void set_gate(U8 vector, void* handler, U8 ist, U8 dpl) {
    const U64 address = reinterpret_cast<U64>(handler);
    IdtEntry& entry = g_idt[vector];
    entry.offset_low = static_cast<U16>(address & 0xFFFF);
    entry.selector = 0x08;
    entry.ist = ist;
    entry.type_attr = static_cast<U8>(0x8E | ((dpl & 0x03) << 5));
    entry.offset_mid = static_cast<U16>((address >> 16) & 0xFFFF);
    entry.offset_high = static_cast<U32>((address >> 32) & 0xFFFFFFFF);
    entry.zero = 0;
}
}  // namespace

extern "C" void isr0();
extern "C" void isr1();
extern "C" void isr2();
extern "C" void isr3();
extern "C" void isr4();
extern "C" void isr5();
extern "C" void isr6();
extern "C" void isr7();
extern "C" void isr8();
extern "C" void isr9();
extern "C" void isr10();
extern "C" void isr11();
extern "C" void isr12();
extern "C" void isr13();
extern "C" void isr14();
extern "C" void isr15();
extern "C" void isr16();
extern "C" void isr17();
extern "C" void isr18();
extern "C" void isr19();
extern "C" void isr20();
extern "C" void isr21();
extern "C" void isr22();
extern "C" void isr23();
extern "C" void isr24();
extern "C" void isr25();
extern "C" void isr26();
extern "C" void isr27();
extern "C" void isr28();
extern "C" void isr29();
extern "C" void isr30();
extern "C" void isr31();
extern "C" void isr32();
extern "C" void isr33();
extern "C" void isr34();
extern "C" void isr35();
extern "C" void isr36();
extern "C" void isr37();
extern "C" void isr38();
extern "C" void isr39();
extern "C" void isr40();
extern "C" void isr41();
extern "C" void isr42();
extern "C" void isr43();
extern "C" void isr44();
extern "C" void isr45();
extern "C" void isr46();
extern "C" void isr47();
extern "C" void isr64();
extern "C" void isr65();
extern "C" void isr66();
extern "C" void isr_sched();
extern "C" void isr_syscall();

extern "C" void idt_load(const IdtPointer* pointer);

void idt_reload() {
    IdtPointer pointer;
    pointer.limit = static_cast<U16>(sizeof(g_idt) - 1);
    pointer.base = reinterpret_cast<U64>(g_idt);
    idt_load(&pointer);
}

void idt_init() {
    memset(g_idt, 0, sizeof(g_idt));

    using Stub = void (*)();
    static Stub const stubs[48] = {
        isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7,
        isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15,
        isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
        isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31,
        isr32, isr33, isr34, isr35, isr36, isr37, isr38, isr39,
        isr40, isr41, isr42, isr43, isr44, isr45, isr46, isr47,
    };

    for (U32 vector = 0; vector < 48; ++vector) {
        set_gate(static_cast<U8>(vector),
                 reinterpret_cast<void*>(stubs[vector]), 0, 0);
    }
    set_gate(0x30, reinterpret_cast<void*>(isr_sched), 0, 0);
    set_gate(0x40, reinterpret_cast<void*>(isr64), 0, 0);
    set_gate(0x41, reinterpret_cast<void*>(isr65), 0, 0);
    set_gate(0x42, reinterpret_cast<void*>(isr66), 0, 0);

    // M5 userland system calls: callable from ring 3 (DPL=3), no error code.
    set_gate(0x80, reinterpret_cast<void*>(isr_syscall), 0, 3);

    idt_reload();

    serial_write("falconOS: IDT loaded\n");
}
