#pragma once

#include "bootinfo.h"

// Console keyboard input: PS/2 (i8042) plus USB HID boot keyboards detected
// by xhci.cpp.  Both feed one small ASCII ring.
void keyboard_init();
bool keyboard_read_ready();
int keyboard_try_getc();
void keyboard_poll();

// Called by the xHCI HID event path for boot-protocol keyboard reports.
void keyboard_push_hid(const U8* report, U32 length);
