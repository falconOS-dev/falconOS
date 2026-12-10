#include "e1000.h"
#include "lib.h"
#include "timer.h"

namespace {
constexpr U32 kRegCtrl = 0x0000;
constexpr U32 kRegStatus = 0x0008;
constexpr U32 kRegIms = 0x00D0;
constexpr U32 kRegImc = 0x00D8;
constexpr U32 kRegRctl = 0x0100;
constexpr U32 kRegTipg = 0x0410;
constexpr U32 kRegTctl = 0x0400;
constexpr U32 kRegRdbAl = 0x2800;
constexpr U32 kRegRdbAh = 0x2804;
constexpr U32 kRegRdLen = 0x2808;
constexpr U32 kRegRdh = 0x2810;
constexpr U32 kRegRdt = 0x2818;
constexpr U32 kRegTdbAl = 0x3800;
constexpr U32 kRegTdbAh = 0x3804;
constexpr U32 kRegTdLen = 0x3808;
constexpr U32 kRegTdh = 0x3810;
constexpr U32 kRegTdt = 0x3818;
constexpr U32 kRegMta = 0x5200;
constexpr U32 kRegRal = 0x5400;
constexpr U32 kRegRah = 0x5404;

constexpr U32 kCtrlReset = 1u << 26;
constexpr U32 kCtrlSetLinkUp = 1u << 6;
constexpr U32 kStatusLinkUp = 1u << 1;
constexpr U32 kRctlEnable = 1u << 1;
constexpr U32 kRctlBroadcast = 1u << 15;
constexpr U32 kRctlStripCrc = 1u << 26;

constexpr U32 kRxCount = 32;
constexpr U32 kTxCount = 8;
constexpr U32 kBufferSize = 2048;

struct __attribute__((packed)) RxDescriptor {
    U64 buffer;
    U16 length;
    U16 checksum;
    U8 status;
    U8 errors;
    U16 special;
};

struct __attribute__((packed)) TxDescriptor {
    U64 buffer;
    U16 length;
    U8 cso;
    U8 command;
    U8 status;
    U8 css;
    U16 special;
};

static_assert(sizeof(RxDescriptor) == 16, "e1000 RX descriptor size");
static_assert(sizeof(TxDescriptor) == 16, "e1000 TX descriptor size");

U64 g_mmio = 0;
U8 g_mac[6];
U32 g_rx_next = 0;
U32 g_tx_next = 0;
bool g_tx_used[kTxCount];

alignas(16) RxDescriptor g_rx_ring[kRxCount];
alignas(16) TxDescriptor g_tx_ring[kTxCount];
alignas(16) U8 g_rx_buffers[kRxCount][kBufferSize];
alignas(16) U8 g_tx_buffers[kTxCount][kBufferSize];

U32 mmio_read(U32 offset) {
    return *reinterpret_cast<volatile U32*>(g_mmio + offset);
}

void mmio_write(U32 offset, U32 value) {
    *reinterpret_cast<volatile U32*>(g_mmio + offset) = value;
}

void physical_split(U64 address, U32* low, U32* high) {
    *low = static_cast<U32>(address & 0xFFFFFFFFULL);
    *high = static_cast<U32>(address >> 32);
}
}  // namespace

bool e1000_init(U64 mmio_base) {
    g_mmio = mmio_base;
    if (g_mmio == 0) {
        return false;
    }

    mmio_write(kRegImc, 0xFFFFFFFF);
    mmio_write(kRegCtrl, mmio_read(kRegCtrl) | kCtrlReset);
    for (U32 spins = 0; spins < 100000; ++spins) {
        if ((mmio_read(kRegCtrl) & kCtrlReset) == 0) {
            break;
        }
        __asm__ volatile("pause" ::: "memory");
    }
    if ((mmio_read(kRegCtrl) & kCtrlReset) != 0) {
        return false;
    }
    timer_wait_ticks(2);  // let the PHY settle after reset

    const U32 ral = mmio_read(kRegRal);
    const U32 rah = mmio_read(kRegRah);
    g_mac[0] = static_cast<U8>(ral & 0xFF);
    g_mac[1] = static_cast<U8>((ral >> 8) & 0xFF);
    g_mac[2] = static_cast<U8>((ral >> 16) & 0xFF);
    g_mac[3] = static_cast<U8>((ral >> 24) & 0xFF);
    g_mac[4] = static_cast<U8>(rah & 0xFF);
    g_mac[5] = static_cast<U8>((rah >> 8) & 0xFF);

    for (U32 index = 0; index < 128; ++index) {
        mmio_write(kRegMta + index * 4, 0);
    }

    // Receive ring: 32 descriptors with 2048-byte buffers.
    memset(g_rx_ring, 0, sizeof(g_rx_ring));
    for (U32 index = 0; index < kRxCount; ++index) {
        g_rx_ring[index].buffer = reinterpret_cast<U64>(g_rx_buffers[index]);
        g_rx_ring[index].status = 0;
    }
    U32 low = 0;
    U32 high = 0;
    physical_split(reinterpret_cast<U64>(g_rx_ring), &low, &high);
    mmio_write(kRegRdbAl, low);
    mmio_write(kRegRdbAh, high);
    mmio_write(kRegRdLen, kRxCount * sizeof(RxDescriptor));
    mmio_write(kRegRdh, 0);
    mmio_write(kRegRdt, kRxCount - 1);
    g_rx_next = 0;
    mmio_write(kRegRctl, kRctlEnable | kRctlBroadcast | kRctlStripCrc);

    // Transmit ring: 8 descriptors with 2048-byte buffers.
    memset(g_tx_ring, 0, sizeof(g_tx_ring));
    memset(g_tx_used, 0, sizeof(g_tx_used));
    for (U32 index = 0; index < kTxCount; ++index) {
        g_tx_ring[index].buffer = reinterpret_cast<U64>(g_tx_buffers[index]);
        g_tx_ring[index].status = 0;
    }
    physical_split(reinterpret_cast<U64>(g_tx_ring), &low, &high);
    mmio_write(kRegTdbAl, low);
    mmio_write(kRegTdbAh, high);
    mmio_write(kRegTdLen, kTxCount * sizeof(TxDescriptor));
    mmio_write(kRegTdh, 0);
    mmio_write(kRegTdt, 0);
    g_tx_next = 0;
    mmio_write(kRegTipg, 0x0060200A);
    mmio_write(kRegTctl, 0x0004010A);  // enable, pad, 0x10 collision, 0x40 distance

    mmio_write(kRegIms, 0);
    mmio_write(kRegCtrl, mmio_read(kRegCtrl) | kCtrlSetLinkUp);

    for (U32 tries = 0; tries < 100; ++tries) {
        if (e1000_link_up()) {
            break;
        }
        timer_wait_ticks(1);
    }
    return true;
}

bool e1000_send_frame(const void* frame, U32 length) {
    if (g_mmio == 0 || frame == nullptr || length == 0 || length > kBufferSize) {
        return false;
    }

    const U32 index = g_tx_next;
    if (g_tx_used[index]) {
        bool done = false;
        for (U32 spins = 0; spins < 1000000; ++spins) {
            if ((g_tx_ring[index].status & 1) != 0) {
                done = true;
                break;
            }
            __asm__ volatile("pause" ::: "memory");
        }
        if (!done) {
            return false;
        }
    }

    memcpy(g_tx_buffers[index], frame, length);
    g_tx_ring[index].length = static_cast<U16>(length);
    g_tx_ring[index].cso = 0;
    g_tx_ring[index].command = 0x0B;  // EOP | IFCS | RS
    g_tx_ring[index].status = 0;
    g_tx_ring[index].css = 0;
    g_tx_ring[index].special = 0;
    g_tx_used[index] = true;

    g_tx_next = (index + 1) % kTxCount;
    mmio_write(kRegTdt, g_tx_next);
    return true;
}

bool e1000_receive_frame(void* frame, U32* length) {
    if (g_mmio == 0) {
        return false;
    }

    const U32 index = g_rx_next;
    if ((g_rx_ring[index].status & 1) == 0) {
        return false;
    }

    U32 size = g_rx_ring[index].length;
    if (g_rx_ring[index].errors != 0 || size > kBufferSize) {
        size = 0;
    }
    if (size != 0 && frame != nullptr) {
        memcpy(frame, g_rx_buffers[index], size);
    }
    if (length != nullptr) {
        *length = size;
    }

    g_rx_ring[index].status = 0;
    mmio_write(kRegRdt, index);
    g_rx_next = (index + 1) % kRxCount;
    return size != 0;
}

const U8* e1000_mac() {
    return g_mac;
}

bool e1000_link_up() {
    return g_mmio != 0 && (mmio_read(kRegStatus) & kStatusLinkUp) != 0;
}

U64 e1000_mmio_base() {
    return g_mmio;
}
