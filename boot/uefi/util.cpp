#include "bootloader.h"
#include "io.h"

void falcon_print(const char* text) {
    serial_write(text);
}

void falcon_print_hex(UINT64 value) {
    static constexpr char kHex[] = "0123456789abcdef";
    serial_write("0x");
    for (int shift = 60; shift >= 0; shift -= 4) {
        serial_putc(kHex[(value >> shift) & 0x0F]);
    }
}
