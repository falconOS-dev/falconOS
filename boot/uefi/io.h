#pragma once

#include "uefi.h"

static inline void outb(UINT16 port, UINT8 value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline UINT8 inb(UINT16 port) {
    UINT8 value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void cpu_halt() {
    __asm__ volatile("hlt");
}

void serial_init();
void serial_putc(char c);
void serial_write(const char* text);
