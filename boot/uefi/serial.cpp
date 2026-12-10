#include "io.h"

namespace {
constexpr UINT16 kCom1 = 0x3F8;

void wait_for_transmit() {
    while ((inb(static_cast<UINT16>(kCom1 + 5)) & 0x20) == 0) {
    }
}
}  // namespace

void serial_init() {
    outb(static_cast<UINT16>(kCom1 + 1), 0x00);  // disable UART interrupts
    outb(static_cast<UINT16>(kCom1 + 3), 0x80);  // enable divisor latch
    outb(static_cast<UINT16>(kCom1 + 0), 0x01);  // divisor 1 = 115200 baud
    outb(static_cast<UINT16>(kCom1 + 1), 0x00);
    outb(static_cast<UINT16>(kCom1 + 3), 0x03);  // 8 data bits, no parity, 1 stop
    outb(static_cast<UINT16>(kCom1 + 2), 0xC7);  // enable and clear FIFO
    outb(static_cast<UINT16>(kCom1 + 4), 0x0B);  // DTR, RTS, OUT2
}

void serial_putc(char c) {
    wait_for_transmit();
    outb(kCom1, static_cast<UINT8>(c));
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
