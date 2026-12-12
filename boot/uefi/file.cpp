#include "bootloader.h"
#include "io.h"

bool falcon_read_file(EFI_BOOT_SERVICES* boot_services, EFI_HANDLE device,
                      const CHAR16* path, void** data, UINTN* size) {
    if (boot_services == nullptr || device == nullptr || path == nullptr ||
        data == nullptr || size == nullptr) {
        return false;
    }

    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* file_system = nullptr;
    EFI_STATUS status = boot_services->HandleProtocol(
        device,
        const_cast<EFI_GUID*>(&EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID),
        reinterpret_cast<void**>(&file_system));
    if (efi_error(status) || file_system == nullptr) {
        falcon_print("falconOS: no SimpleFileSystem on boot device\n");
        return false;
    }

    EFI_FILE_PROTOCOL* root = nullptr;
    status = file_system->OpenVolume(file_system, &root);
    if (efi_error(status) || root == nullptr) {
        falcon_print("falconOS: OpenVolume failed\n");
        return false;
    }

    EFI_FILE_PROTOCOL* file = nullptr;
    status = root->Open(root, &file, const_cast<CHAR16*>(path),
                        EFI_FILE_MODE_READ, 0);
    root->Close(root);
    if (efi_error(status) || file == nullptr) {
        falcon_print("falconOS: kernel file not found\n");
        return false;
    }

    constexpr UINTN kMaxKernelSize = 16 * 1024 * 1024;
    void* buffer = nullptr;
    status = boot_services->AllocatePool(EfiLoaderData, kMaxKernelSize, &buffer);
    if (efi_error(status) || buffer == nullptr) {
        file->Close(file);
        falcon_print("falconOS: kernel buffer allocation failed\n");
        return false;
    }

    UINTN buffer_size = kMaxKernelSize;
    status = file->Read(file, &buffer_size, buffer);
    file->Close(file);
    if (efi_error(status)) {
        boot_services->FreePool(buffer);
        falcon_print("falconOS: kernel read failed\n");
        return false;
    }

    *data = buffer;
    *size = buffer_size;
    return true;
}

bool falcon_file_exists(EFI_BOOT_SERVICES* boot_services, EFI_HANDLE device,
                        const CHAR16* path) {
    if (boot_services == nullptr || device == nullptr || path == nullptr) {
        return false;
    }

    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL* file_system = nullptr;
    EFI_STATUS status = boot_services->HandleProtocol(
        device,
        const_cast<EFI_GUID*>(&EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID),
        reinterpret_cast<void**>(&file_system));
    if (efi_error(status) || file_system == nullptr) return false;

    EFI_FILE_PROTOCOL* root = nullptr;
    status = file_system->OpenVolume(file_system, &root);
    if (efi_error(status) || root == nullptr) return false;

    EFI_FILE_PROTOCOL* file = nullptr;
    status = root->Open(root, &file, const_cast<CHAR16*>(path),
                        EFI_FILE_MODE_READ, 0);
    root->Close(root);
    if (efi_error(status) || file == nullptr) return false;
    file->Close(file);
    return true;
}
