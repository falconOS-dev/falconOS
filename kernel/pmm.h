#pragma once

#include "bootinfo.h"

void pmm_init(const FalconBootInfo& info);
U64 pmm_alloc_page();
U64 pmm_alloc_pages(U64 count);
void pmm_free_page(U64 address);
void pmm_free_pages(U64 address, U64 count);
U64 pmm_free_page_count();
