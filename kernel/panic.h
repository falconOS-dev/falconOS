#pragma once

#include "bootinfo.h"

[[noreturn]] void panic(const char* message);
[[noreturn]] void panic_hex(const char* message, U64 value);
