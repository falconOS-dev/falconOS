#include "xhci.h"
#include "io.h"
#include "keyboard.h"
#include "lib.h"
#include "paging.h"
#include "pci.h"
#include "pmm.h"
#include "timer.h"

extern "C" void cpu_wait_interrupt();

namespace {
constexpr U32 kPageSize = 4096;
constexpr U32 kRingSize = 32;
constexpr U32 kMaxSlots = 32;
constexpr U32 kReportSize = 8;

// Capability registers
constexpr U32 kCapLength = 0x00;       // byte
constexpr U32 kCapHcsparams1 = 0x04;
constexpr U32 kCapHcsparams2 = 0x08;
constexpr U32 kCapHccparams1 = 0x10;
constexpr U32 kCapDboff = 0x14;
constexpr U32 kCapRtsoff = 0x18;

// Operational registers
constexpr U32 kOpUsbCmd = 0x00;
constexpr U32 kOpUsbSts = 0x04;
constexpr U32 kOpDcbaap = 0x30;
constexpr U32 kOpConfig = 0x38;
constexpr U32 kOpCrcr = 0x18;
constexpr U32 kOpPortBase = 0x400;

constexpr U32 kUsbCmdRun = 1u << 0;
constexpr U32 kUsbCmdReset = 1u << 1;
constexpr U32 kUsbCmdInte = 1u << 2;
constexpr U32 kUsbStsHch = 1u << 0;
constexpr U32 kUsbStsCnr = 1u << 11;

constexpr U32 kPortScConnected = 1u << 0;
constexpr U32 kPortScReset = 1u << 4;
constexpr U32 kPortScSpeedShift = 10;
constexpr U32 kPortScSpeedMask = 0x0Fu;
constexpr U32 kPortScCsc = 1u << 17;
constexpr U32 kPortScPec = 1u << 18;
constexpr U32 kPortScWrc = 1u << 19;
constexpr U32 kPortScOcc = 1u << 20;
constexpr U32 kPortScPrc = 1u << 21;
constexpr U32 kPortScPlc = 1u << 22;
constexpr U32 kPortScCec = 1u << 23;
constexpr U32 kPortScChangeMask =
    kPortScCsc | kPortScPec | kPortScWrc | kPortScOcc | kPortScPrc |
    kPortScPlc | kPortScCec;

// Runtime interrupter 0
constexpr U32 kInt0Base = 0x20;
constexpr U32 kIntIman = 0x00;
constexpr U32 kIntImod = 0x04;
constexpr U32 kIntErstsz = 0x08;
constexpr U32 kIntErstba = 0x10;
constexpr U32 kIntErdp = 0x18;

// TRB types
constexpr U32 kTrbNormal = 1;
constexpr U32 kTrbLink = 6;
constexpr U32 kTrbEnableSlot = 9;
constexpr U32 kTrbAddressDevice = 11;
constexpr U32 kTrbConfigureEndpoint = 12;
constexpr U32 kTrbTransferEvent = 32;
constexpr U32 kTrbCommandComplete = 33;

constexpr U32 kTrbCycle = 1u << 0;
constexpr U32 kTrbToggleCycle = 1u << 1;
constexpr U32 kTrbIsp = 1u << 2;
constexpr U32 kTrbIoc = 1u << 5;
constexpr U32 kTrbSlotShift = 24;
constexpr U32 kTrbEpShift = 16;

constexpr U32 kEp0 = 1;
constexpr U32 kHidEp = 3;  // endpoint1 IN

constexpr U32 kEpTypeControl = 4;
constexpr U32 kEpTypeInterruptIn = 7;

struct __attribute__((packed)) Trb {
    U64 param;
    U32 status;
    U32 control;
};
static_assert(sizeof(Trb) == 16, "xHCI TRB size");

struct __attribute__((packed)) ErstEntry {
    U64 base;
    U32 size;
    U32 reserved;
};
static_assert(sizeof(ErstEntry) == 16, "xHCI ERST entry size");

struct SlotState {
    bool active;
    bool keyboard_seen;
    bool mouse_seen;
    bool keyboard;
    bool mouse;
    U32 port;
    U32 speed;
    U32 slot;
    U64 dev_ctx_phys;
    U64 ep0_ring_phys;
    U64 int_ring_phys;
    U64 report_phys;
    U32 int_ring_index;
    U32 int_cycle;
};

U64 g_hba = 0;
U64 g_op = 0;
U64 g_rt = 0;
U64 g_db = 0;
U32 g_ctx_size = 32;
U32 g_max_slots = 0;
U32 g_max_ports = 0;

U64 g_dcbaa_phys = 0;
U64 g_cmd_ring_phys = 0;
U64 g_event_ring_phys = 0;
U64 g_erst_phys = 0;

Trb* g_cmd_ring = nullptr;
Trb* g_event_ring = nullptr;

U32 g_cmd_index = 0;
U32 g_event_index = 0;
U32 g_event_cycle = 1;

SlotState g_slots[kMaxSlots];
U32 g_slot_count = 0;
bool g_ready = false;

U32 read32(U64 address) { return *reinterpret_cast<volatile U32*>(address); }
void write32(U64 address, U32 value) { *reinterpret_cast<volatile U32*>(address) = value; }
U32 read8(U64 address) { return *reinterpret_cast<volatile U8*>(address); }
void write64(U64 address, U64 value) {
    write32(address, static_cast<U32>(value & 0xFFFFFFFFULL));
    write32(address + 4, static_cast<U32>(value >> 32));
}

U32 op_read(U32 offset) { return read32(g_op + offset); }
void op_write(U32 offset, U32 value) { write32(g_op + offset, value); }
void op_write64(U32 offset, U64 value) { write64(g_op + offset, value); }

U32 port_read(U32 port, U32 offset) { return op_read(kOpPortBase + port * 0x10 + offset); }
void port_write(U32 port, U32 offset, U32 value) { op_write(kOpPortBase + port * 0x10 + offset, value); }

void int_write(U32 offset, U32 value) { write32(g_rt + kInt0Base + offset, value); }
void int_write64(U32 offset, U64 value) { write64(g_rt + kInt0Base + offset, value); }

void db_write(U32 slot, U32 value) { write32(g_db + slot * 4, value); }
void barrier() { __asm__ volatile("mfence" ::: "memory"); }

U64 alloc_page_zero() {
    const U64 page = pmm_alloc_page();
    if (page != 0 && page < 0x100000000ULL) {
        memset(reinterpret_cast<void*>(page), 0, kPageSize);
    } else if (page != 0) {
        pmm_free_page(page);
        return 0;
    }
    return page;
}

bool check_hch_set() { return (op_read(kOpUsbSts) & kUsbStsHch) != 0; }
bool check_hch_clear() { return (op_read(kOpUsbSts) & kUsbStsHch) == 0; }
bool check_reset_clear() { return (op_read(kOpUsbCmd) & kUsbCmdReset) == 0; }
bool check_cnr_clear() { return (op_read(kOpUsbSts) & kUsbStsCnr) == 0; }

template <typename Fn>
bool spin_until(Fn check, U32 spins = 1000000) {
    for (U32 i = 0; i < spins; ++i) {
        if (check()) return true;
        __asm__ volatile("pause" ::: "memory");
    }
    return false;
}

// ---- event ring -------------------------------------------------------

U32 event_type(const Trb& trb) { return (trb.control >> 10) & 0x3F; }
U32 event_slot(const Trb& trb) { return trb.control >> kTrbSlotShift; }
U32 event_ep(const Trb& trb) { return (trb.control >> kTrbEpShift) & 0x1F; }
U32 event_cc(const Trb& trb) { return (trb.status >> 24) & 0xFF; }

bool event_available() {
    volatile Trb* trb = &g_event_ring[g_event_index];
    return (trb->control & kTrbCycle) == (g_event_cycle ? kTrbCycle : 0);
}

void event_ring_advance() {
    ++g_event_index;
    if (g_event_index >= kRingSize) {
        g_event_index = 0;
        g_event_cycle ^= 1;
    }
    const U64 erdp = g_event_ring_phys + g_event_index * sizeof(Trb);
    int_write64(kIntErdp, erdp | 8);  // clear EHB + current pointer
}

void print_report(const U8* report, U32 length, U32 slot) {
    // UART only: a held key or moving mouse must not scroll the console.
    constexpr char kHex[] = "0123456789abcdef";
    char text[] = "xhci: report slot=00 len=0 data=0000000000000000\n";
    text[18] = static_cast<char>('0' + (slot / 10) % 10);
    text[19] = static_cast<char>('0' + slot % 10);
    text[25] = static_cast<char>('0' + (length > 9 ? 9 : length));
    for (U32 i = 0; i < kReportSize; ++i) {
        text[32 + i * 2] = kHex[(report[i] >> 4) & 0xF];
        text[33 + i * 2] = kHex[report[i] & 0xF];
    }
    serial_debug_write(text);
}

void hid_post(SlotState& slot);

void process_transfer_event(const Trb& trb) {
    const U32 slot_id = event_slot(trb);
    const U32 ep = event_ep(trb);
    if (slot_id == 0 || slot_id >= kMaxSlots) return;
    SlotState& slot = g_slots[slot_id];
    if (!slot.active || ep != kHidEp) return;

    U32 transferred = kReportSize;
    const U32 residual = trb.status & 0xFFFFFF;
    if (residual <= kReportSize) transferred = kReportSize - residual;

    const bool transfer_ok = event_cc(trb) == 1 || event_cc(trb) == 13;  // short packet
    if (transfer_ok) {
        const auto* report = reinterpret_cast<const U8*>(slot.report_phys);
        print_report(report, transferred, slot_id);

        // Boot-protocol keyboard reports are 8 bytes: modifiers, reserved,
        // then six HID usage IDs.  Mouse reports are shorter and have no
        // mandatory reserved byte, so length + report[1] is a useful split.
        const bool keyboard_report = transferred >= 8 && report[1] == 0;
        if (keyboard_report) {
            slot.keyboard_seen = true;
            slot.keyboard = true;
            keyboard_push_hid(report, transferred);
        }

        bool mouse_report = false;
        if (transferred >= 3) {
            if (report[0] != 0 || report[1] != 0 || report[2] != 0)
                mouse_report = true;
        }
        if (mouse_report && !keyboard_report) {
            slot.mouse_seen = true;
            slot.mouse = true;
        }
    } else {
        serial_write("xhci: transfer error cc="); serial_write_dec(event_cc(trb));
        serial_write(" slot="); serial_write_dec(slot_id); serial_write("\n");
    }

    // Re-arm one report on this HID endpoint.
    hid_post(slot);
    db_write(slot.slot, kHidEp);
}

void pump_events_once() {
    while (event_available()) {
        Trb trb;
        memcpy(&trb, (const void*)&g_event_ring[g_event_index], sizeof(trb));
        event_ring_advance();
        if (event_type(trb) == kTrbTransferEvent) process_transfer_event(trb);
    }
}

// ---- command ring ----------------------------------------------------

bool command_sync(U32 type, U64 param, U32 extra_control, U32* slot_out = nullptr,
                  U32* cc_out = nullptr) {
    if (g_cmd_ring == nullptr || g_cmd_index >= kRingSize - 1) return false;

    Trb* trb = &g_cmd_ring[g_cmd_index++];
    trb->param = param;
    trb->status = 0;
    trb->control = (type << 10) | extra_control | kTrbCycle;  // test issues <32 commands
    barrier();
    db_write(0, 0);

    const U32 spins_limit = 3000000;
    U32 spins = 0;
    for (;;) {
        if (event_available()) {
            Trb event;
            memcpy(&event, (const void*)&g_event_ring[g_event_index],
                   sizeof(event));
            event_ring_advance();
            const U32 etype = event_type(event);
            if (etype == kTrbTransferEvent) {
                process_transfer_event(event);
            } else if (etype == kTrbCommandComplete) {
                if (slot_out != nullptr) *slot_out = event_slot(event);
                if (cc_out != nullptr) *cc_out = event_cc(event);
                const bool ok = event_cc(event) == 1;
                if (!ok) {
                    serial_write("xhci: command type="); serial_write_dec(type);
                    serial_write(" cc="); serial_write_dec(event_cc(event)); serial_write("\n");
                }
                return ok;
            }
        } else if (++spins > spins_limit) {
            serial_write("xhci: command timeout type="); serial_write_dec(type); serial_write("\n");
            return false;
        } else {
            __asm__ volatile("pause" ::: "memory");
        }
    }
}

// ---- transfer ring ----------------------------------------------------

void hid_post(SlotState& slot) {
    auto* ring = reinterpret_cast<Trb*>(slot.int_ring_phys);

    if (slot.int_ring_index >= kRingSize - 1) {
        // Wrap through a Link TRB at the final slot, toggling cycle.
        Trb* link = &ring[kRingSize - 1];
        memset(link, 0, sizeof(*link));
        link->param = slot.int_ring_phys;
        link->control = (kTrbLink << 10) | kTrbToggleCycle |
                        (slot.int_cycle ? kTrbCycle : 0);
        slot.int_ring_index = 0;
        slot.int_cycle ^= 1;
    }

    Trb* trb = &ring[slot.int_ring_index++];
    memset(trb, 0, sizeof(*trb));
    trb->param = slot.report_phys;
    trb->status = kReportSize;
    trb->control = (kTrbNormal << 10) | kTrbIoc | kTrbIsp |
                   (slot.int_cycle ? kTrbCycle : 0);
    barrier();
}

U8* ctx(U64 base, U32 index) { return reinterpret_cast<U8*>(base + index * g_ctx_size); }
U32* ctx32(U64 base, U32 index) { return reinterpret_cast<U32*>(ctx(base, index)); }

bool configure_hid_slot(U32 port, U32 speed) {
    U32 slot_id = 0;
    if (!command_sync(kTrbEnableSlot, 0, 0, &slot_id)) return false;
    if (slot_id == 0 || slot_id >= kMaxSlots) return false;

    SlotState& slot = g_slots[slot_id];
    memset(&slot, 0, sizeof(slot));
    slot.active = true;
    slot.port = port;
    slot.speed = speed;
    slot.slot = slot_id;
    slot.int_cycle = 1;  // producer cycle starts true

    slot.dev_ctx_phys = alloc_page_zero();
    slot.ep0_ring_phys = alloc_page_zero();
    slot.int_ring_phys = alloc_page_zero();
    slot.report_phys = alloc_page_zero();
    if (slot.dev_ctx_phys == 0 || slot.ep0_ring_phys == 0 ||
        slot.int_ring_phys == 0 || slot.report_phys == 0)
        return false;

    reinterpret_cast<U64*>(g_dcbaa_phys)[slot_id] = slot.dev_ctx_phys;

    // -------- Address Device --------
    U64 input = alloc_page_zero();
    if (input == 0) return false;
    U32* control = reinterpret_cast<U32*>(input);
    control[0] = 0;
    control[1] = (1u << 0) | (1u << kEp0);  // slot + EP0

    U32* slot_ctx = ctx32(input, 1);
    slot_ctx[0] = speed << 20;               // speed
    slot_ctx[0] |= 1u << 27;                 // context entries = EP0
    slot_ctx[1] = (port + 1) << 16;          // root hub port number

    U32* ep0 = ctx32(input, kEp0 + 1);       // input: control+slot+ep[id-1]
    const U32 max_packet = (speed == 3 /*high speed*/) ? 64 : 8;
    ep0[1] = (3u << 1) | (kEpTypeControl << 3) | (max_packet << 16);
    ep0[2] = static_cast<U32>(slot.ep0_ring_phys & 0xFFFFFFF0ULL) | kTrbCycle;
    ep0[3] = static_cast<U32>(slot.ep0_ring_phys >> 32);
    ep0[4] = 8;                              // average TRB length

    if (!command_sync(kTrbAddressDevice, input, slot_id << kTrbSlotShift)) {
        serial_write("xhci: Address Device failed slot="); serial_write_dec(slot_id); serial_write("\n");
        return false;
    }

    // -------- Configure HID interrupt IN endpoint --------
    memset(reinterpret_cast<void*>(input), 0, kPageSize);
    control = reinterpret_cast<U32*>(input);
    control[1] = (1u << 0) | (1u << kHidEp);  // slot + endpoint

    slot_ctx = ctx32(input, 1);
    slot_ctx[0] = speed << 20;
    slot_ctx[0] |= kHidEp << 27;              // highest endpoint id
    slot_ctx[1] = (port + 1) << 16;

    U32* ep = ctx32(input, kHidEp + 1);       // input context endpoint epid
    ep[0] = 3u << 16;                         // interval (minimal test value)
    ep[1] = (3u << 1) | (kEpTypeInterruptIn << 3) | (8u << 16);
    ep[2] = static_cast<U32>(slot.int_ring_phys & 0xFFFFFFF0ULL) | kTrbCycle;
    ep[3] = static_cast<U32>(slot.int_ring_phys >> 32);
    ep[4] = kReportSize;                      // average TRB length

    if (!command_sync(kTrbConfigureEndpoint, input, slot_id << kTrbSlotShift)) {
        serial_write("xhci: Configure Endpoint failed slot="); serial_write_dec(slot_id); serial_write("\n");
        return false;
    }

    hid_post(slot);
    db_write(slot_id, kHidEp);
    ++g_slot_count;
    return true;
}

bool reset_port(U32 port, U32* speed_out) {
    U32 sc = port_read(port, 0);
    if ((sc & kPortScConnected) == 0) return false;

    // Clear stale change bits.
    port_write(port, 0, sc | kPortScChangeMask);
    sc = port_read(port, 0);

    // Reset root port.
    sc &= ~kPortScReset;
    port_write(port, 0, sc | kPortScReset);
    for (U32 spins = 0; spins < 1000000; ++spins) {
        const U32 current = port_read(port, 0);
        if ((current & kPortScReset) == 0) break;
        __asm__ volatile("pause" ::: "memory");
    }
    for (U32 spins = 0; spins < 100000; ++spins) __asm__ volatile("pause");

    sc = port_read(port, 0);
    port_write(port, 0, sc | kPortScPrc | kPortScCsc | kPortScPec);
    *speed_out = (sc >> kPortScSpeedShift) & kPortScSpeedMask;
    return (sc & kPortScConnected) != 0;
}
}  // namespace

bool xhci_init() {
    PciAddress address;
    if (!pci_find_class(0x0C, 0x03, 0x30, &address)) return false;

    bool is_io = false;
    const U64 bar = pci_bar_address(address, 0, &is_io);
    if (is_io || bar == 0) return false;

    if (bar < 0x100000000ULL) {
        paging_mark_uncached(bar);
        g_hba = bar;
    } else {
        g_hba = paging_map_mmio(bar, 0x10000);
        if (g_hba == 0) return false;
    }
    pci_enable_bus_master(address);

    const U32 cap_length = read8(g_hba + kCapLength);
    const U32 hcsparams1 = read32(g_hba + kCapHcsparams1);
    const U32 hcsparams2 = read32(g_hba + kCapHcsparams2);
    const U32 hccparams1 = read32(g_hba + kCapHccparams1);
    g_ctx_size = (hccparams1 & (1u << 2)) != 0 ? 64 : 32;
    g_max_slots = hcsparams1 & 0xFF;
    if (g_max_slots > kMaxSlots) g_max_slots = kMaxSlots;
    g_max_ports = (hcsparams1 >> 24) & 0xFF;

    const U32 db_offset = read32(g_hba + kCapDboff);
    const U32 rt_offset = read32(g_hba + kCapRtsoff);
    g_op = g_hba + cap_length;
    g_db = g_hba + db_offset;
    g_rt = g_hba + rt_offset;

    serial_write("xhci: hba="); serial_write_hex(bar);
    serial_write(" cap="); serial_write_dec(cap_length);
    serial_write(" slots="); serial_write_dec(g_max_slots);
    serial_write(" ports="); serial_write_dec(g_max_ports);
    serial_write(" ctx="); serial_write_dec(g_ctx_size); serial_write("\n");

    op_write(kOpUsbCmd, op_read(kOpUsbCmd) & ~kUsbCmdRun);
    if (!spin_until(check_hch_set)) return false;
    op_write(kOpUsbCmd, op_read(kOpUsbCmd) | kUsbCmdReset);
    if (!spin_until(check_reset_clear)) return false;
    if (!spin_until(check_cnr_clear)) return false;

    if (g_max_slots == 0) return false;
    op_write(kOpConfig, g_max_slots);

    g_dcbaa_phys = alloc_page_zero();
    g_cmd_ring_phys = alloc_page_zero();
    g_event_ring_phys = alloc_page_zero();
    g_erst_phys = alloc_page_zero();
    if (g_dcbaa_phys == 0 || g_cmd_ring_phys == 0 ||
        g_event_ring_phys == 0 || g_erst_phys == 0)
        return false;

    g_cmd_ring = reinterpret_cast<Trb*>(g_cmd_ring_phys);
    g_event_ring = reinterpret_cast<Trb*>(g_event_ring_phys);

    U32 max_scratchpad =
        (((hcsparams2 >> 27) & 0x1F) << 5) | ((hcsparams2 >> 21) & 0x1F);
    if (max_scratchpad != 0) {
        U64 scratchpad_array = alloc_page_zero();
        if (scratchpad_array == 0) return false;
        auto* array = reinterpret_cast<U64*>(scratchpad_array);
        for (U32 i = 0; i < max_scratchpad && i < kPageSize / 8; ++i) {
            U64 scratch_page = alloc_page_zero();
            if (scratch_page == 0) return false;
            array[i] = scratch_page;
        }
        reinterpret_cast<U64*>(g_dcbaa_phys)[0] = scratchpad_array;
    }

    // Command ring Link TRB at end.
    Trb* link = &g_cmd_ring[kRingSize - 1];
    link->param = g_cmd_ring_phys;
    link->control = (kTrbLink << 10) | kTrbToggleCycle | kTrbCycle;
    op_write64(kOpCrcr, g_cmd_ring_phys | kTrbCycle);

    auto* erst = reinterpret_cast<ErstEntry*>(g_erst_phys);
    erst[0].base = g_event_ring_phys;
    erst[0].size = kRingSize;
    erst[0].reserved = 0;

    int_write(kIntErstsz, 1);
    int_write64(kIntErstba, g_erst_phys);
    int_write64(kIntErdp, g_event_ring_phys);
    int_write(kIntImod, 0);
    int_write(kIntIman, 0);  // polling; no interrupts

    op_write64(kOpDcbaap, g_dcbaa_phys);

    op_write(kOpUsbCmd, (op_read(kOpUsbCmd) | kUsbCmdRun) & ~kUsbCmdInte);
    if (!spin_until(check_hch_clear)) return false;

    for (U32 spins = 0; spins < 500000; ++spins) __asm__ volatile("pause");

    for (U32 port = 0; port < g_max_ports; ++port) {
        const U32 sc = port_read(port, 0);
        if ((sc & kPortScConnected) == 0) continue;
        serial_write("xhci: port="); serial_write_dec(port);
        serial_write(" sc="); serial_write_hex(sc); serial_write("\n");
        U32 speed = 0;
        if (!reset_port(port, &speed)) continue;
        if (speed == 0) speed = 1;
        configure_hid_slot(port, speed);
    }

    g_ready = true;
    serial_write("falconOS: M6 xhci ready slots="); serial_write_dec(g_slot_count); serial_write("\n");
    return true;
}

void xhci_shutdown() {}

bool xhci_keyboard_seen() {
    if (!g_ready) return false;
    for (U32 i = 0; i < kMaxSlots; ++i)
        if (g_slots[i].keyboard_seen) return true;
    return false;
}

bool xhci_mouse_seen() {
    if (!g_ready) return false;
    for (U32 i = 0; i < kMaxSlots; ++i)
        if (g_slots[i].mouse_seen) return true;
    return false;
}

U32 xhci_keyboard_report_count() { return xhci_keyboard_seen() ? 1 : 0; }
U32 xhci_mouse_report_count() { return xhci_mouse_seen() ? 1 : 0; }
U32 xhci_slot_count() { return g_slot_count; }

void xhci_poll() {
    if (g_ready) {
        pump_events_once();
    }
}

bool xhci_wait_keyboard_mouse(U32 timeout_ticks) {
    const U64 deadline = timer_ticks() + timeout_ticks;
    for (;;) {
        pump_events_once();
        if (xhci_keyboard_seen() && xhci_mouse_seen()) return true;
        if (timer_ticks() >= deadline) return false;
        cpu_wait_interrupt();
    }
}

// m6_xhci_selftest is implemented in m6_selftest.cpp.
