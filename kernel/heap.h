#pragma once

#include "bootinfo.h"

void heap_init();
void* kmalloc(U64 size);
void* kcalloc(U64 count, U64 size);
void kfree(void* pointer);
U64 heap_used();
U64 heap_total();
