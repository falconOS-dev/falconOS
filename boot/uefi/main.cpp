#include "io.h"
#include "uefi.h"

namespace {
constexpr const char* kSerialMarker = "falconOS: M1 UEFI ISO boot OK\n";

void fail(const char* message) {
    serial_write("falconOS: FAIL: ");
    serial_write(message);
    serial_write("\n");
}

[[noreturn]] void halt_forever() {
    for (;;) {
        cpu_halt();
    }
}
}  // namespace

extern "C" EFI_STATUS EFIAPI efi_main(EFI_HANDLE image_handle,
                                      EFI_SYSTEM_TABLE* system_table) {
    (void)image_handle;

    serial_init();
    serial_write("falconOS: UEFI application entered\n");

    if (system_table == nullptr) {
        fail("null system table");
        halt_forever();
    }

    if (system_table->Hdr.Signature != EFI_SYSTEM_TABLE_SIGNATURE) {
        fail("bad system table signature");
        halt_forever();
    }

    if (system_table->ConOut == nullptr) {
        fail("no ConOut protocol");
        halt_forever();
    }

    system_table->ConOut->OutputString(
        system_table->ConOut,
        const_cast<CHAR16*>(u"falconOS milestone 1: UEFI ISO boot OK\r\n"));

    serial_write(kSerialMarker);

    if (system_table->RuntimeServices != nullptr) {
        system_table->RuntimeServices->ResetSystem(
            EfiResetShutdown, EFI_SUCCESS, 0, nullptr);
    }

    fail("ResetSystem returned");
    halt_forever();
}
