#pragma once

#include "bootinfo.h"

void paging_init();
void paging_mark_uncached(U64 physical);
