#pragma once

#include "bootinfo.h"

void gdt_init();
void gdt_reload();
void tss_set_kernel_stack(U64 rsp0);
