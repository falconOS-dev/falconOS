#include "nvme.h"
#include "block.h"
#include "io.h"
#include "lib.h"
#include "paging.h"
#include "pci.h"
#include "pmm.h"

namespace {
constexpr U32 kQueueSize = 16;
constexpr U32 kAdminQid = 0;
constexpr U32 kIoQid = 1;
constexpr U32 kNvmePageSize = 4096;

constexpr U32 kRegCap = 0x00;
constexpr U32 kRegIntmc = 0x10;
constexpr U32 kRegCc = 0x14;
constexpr U32 kRegCsts = 0x1C;
constexpr U32 kRegAqa = 0x24;
constexpr U32 kRegAsq = 0x28;
constexpr U32 kRegAcq = 0x30;

constexpr U32 kCcEn = 1u << 0;
constexpr U32 kCcCssNvm = 0u << 4;
constexpr U32 kCcMps4k = 0u << 7;
constexpr U32 kCcAmsRr = 0u << 11;
constexpr U32 kCcIosqes = 6u << 16;  // 64-byte submissions
constexpr U32 kCcIocqes = 4u << 20;  // 16-byte completions

constexpr U32 kCstsRdy = 1u << 0;
constexpr U32 kCstsCfs = 1u << 1;

constexpr U8 kAdminCreateSq = 0x01;
constexpr U8 kAdminCreateCq = 0x05;
constexpr U8 kAdminIdentify = 0x06;
constexpr U8 kIoWrite = 0x01;
constexpr U8 kIoRead = 0x02;

struct __attribute__((packed)) NvmeSqe {
    U8 opcode;
    U8 flags;
    U16 cid;
    U32 nsid;
    U64 reserved0;
    U64 mptr;
    U64 prp1;
    U64 prp2;
    U32 cdw10;
    U32 cdw11;
    U32 cdw12;
    U32 cdw13;
    U32 cdw14;
    U32 cdw15;
};

struct __attribute__((packed)) NvmeCqe {
    U32 result;
    U32 reserved;
    U16 sq_head;
    U16 sq_id;
    U16 cid;
    U16 status;  // bit 0 phase; bits 15:1 status
};

static_assert(sizeof(NvmeSqe) == 64, "NVMe SQE size");
static_assert(sizeof(NvmeCqe) == 16, "NVMe CQE size");

struct NvmeQueue {
    U32 id;
    U32 size;
    U32 sq_tail;
    U32 cq_tail;
    U8 cq_phase;
    U32 sq_doorbell;
    U32 cq_doorbell;
    U64 sq_phys;
    U64 cq_phys;
    NvmeSqe* sq;
    NvmeCqe* cq;
};

U64 g_mmio = 0;
U32 g_doorbell_stride = 4;
U32 g_cid = 0;
bool g_ready = false;

BlockDevice g_block;

NvmeQueue g_admin;
NvmeQueue g_io;

U8* g_identify;   // 4 KiB page
U8* g_io_buffer;  // 4 KiB page

U32 read32(U32 offset) {
    return *reinterpret_cast<volatile U32*>(g_mmio + offset);
}

void write32(U32 offset, U32 value) {
    *reinterpret_cast<volatile U32*>(g_mmio + offset) = value;
}

U64 read64(U32 offset) {
    const U32 low = read32(offset);
    const U32 high = read32(offset + 4);
    return (static_cast<U64>(high) << 32) | low;
}

void write64(U32 offset, U64 value) {
    write32(offset, static_cast<U32>(value & 0xFFFFFFFFULL));
    write32(offset + 4, static_cast<U32>(value >> 32));
}

void barrier() { __asm__ volatile("mfence" ::: "memory"); }

bool spin_until_csts(U32 mask, bool set, U32 spins = 5000000) {
    for (U32 index = 0; index < spins; ++index) {
        const U32 status = read32(kRegCsts);
        if ((status & kCstsCfs) != 0) return false;
        if (((status & mask) != 0) == set) return true;
        __asm__ volatile("pause" ::: "memory");
    }
    return false;
}

U64 alloc_page_zero() {
    const U64 page = pmm_alloc_page();
    if (page != 0 && page < 0x100000000ULL) {
        memset(reinterpret_cast<void*>(page), 0, kNvmePageSize);
    } else if (page != 0) {
        pmm_free_page(page);
        return 0;
    }
    return page;
}

void queue_setup(NvmeQueue& queue, U32 id, U32 sq_doorbell,
                 U32 cq_doorbell) {
    memset(&queue, 0, sizeof(queue));
    queue.id = id;
    queue.size = kQueueSize;
    queue.cq_phase = 1;
    queue.sq_doorbell = sq_doorbell;
    queue.cq_doorbell = cq_doorbell;
    queue.sq_phys = alloc_page_zero();
    queue.cq_phys = alloc_page_zero();
    queue.sq = reinterpret_cast<NvmeSqe*>(queue.sq_phys);
    queue.cq = reinterpret_cast<NvmeCqe*>(queue.cq_phys);
}

bool queue_valid(const NvmeQueue& queue) {
    return queue.sq != nullptr && queue.cq != nullptr &&
           queue.sq_phys < 0x100000000ULL && queue.cq_phys < 0x100000000ULL;
}

bool submit_sync(NvmeQueue& queue, NvmeSqe& command) {
    if (!queue_valid(queue)) return false;

    command.cid = static_cast<U16>(g_cid++ & 0xFFFF);
    memset(&queue.sq[queue.sq_tail], 0, sizeof(NvmeSqe));
    queue.sq[queue.sq_tail] = command;
    barrier();
    queue.sq_tail = (queue.sq_tail + 1) % queue.size;
    write32(queue.sq_doorbell, queue.sq_tail);

    const U32 spins_limit = 20000000;
    U32 spins = 0;
    for (;;) {
        volatile NvmeCqe* completion = &queue.cq[queue.cq_tail];
        const U16 raw_status = completion->status;
        if ((raw_status & 1u) == queue.cq_phase) {
            const bool match_cid = completion->cid == command.cid;
            const bool match_sqid = completion->sq_id == queue.id;
            const U32 status_code = static_cast<U32>(raw_status >> 1);
            const bool ok = match_cid && match_sqid && status_code == 0;
            queue.cq_tail = (queue.cq_tail + 1) % queue.size;
            if (queue.cq_tail == 0) queue.cq_phase ^= 1;
            write32(queue.cq_doorbell, queue.cq_tail);
            if (match_cid && match_sqid) {
                if (!ok) {
                    serial_write("nvme: completion error status=");
                    serial_write_hex(status_code);
                    serial_write(" cid=");
                    serial_write_dec(command.cid);
                    serial_write("\n");
                }
                return ok;
            }
        }
        if (++spins > spins_limit) {
            serial_write("nvme: timeout waiting for completion\n");
            return false;
        }
        __asm__ volatile("pause" ::: "memory");
    }
}

bool admin(U8 opcode, U32 nsid, U64 prp1, U32 cdw10, U32 cdw11 = 0,
           U32 cdw12 = 0) {
    NvmeSqe command;
    memset(&command, 0, sizeof(command));
    command.opcode = opcode;
    command.nsid = nsid;
    command.prp1 = prp1;
    command.cdw10 = cdw10;
    command.cdw11 = cdw11;
    command.cdw12 = cdw12;
    return submit_sync(g_admin, command);
}

bool io(U8 opcode, U64 lba, U64 prp1, U32 count_minus_one) {
    NvmeSqe command;
    memset(&command, 0, sizeof(command));
    command.opcode = opcode;
    command.nsid = 1;
    command.prp1 = prp1;
    command.cdw10 = static_cast<U32>(lba & 0xFFFFFFFFULL);
    command.cdw11 = static_cast<U32>(lba >> 32);
    command.cdw12 = count_minus_one;
    return submit_sync(g_io, command);
}

bool nvme_read_sector(BlockDevice* /*device*/, U64 lba, void* buffer) {
    if (!g_ready || buffer == nullptr || lba >= g_block.sector_count)
        return false;
    // Single-sector reads; stage through a 4 KiB aligned page, then copy.
    if (!io(kIoRead, lba, reinterpret_cast<U64>(g_io_buffer), 0)) return false;
    memcpy(buffer, g_io_buffer, g_block.sector_size);
    return true;
}

bool nvme_write_sector(BlockDevice* /*device*/, U64 lba, const void* buffer) {
    if (!g_ready || buffer == nullptr || lba >= g_block.sector_count)
        return false;
    memset(g_io_buffer, 0, kNvmePageSize);
    memcpy(g_io_buffer, buffer, g_block.sector_size);
    barrier();
    return io(kIoWrite, lba, reinterpret_cast<U64>(g_io_buffer), 0);
}
}  // namespace

bool nvme_present() { return g_ready; }
U32 nvme_namespace_id() { return g_ready ? 1 : 0; }
U32 nvme_lba_size() { return g_ready ? g_block.sector_size : 0; }
U64 nvme_sector_count() { return g_ready ? g_block.sector_count : 0; }

bool nvme_init() {
    PciAddress address;
    if (!pci_find_class(0x01, 0x08, 0x02, &address)) {
        if (!pci_find(0x1B36, 0x0010, &address)) return false;  // QEMU NVMe
    }

    bool is_io = false;
    const U64 bar = pci_bar_address(address, 0, &is_io);
    if (is_io || bar == 0) {
        serial_write("nvme: BAR0 not usable MMIO\n");
        return false;
    }
    pci_enable_bus_master(address);

    U64 mmio = bar;
    if (bar < 0x100000000ULL) {
        paging_mark_uncached(bar);
    } else {
        mmio = paging_map_mmio(bar, 0x10000);
        if (mmio == 0) {
            serial_write("nvme: cannot map MMIO BAR\n");
            return false;
        }
    }
    g_mmio = mmio;

    // Reset controller.
    U32 cc = read32(kRegCc);
    if ((cc & kCcEn) != 0) {
        write32(kRegCc, cc & ~kCcEn);
        if (!spin_until_csts(kCstsRdy, false)) {
            serial_write("nvme: reset timeout\n");
            return false;
        }
    }

    const U64 cap = read64(kRegCap);
    const U32 dstrd = static_cast<U32>((cap >> 32) & 0xF);
    g_doorbell_stride = 4u << dstrd;
    const U32 doorbell_base = 0x1000;

    const U32 admin_sq_doorbell = doorbell_base + 0 * g_doorbell_stride;
    const U32 admin_cq_doorbell = doorbell_base + 1 * g_doorbell_stride;
    const U32 io_sq_doorbell =
        doorbell_base + (2 * kIoQid) * g_doorbell_stride;
    const U32 io_cq_doorbell =
        doorbell_base + (2 * kIoQid + 1) * g_doorbell_stride;

    queue_setup(g_admin, kAdminQid, admin_sq_doorbell, admin_cq_doorbell);
    if (!queue_valid(g_admin)) return false;

    write32(kRegIntmc, 0xFFFFFFFF);  // mask interrupts; polling
    write32(kRegAqa, ((kQueueSize - 1) << 16) | (kQueueSize - 1));
    write64(kRegAsq, g_admin.sq_phys);
    write64(kRegAcq, g_admin.cq_phys);

    cc = kCcEn | kCcCssNvm | kCcMps4k | kCcAmsRr | kCcIosqes | kCcIocqes;
    write32(kRegCc, cc);
    if (!spin_until_csts(kCstsRdy, true)) {
        serial_write("nvme: ready timeout\n");
        return false;
    }

    g_identify = reinterpret_cast<U8*>(alloc_page_zero());
    g_io_buffer = reinterpret_cast<U8*>(alloc_page_zero());
    if (g_identify == nullptr || g_io_buffer == nullptr) return false;

    // Identify controller (sanity), then namespace.
    if (!admin(kAdminIdentify, 0, reinterpret_cast<U64>(g_identify), 1,
               0, 0)) {
        serial_write("nvme: identify controller failed\n");
        return false;
    }
    memset(g_identify, 0, kNvmePageSize);
    if (!admin(kAdminIdentify, 1, reinterpret_cast<U64>(g_identify), 0,
               0, 0)) {
        serial_write("nvme: identify namespace failed\n");
        return false;
    }

    U64 namespace_sectors = 0;
    memcpy(&namespace_sectors, g_identify + 0, 8);  // NSZE
    if (namespace_sectors == 0) {
        serial_write("nvme: no active namespace\n");
        return false;
    }

    const U8 flbas = g_identify[26];  // formatted LBA size index
    U32 lba_size = 512;
    const U32 format_offset = 128 + static_cast<U32>(flbas & 0x0F) * 4;
    if (format_offset + 4 <= kNvmePageSize) {
        const U8 data_size_exp = g_identify[format_offset + 2];
        if (data_size_exp != 0 && data_size_exp < 32)
            lba_size = 1u << data_size_exp;
    }

    // Create + start IO completion and submission queues.
    queue_setup(g_io, kIoQid, io_sq_doorbell, io_cq_doorbell);
    if (!queue_valid(g_io)) return false;

    if (!admin(kAdminCreateCq, 0, g_io.cq_phys,
               ((kQueueSize - 1) << 16) | kIoQid, 1 /*PC*/)) {
        serial_write("nvme: create CQ failed\n");
        return false;
    }
    if (!admin(kAdminCreateSq, 0, g_io.sq_phys,
               ((kQueueSize - 1) << 16) | kIoQid,
               (kIoQid << 16) | 1 /*CQID + PC*/)) {
        serial_write("nvme: create SQ failed\n");
        return false;
    }

    // Block device registration.
    memset(&g_block, 0, sizeof(g_block));
    const char name[] = "nvme0";
    memcpy(g_block.name, name, sizeof(name));
    g_block.sector_size = lba_size;
    g_block.sector_count = namespace_sectors;
    g_block.read_only = false;
    g_block.context = nullptr;
    g_block.read_sector = nvme_read_sector;
    g_block.write_sector = nvme_write_sector;

    if (lba_size != 512 && lba_size != 4096) {
        serial_write("nvme: unsupported LBA size\n");
        return false;
    }
    if (namespace_sectors == 0) return false;
    if (!block_register(&g_block)) return false;

    g_ready = true;
    return true;
}
