#pragma once

// Shared helpers for the RTL8852B bring-up sequences (internal header).

#include "rtw89_power.h"

constexpr U32 BIT(U32 n) { return 1u << n; }
constexpr U32 mask_bits(U32 high, U32 low) {
    return ((0xFFFFFFFFu >> (31 - high)) & (0xFFFFFFFFu << low));
}

inline U32 shift_of(U32 mask) {
    U32 shift = 0;
    while (shift < 31 && (mask & (1u << shift)) == 0) ++shift;
    return shift;
}

struct Seq {
    const Rtw89Io& io;
    Rtw89PowerResult result;

    explicit Seq(const Rtw89Io& hardware) : io(hardware) {
        result.ok = true;
        result.failed_step = nullptr;
        result.reg = 0;
        result.value = 0;
        result.last_step = nullptr;
    }

    U8 r8(U32 a) { return io.read8(io.ctx, a); }
    U16 r16(U32 a) { return io.read16(io.ctx, a); }
    U32 r32(U32 a) { return io.read32(io.ctx, a); }
    void w8(U32 a, U8 v) { io.write8(io.ctx, a, v); }
    void w16(U32 a, U16 v) { io.write16(io.ctx, a, v); }
    void w32(U32 a, U32 v) { io.write32(io.ctx, a, v); }

    void set32(U32 a, U32 bits) { w32(a, r32(a) | bits); }
    void clr32(U32 a, U32 bits) { w32(a, r32(a) & ~bits); }
    // Same arithmetic as rtw89_write32_mask: (value << ctz(mask)) & mask.
    void mask32(U32 a, U32 mask, U32 value) {
        w32(a, (r32(a) & ~mask) | ((value << shift_of(mask)) & mask));
    }
    void set8(U32 a, U8 bits) { w8(a, static_cast<U8>(r8(a) | bits)); }
    void clr8(U32 a, U8 bits) { w8(a, static_cast<U8>(r8(a) & ~bits)); }
    void set16(U32 a, U16 bits) { w16(a, static_cast<U16>(r16(a) | bits)); }

    void done(const char* step) { result.last_step = step; }

    bool fail(const char* step, U32 reg, U32 value) {
        result.ok = false;
        result.failed_step = step;
        result.reg = reg;
        result.value = value;
        return false;
    }

    // Wait until (reg & mask) == want.  An all-ones read means the chip has
    // stopped answering, which no amount of waiting will fix.
    bool poll32(const char* step, U32 reg, U32 mask, U32 want,
                U32 timeout_us = 20000, U32 interval_us = 200) {
        const U64 start = io.now_us(io.ctx);
        for (;;) {
            const U32 value = r32(reg);
            if ((value & mask) == want) return true;
            if (value == 0xFFFFFFFFu) {
                return fail("chip stopped responding", reg, value);
            }
            if (io.now_us(io.ctx) - start > timeout_us) {
                return fail(step, reg, value);
            }
            io.delay_us(io.ctx, interval_us);
        }
    }

    bool poll16_clear(const char* step, U32 reg, U16 bits,
                      U32 timeout_us, U32 interval_us) {
        const U64 start = io.now_us(io.ctx);
        for (;;) {
            const U16 value = r16(reg);
            if ((value & bits) == 0) return true;
            if (value == 0xFFFFu) {
                return fail("chip stopped responding", reg, value);
            }
            if (io.now_us(io.ctx) - start > timeout_us) {
                return fail(step, reg, value);
            }
            io.delay_us(io.ctx, interval_us);
        }
    }
};
