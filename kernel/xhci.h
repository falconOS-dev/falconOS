#pragma once

#include "bootinfo.h"

// Minimal xHCI HID keyboard/mouse support.  Polled event ring; one report
// per attached HID device; no interrupts, no USB hubs, no MSI, no full
// descriptor stack, no keyboard console.  QEMU `qemu-xhci` + `usb-kbd` +
// `usb-mouse` is the test target.

bool xhci_init();            // probe, reset, scan root ports, configure HID
void xhci_shutdown();
void xhci_poll();            // pump pending event-ring entries

bool xhci_keyboard_seen();   // any keyboard HID report received
bool xhci_mouse_seen();      // any mouse HID report received
bool xhci_wait_keyboard_mouse(U32 timeout_ticks);  // pump events

U32 xhci_keyboard_report_count();
U32 xhci_mouse_report_count();
U32 xhci_slot_count();