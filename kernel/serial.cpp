#include "io.h"
#include "console.h"

namespace {
constexpr U16 kCom1 = 0x3F8;

// Most laptops have no COM1.  An unbacked port reads 0xFF, which looks like
// "data ready" forever and floods the shell with junk input.
bool g_present = false;

void wait_for_transmit() {
    for (U32 spin = 0; spin < 100000; ++spin) {
        if ((inb(static_cast<U16>(kCom1 + 5)) & 0x20) != 0) {
            return;
        }
    }
}

bool detect_uart() {
    outb(static_cast<U16>(kCom1 + 7), 0x5A);  // scratch register
    if (inb(static_cast<U16>(kCom1 + 7)) != 0x5A) {
        return false;
    }
    outb(static_cast<U16>(kCom1 + 7), 0xA5);
    if (inb(static_cast<U16>(kCom1 + 7)) != 0xA5) {
        return false;
    }
    return inb(static_cast<U16>(kCom1 + 5)) != 0xFF;
}
}  // namespace

void serial_init() {
    g_present = detect_uart();
    if (!g_present) {
        return;
    }
    outb(static_cast<U16>(kCom1 + 1), 0x00);
    outb(static_cast<U16>(kCom1 + 3), 0x80);
    outb(static_cast<U16>(kCom1 + 0), 0x01);
    outb(static_cast<U16>(kCom1 + 1), 0x00);
    outb(static_cast<U16>(kCom1 + 3), 0x03);
    outb(static_cast<U16>(kCom1 + 2), 0xC7);
    outb(static_cast<U16>(kCom1 + 4), 0x0B);
}

void serial_putc(char c) {
    // Mirror every console byte to the framebuffer once it is available.
    console_putc(c);
    if (!g_present) {
        return;
    }
    wait_for_transmit();
    outb(kCom1, static_cast<U8>(c));
}

void serial_debug_write(const char* text) {
    if (!g_present || text == nullptr) {
        return;
    }
    for (; *text != '\0'; ++text) {
        if (*text == '\n') {
            wait_for_transmit();
            outb(kCom1, '\r');
        }
        wait_for_transmit();
        outb(kCom1, static_cast<U8>(*text));
    }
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

bool serial_read_ready() {
    if (!g_present) {
        return false;
    }
    const U8 status = inb(static_cast<U16>(kCom1 + 5));
    return status != 0xFF && (status & 0x01) != 0;
}

int serial_try_getc() {
    if (!serial_read_ready()) {
        return -1;
    }
    return static_cast<int>(inb(kCom1));
}

int serial_getc() {
    for (;;) {
        const int value = serial_try_getc();
        if (value >= 0) {
            return value;
        }
        // No serial RX interrupt; spin while letting other threads run.
        __asm__ volatile("pause" ::: "memory");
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
