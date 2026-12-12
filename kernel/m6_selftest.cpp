#include "block.h"
#include "ahci.h"
#include "heap.h"
#include "io.h"
#include "lib.h"
#include "m6_selftest.h"
#include "nvme.h"
#include "xhci.h"

namespace {
constexpr char kScratchMagic[] = "FALCON-M6-QEMU-SCRATCH-ONLY";
constexpr U64 kScratchMarkerLba = 2;

bool test_scratch_device(BlockDevice* device) {
    if (device == nullptr || device->sector_size > 4096) return false;
    if (device->sector_count < 4) return false;

    // Safety gate: only ever write media explicitly marked as scratch.  A
    // real disk cannot accidentally match this marker.  Never write sector 0;
    // the scratch test touches sector 1 only and restores it.
    U8 marker[512];
    if (!block_read(device, kScratchMarkerLba, marker)) return false;
    constexpr U32 magic_len = sizeof(kScratchMagic) - 1;
    if (memcmp(marker, kScratchMagic, magic_len) != 0) {
        serial_write("falconOS: M6 scratch refused (no scratch marker); read-only\n");
        return false;
    }

    const U32 size = device->sector_size;
    auto* original = static_cast<U8*>(kmalloc(size));
    auto* pattern = static_cast<U8*>(kmalloc(size));
    auto* readback = static_cast<U8*>(kmalloc(size));
    if (original == nullptr || pattern == nullptr || readback == nullptr)
        return false;

    const U64 lba = 1;  // scratch sector; never sector 0
    if (!block_read(device, lba, original)) { kfree(original); kfree(pattern); kfree(readback); return false; }

    for (U32 i = 0; i < size; ++i)
        pattern[i] = static_cast<U8>(0xA5 ^ (i & 0xFF));
    memset(readback, 0, size);

    bool ok = block_write(device, lba, pattern);
    if (ok) ok = block_read(device, lba, readback);
    if (ok) ok = memcmp(pattern, readback, size) == 0;
    // restore whatever was there (scratch media, but polite)
    if (ok || true) block_write(device, lba, original);

    kfree(original);
    kfree(pattern);
    kfree(readback);
    return ok;
}

void report_device(const char* marker, BlockDevice* device) {
    serial_write("falconOS: ");
    serial_write(marker);
    serial_write(" OK sector_size=");
    serial_write_dec(device != nullptr ? device->sector_size : 0);
    serial_write(" sectors=");
    serial_write_dec(device != nullptr ? device->sector_count : 0);
    serial_write("\n");
}
}  // namespace

void m6_storage_selftest() {
    bool nvme_ok = nvme_init();
    bool nvme_test = false;
    if (nvme_ok) {
        BlockDevice* device = block_find("nvme0");
        nvme_test = test_scratch_device(device);
        if (nvme_test) report_device("M6 nvme", device);
        else serial_write("falconOS: M6 FAIL nvme scratch read/write\n");
    } else {
        serial_write("falconOS: M6 FAIL no NVMe device\n");
    }

    bool ahci_ok = ahci_init();
    bool ahci_test = false;
    if (ahci_ok) {
        BlockDevice* device = block_find("ahci0");
        ahci_test = test_scratch_device(device);
        if (ahci_test) report_device("M6 ahci", device);
        else serial_write("falconOS: M6 FAIL ahci scratch read/write\n");
    } else {
        serial_write("falconOS: M6 FAIL no AHCI SATA device\n");
    }

    if (block_count() != 0) {
        serial_write("falconOS: M6 block OK devices=");
        serial_write_dec(block_count());
        serial_write("\n");
    } else {
        serial_write("falconOS: M6 FAIL no block devices\n");
    }

    if (nvme_test && ahci_test) serial_write("falconOS: M6 storage OK\n");
}

void m6_storage_probe() {
    // Live mode never writes.  Still bring up the controllers so the shell can
    // list devices; the installer keeps its scratch-marker gate.
    const bool nvme_ok = nvme_init();
    const bool ahci_ok = ahci_init();
    serial_write("falconOS: M6 live storage read-only nvme=");
    serial_write(nvme_ok ? "yes" : "no");
    serial_write(" ahci=");
    serial_write(ahci_ok ? "yes" : "no");
    serial_write(" devices=");
    serial_write_dec(block_count());
    serial_write("\n");
}

void m6_xhci_selftest() {
    if (!xhci_init()) {
        serial_write("falconOS: M6 FAIL no xHCI controller\n");
        return;
    }

    // The test harness injects key + mouse after `M6 xhci ready`.
    xhci_wait_keyboard_mouse(500);  // 5 seconds at 100 Hz PIT

    if (xhci_keyboard_seen()) serial_write("falconOS: M6 xhci keyboard OK\n");
    else serial_write("falconOS: M6 FAIL xhci keyboard\n");

    if (xhci_mouse_seen()) serial_write("falconOS: M6 xhci mouse OK\n");
    else serial_write("falconOS: M6 FAIL xhci mouse\n");

    if (xhci_keyboard_seen() && xhci_mouse_seen())
        serial_write("falconOS: M6 xhci OK\n");
}
