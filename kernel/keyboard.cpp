#include "keyboard.h"
#include "io.h"
#include "timer.h"
#include "xhci.h"

namespace {
constexpr U16 kPs2Data = 0x60;
constexpr U16 kPs2Status = 0x64;
constexpr U16 kPs2Command = 0x64;
constexpr U32 kRingCapacity = 256;
constexpr U8 kSourcePs2 = 1;
constexpr U8 kSourceHid = 2;

struct KeyEntry {
    U8 ch;
    U8 source;
    U32 tick;
};

KeyEntry g_ring[kRingCapacity];
U32 g_head = 0;
U32 g_tail = 0;
bool g_initialized = false;

bool g_shift = false;
bool g_caps = false;
bool g_ctrl = false;
bool g_extended = false;

U8 g_hid_previous[6];

// Test marker for the QEMU harness; goes to the UART only so it never
// clutters what the user is typing on screen.
void debug_key(const char* source, char ch) {
    const char key[2] = {ch, '\0'};
    serial_debug_write("falconOS: M8c ");
    serial_debug_write(source);
    serial_debug_write(" key=");
    serial_debug_write(key);
    serial_debug_write("\n");
}

bool ps2_wait_input_clear() {
    for (U32 spin = 0; spin < 100000; ++spin) {
        if ((inb(kPs2Status) & 0x02) == 0) {
            return true;
        }
    }
    return false;
}

bool ps2_wait_output_full() {
    for (U32 spin = 0; spin < 100000; ++spin) {
        if ((inb(kPs2Status) & 0x01) != 0) {
            return true;
        }
    }
    return false;
}

void ps2_write_command(U8 value) {
    if (!ps2_wait_input_clear()) {
        return;
    }
    outb(kPs2Command, value);
}

void ps2_write_data(U8 value) {
    if (!ps2_wait_input_clear()) {
        return;
    }
    outb(kPs2Data, value);
}

// Read one keyboard/controller byte that is an ACK (0xFA).  Bytes generated
// by keys pressed during initialization are discarded; RESEND/ERROR fails.
bool ps2_read_ack() {
    for (U32 attempt = 0; attempt < 64; ++attempt) {
        if ((inb(kPs2Status) & 0x01) == 0) {
            continue;
        }
        const U8 value = inb(kPs2Data);
        if (value == 0xFA) return true;   // ACK
        if (value == 0xFE || value == 0xFF) return false;
    }
    return false;
}

bool ps2_kbd_command(U8 command) {
    ps2_write_data(command);
    return ps2_read_ack();
}

bool ps2_kbd_command_param(U8 command, U8 parameter) {
    if (!ps2_kbd_command(command)) return false;
    ps2_write_data(parameter);
    return ps2_read_ack();
}

int ps2_read_data() {
    if (!ps2_wait_output_full()) {
        return -1;
    }
    return static_cast<int>(inb(kPs2Data));
}

void ring_push(U8 ch, U8 source) {
    if (ch == 0) {
        return;
    }
    const U32 now = static_cast<U32>(timer_ticks());
    if (g_head != g_tail) {
        const U32 previous_index = (g_head + kRingCapacity - 1) % kRingCapacity;
        const KeyEntry& previous = g_ring[previous_index];
        // QEMU's synthetic keyboard can reach both emulated controllers at
        // once.  Suppress the duplicate copy (same key, other source, same
        // instant).  Real dual-keyboard setups still work for distinct keys.
        if (previous.ch == ch && previous.source != source &&
            now - previous.tick <= 2) {
            return;
        }
    }
    const U32 next = (g_head + 1) % kRingCapacity;
    if (next == g_tail) {
        return;
    }
    g_ring[g_head].ch = ch;
    g_ring[g_head].source = source;
    g_ring[g_head].tick = now;
    g_head = next;
}

bool is_letter_scancode(U8 code) {
    return (code >= 0x10 && code <= 0x19) || (code >= 0x1E && code <= 0x26) ||
           (code >= 0x2C && code <= 0x32);
}

char translate_scancode(U8 code, bool shift) {
    if (code >= 0x02 && code <= 0x0D) {
        constexpr char kNormal[] = "1234567890-=";
        constexpr char kShifted[] = "!@#$%^&*()_+";
        const U32 index = code - 0x02;
        return shift ? kShifted[index] : kNormal[index];
    }
    if (code >= 0x10 && code <= 0x19) {
        constexpr char kNormal[] = "qwertyuiop";
        constexpr char kShifted[] = "QWERTYUIOP";
        const U32 index = code - 0x10;
        return shift ? kShifted[index] : kNormal[index];
    }
    if (code >= 0x1E && code <= 0x26) {
        constexpr char kNormal[] = "asdfghjkl";
        constexpr char kShifted[] = "ASDFGHJKL";
        const U32 index = code - 0x1E;
        return shift ? kShifted[index] : kNormal[index];
    }
    if (code >= 0x2C && code <= 0x32) {
        constexpr char kNormal[] = "zxcvbnm";
        constexpr char kShifted[] = "ZXCVBNM";
        const U32 index = code - 0x2C;
        return shift ? kShifted[index] : kNormal[index];
    }

    switch (code) {
        case 0x01: return 0x1B;   // Esc
        case 0x0E: return '\b';
        case 0x0F: return '\t';
        case 0x1A: return shift ? '{' : '[';
        case 0x1B: return shift ? '}' : ']';
        case 0x1C: return '\n';
        case 0x27: return shift ? ':' : ';';
        case 0x28: return shift ? '"' : '\'';
        case 0x29: return shift ? '~' : '`';
        case 0x2B: return shift ? '|' : '\\';
        case 0x33: return shift ? '<' : ',';
        case 0x34: return shift ? '>' : '.';
        case 0x35: return shift ? '?' : '/';
        case 0x37: return '*';
        case 0x39: return ' ';
        case 0x47: return '7';
        case 0x48: return '8';
        case 0x49: return '9';
        case 0x4A: return '-';
        case 0x4B: return '4';
        case 0x4C: return '5';
        case 0x4D: return '6';
        case 0x4E: return '+';
        case 0x4F: return '1';
        case 0x50: return '2';
        case 0x51: return '3';
        case 0x52: return '0';
        case 0x53: return '.';
        default: return 0;
    }
}

void ps2_handle_scancode(U8 code) {
    if (code == 0xE0) {
        g_extended = true;
        return;
    }
    if (code == 0xE1) {
        g_extended = true;
        return;
    }
    const bool released = (code & 0x80) != 0;
    const U8 make = code & 0x7F;
    const bool extended = g_extended;
    g_extended = false;

    if ((make == 0x2A || make == 0x36) && !extended) {
        g_shift = !released;
        return;
    }
    if (make == 0x3A && !released) {
        g_caps = !g_caps;
        return;
    }
    if (make == 0x1D) {
        g_ctrl = !released;
        return;
    }
    if (make == 0x38) {
        return;
    }
    if (released) {
        return;
    }
    if (extended) {
        // Arrow/navigation keys are not needed by the line editor yet.
        return;
    }

    const bool shifted = g_shift != (g_caps && is_letter_scancode(make));
    char ch = translate_scancode(make, shifted);
    if (g_ctrl && ch >= 'a' && ch <= 'z') {
        ch = static_cast<char>(ch - 'a' + 1);
    }
    if (ch == 0) {
        return;
    }
    ring_push(static_cast<U8>(ch), kSourcePs2);
    debug_key("ps2", ch);
}

void ps2_poll() {
    for (U32 count = 0; count < 16; ++count) {
        const U8 status = inb(kPs2Status);
        if ((status & 0x01) == 0) {
            return;
        }
        const U8 data = inb(kPs2Data);
        if ((status & 0x20) != 0) {
            continue;  // auxiliary (mouse) byte
        }
        if (data == 0xFA || data == 0xFE || data == 0xFF) {
            continue;  // ACK/resend/error from initialization
        }
        ps2_handle_scancode(data);
    }
}

char hid_usage_to_ascii(U8 usage, bool shift) {
    if (usage >= 0x04 && usage <= 0x1D) {
        constexpr char kNormal[] = "abcdefghijklmnopqrstuvwxyz";
        constexpr char kShifted[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
        const U32 index = usage - 0x04;
        return shift ? kShifted[index] : kNormal[index];
    }
    if (usage >= 0x1E && usage <= 0x27) {
        constexpr char kNormal[] = "1234567890";
        constexpr char kShifted[] = "!@#$%^&*()";
        const U32 index = usage - 0x1E;
        return shift ? kShifted[index] : kNormal[index];
    }
    switch (usage) {
        case 0x28: return '\n';
        case 0x29: return 0x1B;
        case 0x2A: return '\b';
        case 0x2B: return '\t';
        case 0x2C: return ' ';
        case 0x2D: return shift ? '_' : '-';
        case 0x2E: return shift ? '+' : '=';
        case 0x2F: return shift ? '{' : '[';
        case 0x30: return shift ? '}' : ']';
        case 0x31: return shift ? '|' : '\\';
        case 0x32: return shift ? '~' : '#';   // non-US #/~
        case 0x33: return shift ? ':' : ';';
        case 0x34: return shift ? '"' : '\'';
        case 0x35: return shift ? '~' : '`';
        case 0x36: return shift ? '<' : ',';
        case 0x37: return shift ? '>' : '.';
        case 0x38: return shift ? '?' : '/';
        case 0x54: return '/';   // keypad
        case 0x55: return '*';   // keypad
        case 0x56: return '-';   // keypad
        case 0x57: return '+';   // keypad
        case 0x58: return '\n';  // keypad enter
        case 0x59: return '1';
        case 0x5A: return '2';
        case 0x5B: return '3';
        case 0x5C: return '4';
        case 0x5D: return '5';
        case 0x5E: return '6';
        case 0x5F: return '7';
        case 0x60: return '8';
        case 0x61: return '9';
        case 0x62: return '0';
        case 0x63: return '.';
        default: return 0;
    }
}

bool hid_is_letter(U8 usage) { return usage >= 0x04 && usage <= 0x1D; }

bool hid_previous_contains(U8 usage) {
    for (U32 index = 0; index < 6; ++index) {
        if (g_hid_previous[index] == usage) {
            return true;
        }
    }
    return false;
}
}  // namespace

void keyboard_init() {
    g_initialized = true;
    g_shift = false;
    g_caps = false;
    g_ctrl = false;
    g_extended = false;

    // Flush anything firmware left behind.
    for (U32 index = 0; index < 32; ++index) {
        if ((inb(kPs2Status) & 0x01) == 0) {
            break;
        }
        (void)inb(kPs2Data);
    }

    ps2_write_command(0xAD);  // disable keyboard port
    ps2_write_command(0xA7);  // disable auxiliary port
    ps2_write_command(0x20);  // read controller configuration
    const int config_value = ps2_read_data();
    if (config_value >= 0) {
        U8 config = static_cast<U8>(config_value);
        config &= static_cast<U8>(~0x03);  // keyboard + aux IRQs off
        config |= 0x40;                    // controller scancode translation
        ps2_write_command(0x60);
        ps2_write_data(config);
    }
    ps2_write_command(0xAE);  // enable keyboard port

    // Real PS/2 keyboards default to scancode set 2.  Let the controller
    // translate set 2 -> set 1, which this kernel decodes.
    ps2_kbd_command(0xF5);            // disable scanning while reconfiguring
    (void)ps2_kbd_command_param(0xF0, 0x02);
    (void)ps2_kbd_command(0xF4);      // enable scanning

    // Flush anything generated while initializing.
    for (U32 index = 0; index < 32; ++index) {
        if ((inb(kPs2Status) & 0x01) == 0) break;
        (void)inb(kPs2Data);
    }

    serial_write("falconOS: M8c keyboard init\n");
}

void keyboard_poll() {
    if (!g_initialized) {
        return;
    }
    xhci_poll();
    ps2_poll();
}

bool keyboard_read_ready() {
    keyboard_poll();
    return g_head != g_tail;
}

int keyboard_try_getc() {
    keyboard_poll();
    if (g_head == g_tail) {
        return -1;
    }
    const U8 ch = g_ring[g_tail].ch;
    g_tail = (g_tail + 1) % kRingCapacity;
    return static_cast<int>(ch);
}

void keyboard_push_hid(const U8* report, U32 length) {
    if (report == nullptr || length < 8) {
        return;
    }

    const U8 modifiers = report[0];
    const bool shift = (modifiers & 0x22) != 0;
    const bool caps = false;  // HID LED/caps state is not tracked here yet.
    const bool ctrl = (modifiers & 0x11) != 0;

    U8 current[6];
    for (U32 index = 0; index < 6; ++index) {
        current[index] = report[2 + index];
    }

    for (U32 index = 0; index < 6; ++index) {
        const U8 usage = current[index];
        if (usage == 0 || hid_previous_contains(usage)) {
            continue;
        }
        const bool shifted = shift != (caps && hid_is_letter(usage));
        char ch = hid_usage_to_ascii(usage, shifted);
        if (ctrl && ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 1);
        }
        if (ch == 0) {
            continue;
        }
        ring_push(static_cast<U8>(ch), kSourceHid);
        debug_key("xhci", ch);
    }

    for (U32 index = 0; index < 6; ++index) {
        g_hid_previous[index] = current[index];
    }
}
