#include "io.h"

namespace {
constexpr U16 kCom1 = 0x3F8;

void wait_for_transmit() {
    while ((inb(static_cast<U16>(kCom1 + 5)) & 0x20) == 0) {
    }
}
}  // namespace

void serial_init() {
    outb(static_cast<U16>(kCom1 + 1), 0x00);
    outb(static_cast<U16>(kCom1 + 3), 0x80);
    outb(static_cast<U16>(kCom1 + 0), 0x01);
    outb(static_cast<U16>(kCom1 + 1), 0x00);
    outb(static_cast<U16>(kCom1 + 3), 0x03);
    outb(static_cast<U16>(kCom1 + 2), 0xC7);
    outb(static_cast<U16>(kCom1 + 4), 0x0B);
}

void serial_putc(char c) {
    wait_for_transmit();
    outb(kCom1, static_cast<U8>(c));
}

void serial_write(const char* text) {
    if (text == nullptr) {
        return;
    }
    for (; *text != '\0'; ++text) {
        if (*text == '\n') {
            serial_putc('\r');
        }
        serial_putc(*text);
    }
}

void serial_write_hex(U64 value) {
    static constexpr char kHex[] = "0123456789abcdef";
    serial_write("0x");
    for (int shift = 60; shift >= 0; shift -= 4) {
        serial_putc(kHex[(value >> shift) & 0x0F]);
    }
}

void serial_write_dec(U64 value) {
    char buffer[21];
    int index = 0;
    if (value == 0) {
        serial_putc('0');
        return;
    }
    while (value != 0) {
        buffer[index++] = static_cast<char>('0' + (value % 10));
        value /= 10;
    }
    while (index != 0) {
        serial_putc(buffer[--index]);
    }
}
