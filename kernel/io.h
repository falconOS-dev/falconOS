#pragma once

#include "bootinfo.h"

static inline void outb(U16 port, U8 value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline U8 inb(U16 port) {
    U8 value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void cpu_halt() {
    __asm__ volatile("cli; hlt");
}

static inline void interrupts_enable() {
    __asm__ volatile("sti" ::: "memory");
}

static inline void interrupts_disable() {
    __asm__ volatile("cli" ::: "memory");
}

void serial_init();
void serial_debug_write(const char* text);  // UART only, never the screen
void serial_putc(char c);
void serial_write(const char* text);
void serial_write_hex(U64 value);
void serial_write_dec(U64 value);

// Receive side (used by the shell).  Non-blocking: returns -1 when empty.
bool serial_read_ready();
int serial_try_getc();
int serial_getc();  // blocking-style: polls + yields until a byte arrives
