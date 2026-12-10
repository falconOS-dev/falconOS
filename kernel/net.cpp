#include "net.h"
#include "e1000.h"
#include "io.h"
#include "lib.h"
#include "paging.h"
#include "panic.h"
#include "pci.h"
#include "timer.h"

namespace {
constexpr U32 kArpEntries = 8;

struct ArpEntry {
    U32 address;
    U8 mac[kMacLength];
    bool valid;
};

U8 g_mac[kMacLength];
U32 g_ip = 0;
U32 g_mask = 0;
U32 g_gateway = 0;
U32 g_dns = 0;
U16 g_ip_id = 0x2000;

ArpEntry g_arp[kArpEntries];
U32 g_arp_next = 0;

alignas(8) U8 g_tx_frame[kNetFrameMax];

extern "C" void cpu_wait_interrupt();

void write_hex_byte(U8 value) {
    constexpr char kDigits[] = "0123456789abcdef";
    serial_putc(kDigits[(value >> 4) & 0x0F]);
    serial_putc(kDigits[value & 0x0F]);
}

bool arp_lookup(U32 address, U8* mac_out) {
    for (U32 index = 0; index < kArpEntries; ++index) {
        if (g_arp[index].valid && g_arp[index].address == address) {
            if (mac_out != nullptr) {
                memcpy(mac_out, g_arp[index].mac, kMacLength);
            }
            return true;
        }
    }
    return false;
}

void arp_store(U32 address, const U8* mac) {
    for (U32 index = 0; index < kArpEntries; ++index) {
        if (g_arp[index].valid && g_arp[index].address == address) {
            memcpy(g_arp[index].mac, mac, kMacLength);
            return;
        }
    }
    for (U32 index = 0; index < kArpEntries; ++index) {
        if (!g_arp[index].valid) {
            g_arp[index].valid = true;
            g_arp[index].address = address;
            memcpy(g_arp[index].mac, mac, kMacLength);
            return;
        }
    }
    ArpEntry& entry = g_arp[g_arp_next];
    g_arp_next = (g_arp_next + 1) % kArpEntries;
    entry.valid = true;
    entry.address = address;
    memcpy(entry.mac, mac, kMacLength);
}

void arp_handle(const U8* frame, U32 length) {
    if (length < 42 || net_be16(frame + 12) != kEthTypeArp) {
        return;
    }
    const U8* arp = frame + 14;
    if (net_be16(arp) != 1 || net_be16(arp + 2) != kEthTypeIpv4 ||
        arp[4] != kMacLength || arp[5] != 4) {
        return;
    }

    const U16 operation = net_be16(arp + 6);
    const U8* sender_mac = arp + 8;
    const U32 sender_ip = net_be32(arp + 14);
    const U32 target_ip = net_be32(arp + 24);

    if (operation == 1) {
        if (g_ip == 0 || target_ip != g_ip) {
            return;
        }
        U8 reply[42];
        memcpy(reply, frame + 6, kMacLength);
        memcpy(reply + 6, g_mac, kMacLength);
        net_put_be16(reply + 12, kEthTypeArp);
        U8* out = reply + 14;
        net_put_be16(out, 1);
        net_put_be16(out + 2, kEthTypeIpv4);
        out[4] = kMacLength;
        out[5] = 4;
        net_put_be16(out + 6, 2);  // reply
        memcpy(out + 8, g_mac, kMacLength);
        net_put_be32(out + 14, g_ip);
        memcpy(out + 18, sender_mac, kMacLength);
        net_put_be32(out + 24, sender_ip);
        e1000_send_frame(reply, sizeof(reply));
    } else if (operation == 2) {
        arp_store(sender_ip, sender_mac);
    }
}

void arp_send_request(U32 address) {
    U8 frame[42];
    memset(frame, 0, sizeof(frame));
    memset(frame, 0xFF, kMacLength);
    memcpy(frame + 6, g_mac, kMacLength);
    net_put_be16(frame + 12, kEthTypeArp);
    U8* out = frame + 14;
    net_put_be16(out, 1);
    net_put_be16(out + 2, kEthTypeIpv4);
    out[4] = kMacLength;
    out[5] = 4;
    net_put_be16(out + 6, 1);  // request
    memcpy(out + 8, g_mac, kMacLength);
    net_put_be32(out + 14, g_ip);
    memset(out + 18, 0, kMacLength);
    net_put_be32(out + 24, address);
    e1000_send_frame(frame, sizeof(frame));
}
}  // namespace

U16 net_be16(const U8* pointer) {
    return static_cast<U16>((static_cast<U16>(pointer[0]) << 8) | pointer[1]);
}

U32 net_be32(const U8* pointer) {
    return (static_cast<U32>(pointer[0]) << 24) |
           (static_cast<U32>(pointer[1]) << 16) |
           (static_cast<U32>(pointer[2]) << 8) |
           static_cast<U32>(pointer[3]);
}

void net_put_be16(U8* pointer, U16 value) {
    pointer[0] = static_cast<U8>(value >> 8);
    pointer[1] = static_cast<U8>(value & 0xFF);
}

void net_put_be32(U8* pointer, U32 value) {
    pointer[0] = static_cast<U8>(value >> 24);
    pointer[1] = static_cast<U8>((value >> 16) & 0xFF);
    pointer[2] = static_cast<U8>((value >> 8) & 0xFF);
    pointer[3] = static_cast<U8>(value & 0xFF);
}

U32 net_ip(U8 a, U8 b, U8 c, U8 d) {
    return (static_cast<U32>(a) << 24) | (static_cast<U32>(b) << 16) |
           (static_cast<U32>(c) << 8) | static_cast<U32>(d);
}

U16 net_checksum(const void* data, U32 length) {
    const auto* bytes = static_cast<const U8*>(data);
    U32 sum = 0;
    U32 index = 0;
    for (; index + 1 < length; index += 2) {
        sum += (static_cast<U32>(bytes[index]) << 8) | bytes[index + 1];
    }
    if ((length & 1) != 0) {
        sum += static_cast<U32>(bytes[index]) << 8;
    }
    while ((sum >> 16) != 0) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return static_cast<U16>(~sum);
}

U16 net_checksum_pseudo(U32 src, U32 dst, U8 protocol, const void* data,
                        U32 length) {
    U32 sum = 0;
    sum += (src >> 16) & 0xFFFF;
    sum += src & 0xFFFF;
    sum += (dst >> 16) & 0xFFFF;
    sum += dst & 0xFFFF;
    sum += protocol;
    sum += length;

    const auto* bytes = static_cast<const U8*>(data);
    U32 index = 0;
    for (; index + 1 < length; index += 2) {
        sum += (static_cast<U32>(bytes[index]) << 8) | bytes[index + 1];
    }
    if ((length & 1) != 0) {
        sum += static_cast<U32>(bytes[index]) << 8;
    }
    while ((sum >> 16) != 0) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return static_cast<U16>(~sum);
}

U32 net_random() {
    static U32 state = 0x2468ACE1;
    state = state * 1664525u + 1013904223u;
    state ^= static_cast<U32>(timer_ticks() * 2654435761u);
    return state;
}

void net_write_ip(U32 address) {
    serial_write_dec((address >> 24) & 0xFF);
    serial_write(".");
    serial_write_dec((address >> 16) & 0xFF);
    serial_write(".");
    serial_write_dec((address >> 8) & 0xFF);
    serial_write(".");
    serial_write_dec(address & 0xFF);
}

bool net_init() {
    pci_init();

    PciAddress address;
    if (!pci_find(0x8086, 0x100E, &address)) {
        panic("M4: Intel e1000 NIC not found on PCI");
    }

    bool is_io = false;
    const U64 bar = pci_bar_address(address, 0, &is_io);
    if (is_io || bar == 0) {
        panic("M4: e1000 BAR0 is not an MMIO BAR");
    }
    if (bar >= 0x100000000ULL) {
        panic("M4: e1000 MMIO is outside the 4 GiB identity map");
    }
    paging_mark_uncached(bar);
    pci_enable_bus_master(address);

    if (!e1000_init(bar)) {
        panic("M4: e1000 initialization failed");
    }
    memcpy(g_mac, e1000_mac(), kMacLength);

    serial_write("falconOS: M4 e1000 OK mmio=");
    serial_write_hex(bar);
    serial_write(" mac=");
    for (U32 index = 0; index < kMacLength; ++index) {
        if (index != 0) {
            serial_write(":");
        }
        write_hex_byte(g_mac[index]);
    }
    serial_write("\n");
    return true;
}

bool net_link_up() {
    return e1000_link_up();
}

const U8* net_mac() {
    return g_mac;
}

U32 net_local_ip() {
    return g_ip;
}

U32 net_subnet_mask() {
    return g_mask;
}

U32 net_gateway_ip() {
    return g_gateway;
}

U32 net_dns_ip() {
    return g_dns;
}

void net_configure(U32 ip, U32 mask, U32 gateway, U32 dns) {
    g_ip = ip;
    g_mask = mask;
    g_gateway = gateway;
    g_dns = dns;
}

bool net_send_ipv4(const U8* dst_mac, U32 src_ip, U32 dst_ip, U8 protocol,
                   const void* payload, U32 length) {
    if (dst_mac == nullptr || length > kNetMtu - 20) {
        return false;
    }

    U8* frame = g_tx_frame;
    memcpy(frame, dst_mac, kMacLength);
    memcpy(frame + 6, g_mac, kMacLength);
    net_put_be16(frame + 12, kEthTypeIpv4);

    U8* ip = frame + 14;
    ip[0] = 0x45;
    ip[1] = 0;
    net_put_be16(ip + 2, static_cast<U16>(20 + length));
    net_put_be16(ip + 4, g_ip_id++);
    net_put_be16(ip + 6, 0x4000);  // don't fragment
    ip[8] = 64;
    ip[9] = protocol;
    net_put_be16(ip + 10, 0);
    net_put_be32(ip + 12, src_ip);
    net_put_be32(ip + 16, dst_ip);
    net_put_be16(ip + 10, net_checksum(ip, 20));
    if (length != 0) {
        memcpy(ip + 20, payload, length);
    }
    return e1000_send_frame(frame, 14 + 20 + length);
}

bool net_ip_send(U32 dst_ip, U8 protocol, const void* payload, U32 length) {
    U32 next_hop = dst_ip;
    if (g_mask != 0 && (dst_ip & g_mask) != (g_ip & g_mask) &&
        g_gateway != 0) {
        next_hop = g_gateway;
    }

    U8 mac[kMacLength];
    if (!arp_resolve(next_hop, mac, 100)) {
        return false;
    }
    return net_send_ipv4(mac, g_ip, dst_ip, protocol, payload, length);
}

bool net_recv_ipv4(IpPacket* packet, U8* frame_buffer, U32 timeout_ticks) {
    const U64 deadline = timer_ticks() + timeout_ticks;
    for (;;) {
        U32 frame_length = 0;
        while (e1000_receive_frame(frame_buffer, &frame_length) &&
               frame_length != 0) {
            if (frame_length < 14) {
                continue;
            }
            const U16 type = net_be16(frame_buffer + 12);
            if (type == kEthTypeArp) {
                arp_handle(frame_buffer, frame_length);
                continue;
            }
            if (type != kEthTypeIpv4 || frame_length < 34) {
                continue;
            }

            const U8* ip = frame_buffer + 14;
            if ((ip[0] >> 4) != 4) {
                continue;
            }
            const U32 header_length = static_cast<U32>(ip[0] & 0x0F) * 4;
            const U32 total_length = net_be16(ip + 2);
            if (header_length < 20 || total_length < header_length ||
                14 + total_length > frame_length) {
                continue;
            }

            packet->src_ip = net_be32(ip + 12);
            packet->dst_ip = net_be32(ip + 16);
            packet->protocol = ip[9];
            packet->src_mac = frame_buffer + 6;
            packet->payload = ip + header_length;
            packet->length = total_length - header_length;
            packet->broadcast =
                packet->dst_ip == 0xFFFFFFFFu ||
                (g_mask != 0 && packet->dst_ip == (g_ip | ~g_mask));
            return true;
        }

        if (timeout_ticks == 0 || timer_ticks() >= deadline) {
            return false;
        }
        cpu_wait_interrupt();
    }
}

bool arp_resolve(U32 address, U8* mac_out, U32 timeout_ticks) {
    if (arp_lookup(address, mac_out)) {
        return true;
    }
    arp_send_request(address);

    const U64 deadline = timer_ticks() + timeout_ticks;
    U8 frame[kNetFrameMax];
    for (;;) {
        IpPacket packet;
        if (net_recv_ipv4(&packet, frame, 0)) {
            // A datagram can arrive before the ARP reply; drop it here.
        }
        if (arp_lookup(address, mac_out)) {
            return true;
        }
        if (timer_ticks() >= deadline) {
            return false;
        }
        cpu_wait_interrupt();
    }
}

bool udp_send(U32 src_ip, U32 dst_ip, U16 src_port, U16 dst_port,
              const void* payload, U32 length, bool broadcast) {
    if (length > kNetMtu - 28) {
        return false;
    }

    U8 buffer[8 + kNetMtu];
    net_put_be16(buffer, src_port);
    net_put_be16(buffer + 2, dst_port);
    net_put_be16(buffer + 4, static_cast<U16>(8 + length));
    net_put_be16(buffer + 6, 0);
    if (length != 0) {
        memcpy(buffer + 8, payload, length);
    }
    const U16 sum =
        net_checksum_pseudo(src_ip, dst_ip, kIpProtoUdp, buffer, 8 + length);
    net_put_be16(buffer + 6, sum == 0 ? 0xFFFF : sum);

    if (broadcast) {
        U8 mac[kMacLength];
        memset(mac, 0xFF, kMacLength);
        return net_send_ipv4(mac, src_ip, dst_ip, kIpProtoUdp, buffer,
                             8 + length);
    }

    U8 mac[kMacLength];
    if (!arp_resolve(dst_ip, mac, 100)) {
        return false;
    }
    return net_send_ipv4(mac, src_ip, dst_ip, kIpProtoUdp, buffer, 8 + length);
}

bool udp_recv(U16 local_port, U32* src_ip, U16* src_port, void* payload,
              U32* length, U32 timeout_ticks) {
    const U64 deadline = timer_ticks() + timeout_ticks;
    U8 frame[kNetFrameMax];
    for (;;) {
        IpPacket packet;
        if (net_recv_ipv4(&packet, frame, 0)) {
            if (packet.protocol == kIpProtoUdp && packet.length >= 8) {
                const U8* udp = packet.payload;
                const U16 destination = net_be16(udp + 2);
                const U16 udp_length = net_be16(udp + 4);
                if (destination == local_port && udp_length >= 8 &&
                    udp_length <= packet.length) {
                    const U32 data_length = udp_length - 8;
                    const U32 capacity = length != nullptr ? *length : 0;
                    const U32 copy =
                        data_length < capacity ? data_length : capacity;
                    if (payload != nullptr && copy != 0) {
                        memcpy(payload, udp + 8, copy);
                    }
                    if (length != nullptr) {
                        *length = copy;
                    }
                    if (src_ip != nullptr) {
                        *src_ip = packet.src_ip;
                    }
                    if (src_port != nullptr) {
                        *src_port = net_be16(udp);
                    }
                    return true;
                }
            }
        } else {
            if (timer_ticks() >= deadline) {
                return false;
            }
            cpu_wait_interrupt();
        }
    }
}

bool icmp_ping(U32 dst_ip, U32 timeout_ticks) {
    U8 request[8 + 16];
    memset(request, 0, sizeof(request));
    request[0] = 8;  // echo request
    request[1] = 0;
    net_put_be16(request + 4, 0x4641);
    net_put_be16(request + 6, 1);
    for (U32 index = 0; index < 16; ++index) {
        request[8 + index] = static_cast<U8>('a' + (index % 26));
    }
    net_put_be16(request + 2, 0);
    net_put_be16(request + 2, net_checksum(request, sizeof(request)));

    if (!net_ip_send(dst_ip, kIpProtoIcmp, request, sizeof(request))) {
        return false;
    }

    const U64 deadline = timer_ticks() + timeout_ticks;
    U8 frame[kNetFrameMax];
    for (;;) {
        IpPacket packet;
        if (net_recv_ipv4(&packet, frame, 0)) {
            if (packet.protocol == kIpProtoIcmp && packet.length >= 8 &&
                packet.src_ip == dst_ip && packet.payload[0] == 0 &&
                net_be16(packet.payload + 4) == 0x4641) {
                return true;
            }
        } else {
            if (timer_ticks() >= deadline) {
                return false;
            }
            cpu_wait_interrupt();
        }
    }
}
