#include "panic.h"
#include "io.h"

namespace {
[[noreturn]] void halt_forever() {
    for (;;) {
        cpu_halt();
    }
}
}  // namespace

void panic(const char* message) {
    serial_write("falconOS: KERNEL PANIC: ");
    serial_write(message);
    serial_write("\n");
    halt_forever();
}

void panic_hex(const char* message, U64 value) {
    serial_write("falconOS: KERNEL PANIC: ");
    serial_write(message);
    serial_write(" ");
    serial_write_hex(value);
    serial_write("\n");
    halt_forever();
}
