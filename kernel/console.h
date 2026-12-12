#pragma once

#include "bootinfo.h"

// Framebuffer text console.  Serial output is mirrored here once
// console_init() succeeds; before that serial_write() stays serial-only.
bool console_init(const FalconFramebuffer& framebuffer);
bool console_ready();

void console_clear();
void console_putc(char c);
void console_write(const char* text);
