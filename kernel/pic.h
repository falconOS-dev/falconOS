#pragma once

#include "bootinfo.h"

void pic_init();
void pic_mask_all();
void pic_send_eoi(U32 irq);
