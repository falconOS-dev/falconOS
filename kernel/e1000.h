#pragma once

#include "bootinfo.h"

// Intel 82540EM (QEMU's "e1000") driver.  The device is driven by polling;
// receive interrupts stay masked, so the network stack works without wiring
// a shared IRQ through the I/O APIC.
bool e1000_init(U64 mmio_base);
bool e1000_send_frame(const void* frame, U32 length);
bool e1000_receive_frame(void* frame, U32* length);
const U8* e1000_mac();
bool e1000_link_up();
U64 e1000_mmio_base();
