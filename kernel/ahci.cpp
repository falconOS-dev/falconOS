#include "ahci.h"
#include "block.h"
#include "io.h"
#include "lib.h"
#include "paging.h"
#include "pci.h"
#include "pmm.h"

namespace {
constexpr U32 kSectorSize = 512;

// HBA registers
constexpr U32 kRegGhc = 0x04;
constexpr U32 kRegIs = 0x08;
constexpr U32 kRegPi = 0x0C;

constexpr U32 kGhcAe = 1u << 31;
constexpr U32 kGhcHr = 1u << 0;

// Port registers (relative to port base)
constexpr U32 kPxClb = 0x00;
constexpr U32 kPxClbu = 0x04;
constexpr U32 kPxFb = 0x08;
constexpr U32 kPxFbu = 0x0C;
constexpr U32 kPxIs = 0x10;
constexpr U32 kPxIe = 0x14;
constexpr U32 kPxCmd = 0x18;
constexpr U32 kPxTfd = 0x20;
constexpr U32 kPxSig = 0x24;
constexpr U32 kPxSsts = 0x28;
constexpr U32 kPxSerr = 0x30;
constexpr U32 kPxCi = 0x38;

constexpr U32 kCmdSt = 1u << 0;
constexpr U32 kCmdFre = 1u << 4;
constexpr U32 kCmdFr = 1u << 14;   // FR
constexpr U32 kCmdCr = 1u << 15;   // CR

constexpr U32 kTfdBsy = 1u << 7;
constexpr U32 kTfdDrq = 1u << 3;
constexpr U32 kTfdErr = 1u << 0;

constexpr U32 kIsTfes = 1u << 30;

constexpr U8 kFisRegH2D = 0x27;
constexpr U8 kCmdIdentify = 0xEC;
constexpr U8 kCmdReadDmaExt = 0x25;
constexpr U8 kCmdWriteDmaExt = 0x35;

constexpr U16 kCmdHeaderCfl5 = 5;      // command FIS length in dwords
constexpr U16 kCmdHeaderWrite = 1 << 6;

struct __attribute__((packed)) AhciCommandHeader {
    U16 options;      // CFL + W + P...
    U16 prdtl;        // PRDT entries
    U32 prdbc;        // bytes transferred
    U32 ctba;         // command table base
    U32 ctbau;        // command table base upper
    U32 reserved[4];
};

struct __attribute__((packed)) AhciCommandTable {
    U8 cfis[64];
    U8 acmd[16];
    U8 reserved[48];
    U32 prdt[4];      // one PRDT entry
};

static_assert(sizeof(AhciCommandHeader) == 32, "AHCI command header size");
static_assert(sizeof(AhciCommandTable) == 144, "AHCI command table size");

U64 g_hba = 0;             // mapped HBA base (virtual)
U32 g_port_base = 0;       // port register offset
bool g_ready = false;

U64 g_clb_phys = 0;
U64 g_fb_phys = 0;
U64 g_ct_phys = 0;
U64 g_io_buffer_phys = 0;
U64 g_identify_phys = 0;

BlockDevice g_block;

U32 hba_read(U32 offset) {
    return *reinterpret_cast<volatile U32*>(g_hba + offset);
}

void hba_write(U32 offset, U32 value) {
    *reinterpret_cast<volatile U32*>(g_hba + offset) = value;
}

U32 port_read(U32 offset) { return hba_read(g_port_base + offset); }
void port_write(U32 offset, U32 value) {
    hba_write(g_port_base + offset, value);
}

void barrier() { __asm__ volatile("mfence" ::: "memory"); }

U64 alloc_page_zero() {
    const U64 page = pmm_alloc_page();
    if (page != 0 && page < 0x100000000ULL) {
        memset(reinterpret_cast<void*>(page), 0, 4096);
    } else if (page != 0) {
        pmm_free_page(page);
        return 0;
    }
    return page;
}

bool spin_clear(U32 offset, U32 mask, U32 spins = 1000000) {
    for (U32 i = 0; i < spins; ++i) {
        if ((port_read(offset) & mask) == 0) return true;
        __asm__ volatile("pause" ::: "memory");
    }
    return false;
}

bool hba_spin_clear(U32 offset, U32 mask, U32 spins = 1000000) {
    for (U32 i = 0; i < spins; ++i) {
        if ((hba_read(offset) & mask) == 0) return true;
        __asm__ volatile("pause" ::: "memory");
    }
    return false;
}

void port_stop() {
    U32 cmd = port_read(kPxCmd);
    cmd &= ~(kCmdSt | kCmdFre);
    port_write(kPxCmd, cmd);
    spin_clear(kPxCmd, kCmdCr);
    spin_clear(kPxCmd, kCmdFr);
}

void port_start() {
    spin_clear(kPxCmd, kCmdCr);
    U32 cmd = port_read(kPxCmd);
    cmd |= kCmdFre;
    port_write(kPxCmd, cmd);
    cmd = port_read(kPxCmd);
    cmd |= kCmdSt;
    port_write(kPxCmd, cmd);
}

bool issue_command(U8 command, bool write, U64 lba, U32 count,
                   U64 buffer_phys, bool identify = false) {
    auto* header = reinterpret_cast<AhciCommandHeader*>(g_clb_phys);
    auto* table = reinterpret_cast<AhciCommandTable*>(g_ct_phys);

    memset(header, 0, sizeof(AhciCommandHeader));
    memset(table, 0, sizeof(AhciCommandTable));

    header->options = kCmdHeaderCfl5 | (write ? kCmdHeaderWrite : 0);
    header->prdtl = buffer_phys != 0 ? 1 : 0;
    header->ctba = static_cast<U32>(g_ct_phys & 0xFFFFFFFFULL);
    header->ctbau = static_cast<U32>(g_ct_phys >> 32);

    U8* fis = table->cfis;
    fis[0] = kFisRegH2D;
    fis[1] = 0x80;  // command (not control)
    fis[2] = command;
    fis[3] = 0;     // feature low

    if (!identify) {
        fis[4] = static_cast<U8>(lba & 0xFF);
        fis[5] = static_cast<U8>((lba >> 8) & 0xFF);
        fis[6] = static_cast<U8>((lba >> 16) & 0xFF);
        fis[7] = 0x40;  // LBA mode
        fis[8] = static_cast<U8>((lba >> 24) & 0xFF);
        fis[9] = static_cast<U8>((lba >> 32) & 0xFF);
        fis[10] = static_cast<U8>((lba >> 40) & 0xFF);
        fis[11] = 0;    // feature high
        fis[12] = static_cast<U8>(count & 0xFF);
        fis[13] = static_cast<U8>((count >> 8) & 0xFF);
    } else {
        fis[7] = 0;
    }

    if (buffer_phys != 0) {
        table->prdt[0] = static_cast<U32>(buffer_phys & 0xFFFFFFFFULL);
        table->prdt[1] = static_cast<U32>(buffer_phys >> 32);
        table->prdt[2] = 0;
        // DBC: bytes - 1.  IDENTIFY DEVICE transfers one 512-byte sector.
        table->prdt[3] = (identify ? kSectorSize : count * kSectorSize) - 1;
    }

    // Ensure busy clear before issuing.
    if (!spin_clear(kPxTfd, kTfdBsy | kTfdDrq)) return false;

    port_write(kPxSerr, 0xFFFFFFFF);
    port_write(kPxIs, 0xFFFFFFFF);
    barrier();
    port_write(kPxCi, 1);

    for (U32 spins = 0;; ++spins) {
        if ((port_read(kPxCi) & 1u) == 0) break;
        if (spins > 2000000) return false;
        if ((port_read(kPxIs) & kIsTfes) != 0) return false;
        __asm__ volatile("pause" ::: "memory");
    }

    if ((port_read(kPxTfd) & kTfdErr) != 0) return false;
    if ((port_read(kPxIs) & kIsTfes) != 0) return false;
    return true;
}

bool read_sector(BlockDevice* /*device*/, U64 lba, void* buffer) {
    if (!g_ready || buffer == nullptr || lba >= g_block.sector_count)
        return false;
    memset(reinterpret_cast<void*>(g_io_buffer_phys), 0, kSectorSize);
    if (!issue_command(kCmdReadDmaExt, false, lba, 1, g_io_buffer_phys))
        return false;
    memcpy(buffer, reinterpret_cast<void*>(g_io_buffer_phys), kSectorSize);
    return true;
}

bool write_sector(BlockDevice* /*device*/, U64 lba, const void* buffer) {
    if (!g_ready || buffer == nullptr || lba >= g_block.sector_count)
        return false;
    memcpy(reinterpret_cast<void*>(g_io_buffer_phys), buffer, kSectorSize);
    barrier();
    return issue_command(kCmdWriteDmaExt, true, lba, 1, g_io_buffer_phys);
}
}  // namespace

bool ahci_present() { return g_ready; }

bool ahci_init() {
    PciAddress address;
    bool found = pci_find_class(0x01, 0x06, 0x01, &address);  // AHCI
    if (!found) found = pci_find(0x1B36, 0x0006, &address);   // QEMU AHCI
    if (!found) return false;

    bool is_io = false;
    const U64 bar = pci_bar_address(address, 5, &is_io);  // ABAR BAR5
    if (is_io || bar == 0) {
        serial_write("ahci: BAR5 not usable MMIO\n");
        return false;
    }
    if (bar < 0x100000000ULL) {
        paging_mark_uncached(bar);
        g_hba = bar;
    } else {
        g_hba = paging_map_mmio(bar, 0x2000);
        if (g_hba == 0) return false;
    }
    pci_enable_bus_master(address);

    // Reset HBA.
    U32 ghc = hba_read(kRegGhc);
    hba_write(kRegGhc, ghc | kGhcAe);
    hba_write(kRegGhc, hba_read(kRegGhc) | kGhcHr);
    if (!hba_spin_clear(kRegGhc, kGhcHr)) return false;
    hba_write(kRegGhc, hba_read(kRegGhc) | kGhcAe);
    hba_write(kRegIs, 0xFFFFFFFF);

    const U32 ports_implemented = hba_read(kRegPi);
    if (ports_implemented == 0) return false;

    // Find first ready SATA disk port.
    U32 chosen_port = 32;
    for (U32 port = 0; port < 32; ++port) {
        if ((ports_implemented & (1u << port)) == 0) continue;
        const U32 port_base = 0x100 + port * 0x80;
        U32 saved_port_base = g_port_base;
        g_port_base = port_base;
        const U32 ssts = port_read(kPxSsts);
        const U32 det = ssts & 0x0F;
        const U32 ipm = (ssts >> 8) & 0x0F;
        const U32 sig = port_read(kPxSig);
        if (det == 3 && ipm == 1 && sig == 0x00000101) {
            chosen_port = port;
            break;
        }
        g_port_base = saved_port_base;
    }
    if (chosen_port == 32) {
        // second pass: any connected SATA port, not just matching sig
        for (U32 port = 0; port < 32; ++port) {
            if ((ports_implemented & (1u << port)) == 0) continue;
            g_port_base = 0x100 + port * 0x80;
            const U32 ssts = port_read(kPxSsts);
            if ((ssts & 0x0F) == 3) { chosen_port = port; break; }
        }
    }
    if (chosen_port == 32) return false;

    g_port_base = 0x100 + chosen_port * 0x80;

    g_clb_phys = alloc_page_zero();
    g_fb_phys = alloc_page_zero();
    g_ct_phys = alloc_page_zero();
    g_io_buffer_phys = alloc_page_zero();
    g_identify_phys = alloc_page_zero();
    if (g_clb_phys == 0 || g_fb_phys == 0 || g_ct_phys == 0 ||
        g_io_buffer_phys == 0 || g_identify_phys == 0)
        return false;

    port_stop();
    port_write(kPxClb, static_cast<U32>(g_clb_phys & 0xFFFFFFFFULL));
    port_write(kPxClbu, static_cast<U32>(g_clb_phys >> 32));
    port_write(kPxFb, static_cast<U32>(g_fb_phys & 0xFFFFFFFFULL));
    port_write(kPxFbu, static_cast<U32>(g_fb_phys >> 32));
    port_write(kPxSerr, 0xFFFFFFFF);
    port_write(kPxIs, 0xFFFFFFFF);
    port_write(kPxIe, 0);  // polling
    port_start();

    // Point command header 0 at our command table (issue_command re-sets it,
    // but initialize anyway).
    auto* header = reinterpret_cast<AhciCommandHeader*>(g_clb_phys);
    memset(header, 0, sizeof(AhciCommandHeader) * 32);

    // IDENTIFY DEVICE
    if (!issue_command(kCmdIdentify, false, 0, 0, g_identify_phys,
                       true)) {
        serial_write("ahci: IDENTIFY failed\n");
        return false;
    }

    const auto* identify = reinterpret_cast<const U16*>(g_identify_phys);
    U64 capacity_28 = (static_cast<U64>(identify[61]) << 16) | identify[60];
    U64 capacity_48 =
        (static_cast<U64>(identify[103]) << 48) |
        (static_cast<U64>(identify[102]) << 32) |
        (static_cast<U64>(identify[101]) << 16) |
        static_cast<U64>(identify[100]);
    U64 sector_count = capacity_48 != 0 ? capacity_48
                                        : (capacity_28 != 0 ? capacity_28 : 0);
    if (sector_count == 0) {
        serial_write("ahci: no capacity reported\n");
        return false;
    }

    memset(&g_block, 0, sizeof(g_block));
    const char name[] = "ahci0";
    memcpy(g_block.name, name, sizeof(name));
    g_block.sector_size = kSectorSize;
    g_block.sector_count = sector_count;
    g_block.read_only = false;
    g_block.context = nullptr;
    g_block.read_sector = read_sector;
    g_block.write_sector = write_sector;

    if (!block_register(&g_block)) return false;
    g_ready = true;
    return true;
}
