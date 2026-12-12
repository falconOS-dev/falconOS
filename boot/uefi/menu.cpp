#include "bootloader.h"
#include "io.h"

// Boot menu.  Everything here is read-only: it looks for another operating
// system's boot manager and starts it through the firmware.  It never writes
// to a disk and never touches another OS's files.

namespace {
constexpr UINTN kCountdownTenths = 100;  // 10 seconds
constexpr CHAR16 kWindowsPath[] = u"\\EFI\\Microsoft\\Boot\\bootmgfw.efi";

void console_out(EFI_SYSTEM_TABLE* system_table, const char* text) {
    if (system_table->ConOut == nullptr) {
        return;
    }
    CHAR16 buffer[160];
    UINTN length = 0;
    for (; *text != '\0' && length < 156; ++text) {
        if (*text == '\n') {
            buffer[length++] = u'\r';
        }
        buffer[length++] = static_cast<CHAR16>(static_cast<unsigned char>(*text));
    }
    buffer[length] = 0;
    system_table->ConOut->OutputString(system_table->ConOut, buffer);
}

void decimal(UINTN value, char* out) {
    char digits[20];
    UINTN count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);
    for (UINTN i = 0; i < count; ++i) {
        out[i] = digits[count - 1 - i];
    }
    out[count] = '\0';
}

// Builds "Windows Boot Manager" or "Windows Boot Manager #2".
void entry_label(UINTN index, UINTN windows_count, char* out) {
    if (index == 0) {
        const char label[] = "falconOS";
        for (UINTN i = 0; i <= sizeof(label) - 1; ++i) out[i] = label[i];
        return;
    }
    const char base[] = "Windows Boot Manager";
    UINTN length = 0;
    for (; base[length] != '\0'; ++length) out[length] = base[length];
    if (windows_count > 1) {
        out[length++] = ' ';
        out[length++] = '#';
        char number[20];
        decimal(index, number);
        for (UINTN i = 0; number[i] != '\0'; ++i) out[length++] = number[i];
    }
    out[length] = '\0';
}

void draw(EFI_SYSTEM_TABLE* system_table, UINTN windows_count, UINTN selected,
          bool timing, UINTN tenths) {
    if (system_table->ConOut != nullptr) {
        system_table->ConOut->ClearScreen(system_table->ConOut);
    }
    console_out(system_table, "falconOS boot menu\n\n");
    for (UINTN index = 0; index <= windows_count; ++index) {
        char label[48];
        entry_label(index, windows_count, label);
        console_out(system_table, index == selected ? "  > " : "    ");
        char number[20];
        decimal(index + 1, number);
        console_out(system_table, number);
        console_out(system_table, ". ");
        console_out(system_table, label);
        console_out(system_table, "\n");
    }
    console_out(system_table,
                "\nUp/Down + Enter, or press a number.\n");
    if (timing) {
        char seconds[20];
        decimal((tenths + 9) / 10, seconds);
        console_out(system_table, "Starting the first entry in ");
        console_out(system_table, seconds);
        console_out(system_table, " s. Press any key to stop.\n");
    }
}

bool node_is_end(const EFI_DEVICE_PATH_PROTOCOL* node) {
    return node->Type == 0x7F && node->SubType == 0xFF;
}

UINTN node_length(const EFI_DEVICE_PATH_PROTOCOL* node) {
    return static_cast<UINTN>(node->Length[0]) |
           (static_cast<UINTN>(node->Length[1]) << 8);
}
}  // namespace

UINTN falcon_find_windows(EFI_BOOT_SERVICES* boot_services,
                          EFI_HANDLE* devices, UINTN capacity) {
    EFI_HANDLE* handles = nullptr;
    UINTN count = 0;
    const EFI_STATUS status = boot_services->LocateHandleBuffer(
        EFI_LOCATE_BY_PROTOCOL,
        const_cast<EFI_GUID*>(&EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_GUID), nullptr,
        &count, &handles);
    if (efi_error(status) || handles == nullptr) {
        return 0;
    }

    UINTN found = 0;
    for (UINTN index = 0; index < count && found < capacity; ++index) {
        if (falcon_file_exists(boot_services, handles[index], kWindowsPath)) {
            devices[found++] = handles[index];
        }
    }
    boot_services->FreePool(handles);
    return found;
}

UINTN falcon_boot_menu(EFI_SYSTEM_TABLE* system_table, UINTN windows_count) {
    EFI_BOOT_SERVICES* boot_services = system_table->BootServices;
    // Waiting at a menu must not trip the firmware's boot watchdog.
    boot_services->SetWatchdogTimer(0, 0, 0, nullptr);

    falcon_print("falconOS: boot menu\n");
    for (UINTN index = 0; index <= windows_count; ++index) {
        char label[48];
        entry_label(index, windows_count, label);
        falcon_print("falconOS: menu entry: ");
        falcon_print(label);
        falcon_print("\n");
    }

    UINTN selected = 0;
    UINTN tenths = kCountdownTenths;
    bool timing = true;
    if (system_table->ConIn != nullptr) {
        system_table->ConIn->Reset(system_table->ConIn, false);
    }
    draw(system_table, windows_count, selected, timing, tenths);

    for (;;) {
        EFI_INPUT_KEY key = {};
        const bool have_key =
            system_table->ConIn != nullptr &&
            !efi_error(system_table->ConIn->ReadKeyStroke(system_table->ConIn,
                                                          &key));
        if (have_key) {
            timing = false;
            if (key.ScanCode == 1 && selected > 0) {          // Up
                --selected;
            } else if (key.ScanCode == 2 && selected < windows_count) {  // Down
                ++selected;
            } else if (key.UnicodeChar == u'\r' || key.UnicodeChar == u'\n') {
                break;
            } else if (key.UnicodeChar >= u'1' &&
                       key.UnicodeChar <= u'9' &&
                       static_cast<UINTN>(key.UnicodeChar - u'1') <=
                           windows_count) {
                selected = static_cast<UINTN>(key.UnicodeChar - u'1');
                break;
            }
            draw(system_table, windows_count, selected, timing, tenths);
            continue;
        }

        boot_services->Stall(100000);
        if (timing) {
            --tenths;
            if (tenths == 0) {
                break;
            }
            if (tenths % 10 == 0) {
                draw(system_table, windows_count, selected, timing, tenths);
            }
        }
    }

    falcon_print("falconOS: menu choice=");
    char number[20];
    decimal(selected, number);
    falcon_print(number);
    falcon_print("\n");
    return selected;
}

bool falcon_chainload_windows(EFI_SYSTEM_TABLE* system_table,
                              EFI_HANDLE image_handle, EFI_HANDLE device) {
    EFI_BOOT_SERVICES* boot_services = system_table->BootServices;

    EFI_DEVICE_PATH_PROTOCOL* device_path = nullptr;
    EFI_STATUS status = boot_services->HandleProtocol(
        device, const_cast<EFI_GUID*>(&EFI_DEVICE_PATH_PROTOCOL_GUID),
        reinterpret_cast<void**>(&device_path));
    if (efi_error(status) || device_path == nullptr) {
        falcon_print("falconOS: chainload: no device path\n");
        return false;
    }

    // Device path of the volume, minus its end node.
    UINTN prefix = 0;
    for (const auto* node = device_path; !node_is_end(node);) {
        const UINTN length = node_length(node);
        if (length < 4) {
            falcon_print("falconOS: chainload: bad device path\n");
            return false;
        }
        prefix += length;
        node = reinterpret_cast<const EFI_DEVICE_PATH_PROTOCOL*>(
            reinterpret_cast<const UINT8*>(node) + length);
    }

    UINTN path_chars = 0;
    while (kWindowsPath[path_chars] != 0) ++path_chars;
    const UINTN file_node = 4 + (path_chars + 1) * 2;

    UINT8* full = nullptr;
    status = boot_services->AllocatePool(EfiLoaderData, prefix + file_node + 4,
                                         reinterpret_cast<void**>(&full));
    if (efi_error(status) || full == nullptr) {
        falcon_print("falconOS: chainload: out of memory\n");
        return false;
    }
    for (UINTN i = 0; i < prefix; ++i) {
        full[i] = reinterpret_cast<const UINT8*>(device_path)[i];
    }
    UINT8* node = full + prefix;
    node[0] = 0x04;  // MEDIA_DEVICE_PATH
    node[1] = 0x04;  // MEDIA_FILEPATH_DP
    node[2] = static_cast<UINT8>(file_node & 0xFF);
    node[3] = static_cast<UINT8>(file_node >> 8);
    for (UINTN i = 0; i <= path_chars; ++i) {
        node[4 + i * 2] = static_cast<UINT8>(kWindowsPath[i] & 0xFF);
        node[5 + i * 2] = static_cast<UINT8>(kWindowsPath[i] >> 8);
    }
    UINT8* end = node + file_node;
    end[0] = 0x7F;
    end[1] = 0xFF;
    end[2] = 4;
    end[3] = 0;

    falcon_print("falconOS: chainloading Windows Boot Manager\n");
    EFI_HANDLE image = nullptr;
    status = boot_services->LoadImage(
        false, image_handle, reinterpret_cast<EFI_DEVICE_PATH_PROTOCOL*>(full),
        nullptr, 0, &image);
    boot_services->FreePool(full);
    if (efi_error(status) || image == nullptr) {
        falcon_print("falconOS: chainload: LoadImage failed\n");
        return false;
    }

    // Clear our menu so the next boot manager starts on a clean screen.
    if (system_table->ConOut != nullptr) {
        system_table->ConOut->ClearScreen(system_table->ConOut);
    }
    status = boot_services->StartImage(image, nullptr, nullptr);
    falcon_print("falconOS: chainload: Windows Boot Manager returned\n");
    (void)status;
    return false;
}
