#pragma once

#include "bootinfo.h"

// Fixed-capacity text builder for device reports (always NUL-terminated).
struct TextBuf {
    char* data;
    U32 capacity;
    U32 used;

    void init(char* buffer, U32 size) {
        data = buffer;
        capacity = size;
        used = 0;
        if (capacity != 0) data[0] = '\0';
    }
    void ch(char c) {
        if (used + 1 < capacity) {
            data[used++] = c;
            data[used] = '\0';
        }
    }
    void str(const char* text) {
        for (; *text != '\0'; ++text) ch(*text);
    }
    void dec(U64 value) {
        char digits[21];
        U32 count = 0;
        do {
            digits[count++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while (value != 0);
        while (count != 0) ch(digits[--count]);
    }
    // Fixed-width lowercase hex without a prefix.
    void hex(U64 value, U32 digits) {
        constexpr char kHex[] = "0123456789abcdef";
        for (U32 i = digits; i != 0; --i) {
            ch(kHex[(value >> ((i - 1) * 4)) & 0xF]);
        }
    }
    void hex0x(U64 value, U32 digits) {
        str("0x");
        hex(value, digits);
    }
    void line(const char* text) {
        str(text);
        ch('\n');
    }
};
