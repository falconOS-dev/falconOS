#pragma once

#include "bootinfo.h"

struct InterruptFrame {
    U64 r15;
    U64 r14;
    U64 r13;
    U64 r12;
    U64 r11;
    U64 r10;
    U64 r9;
    U64 r8;
    U64 rsi;
    U64 rdi;
    U64 rbp;
    U64 rdx;
    U64 rcx;
    U64 rbx;
    U64 rax;
    U64 vector;
    U64 error;
    U64 rip;
    U64 cs;
    U64 rflags;
    U64 rsp;
    U64 ss;
};

void idt_init();
void idt_reload();
