// Test stand-in for \EFI\Microsoft\Boot\bootmgfw.efi.  It is NOT Windows.
// It proves the falconOS boot menu can chainload another EFI boot manager:
// it reports which device it was started from, then halts like a boot
// manager that never returns.

#include "io.h"
#include "uefi.h"

extern "C" EFI_STATUS EFIAPI efi_main(EFI_HANDLE image_handle,
                                      EFI_SYSTEM_TABLE* system_table) {
    serial_init();
    serial_write("FAKEWIN: bootmgfw.efi started\n");

    EFI_LOADED_IMAGE_PROTOCOL* loaded_image = nullptr;
    const EFI_STATUS status = system_table->BootServices->HandleProtocol(
        image_handle,
        const_cast<EFI_GUID*>(&EFI_LOADED_IMAGE_PROTOCOL_GUID),
        reinterpret_cast<void**>(&loaded_image));
    if (!efi_error(status) && loaded_image != nullptr &&
        loaded_image->DeviceHandle != nullptr) {
        serial_write("FAKEWIN: loaded with a device handle\n");
    } else {
        serial_write("FAKEWIN: NO device handle\n");
    }

    for (;;) {
        cpu_halt();
    }
}
