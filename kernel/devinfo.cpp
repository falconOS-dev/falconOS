#include "devinfo.h"
#include "pci.h"
#include "rtw89.h"

namespace {
const char* class_name(U16 class_sub) {
    switch (class_sub) {
        case 0x0100: return "SCSI storage";
        case 0x0106: return "SATA controller";
        case 0x0108: return "NVMe controller";
        case 0x0200: return "Ethernet";
        case 0x0280: return "Network (Wi-Fi?)";
        case 0x0300: return "VGA display";
        case 0x0380: return "Display";
        case 0x0403: return "Audio";
        case 0x0600: return "Host bridge";
        case 0x0601: return "ISA bridge";
        case 0x0604: return "PCI bridge";
        case 0x0c03: return "USB controller";
        case 0x0c05: return "SMBus";
        case 0x0780: return "Communications";
        case 0x1180: return "Signal processing";
        default: return "";
    }
}

const char* vendor_name(U16 vendor) {
    switch (vendor) {
        case 0x8086: return "Intel";
        case 0x10EC: return "Realtek";
        case 0x10DE: return "NVIDIA";
        case 0x1002: return "AMD/ATI";
        case 0x1022: return "AMD";
        case 0x144D: return "Samsung";
        case 0x14C3: return "MediaTek";
        case 0x168C: return "Qualcomm Atheros";
        case 0x17CB: return "Qualcomm";
        case 0x1B36: return "QEMU";
        case 0x1AF4: return "virtio";
        default: return "";
    }
}

void list_pci(TextBuf& out) {
    out.str("PCI devices: ");
    out.dec(pci_device_count());
    out.ch('\n');
    for (U32 index = 0;; ++index) {
        PciAddress address;
        U16 vendor = 0;
        U16 device = 0;
        if (!pci_device_at(index, &address, &vendor, &device)) break;

        const U16 class_sub =
            static_cast<U16>(pci_read16(address, 0x0A));  // class:subclass
        out.hex(address.bus, 2);
        out.ch(':');
        out.hex(address.device, 2);
        out.ch('.');
        out.dec(address.function);
        out.ch(' ');
        out.hex(vendor, 4);
        out.ch(':');
        out.hex(device, 4);
        out.ch(' ');
        out.hex(class_sub, 4);
        out.ch(' ');
        const char* vendor_text = vendor_name(vendor);
        out.str(vendor_text);
        if (vendor_text[0] != '\0') out.ch(' ');
        out.str(class_name(class_sub));
        if (rtw89_is_supported_id(vendor, device)) out.str("  <- RTL8852BE");
        out.ch('\n');
    }
}
}  // namespace

void devinfo_report(U64 request, TextBuf& out) {
    switch (request & 0xFF) {
        case kDevInfoPci:
            list_pci(out);
            break;
        case kDevInfoWifi: {
            if ((request & 0x100) != 0) {
                PciAddress address;
                address.bus = static_cast<U8>((request >> 16) & 0xFF);
                address.device = static_cast<U8>((request >> 24) & 0x1F);
                address.function = static_cast<U8>((request >> 29) & 0x7);
                rtw89_report(out, &address);
            } else {
                rtw89_report(out, nullptr);
            }
            break;
        }
        case kDevInfoWifiOn:
            rtw89_power_command(true, out);
            break;
        case kDevInfoWifiOff:
            rtw89_power_command(false, out);
            break;
        case kDevInfoWifiDma:
            rtw89_dma_command(out);
            break;
        case kDevInfoWifiRings:
            rtw89_rings_command(out);
            break;
        case kDevInfoWifiFw:
            rtw89_fw_command(out);
            break;
        default:
            out.line("devinfo: unknown topic");
            break;
    }
}
