#pragma once

#include "bootinfo.h"

constexpr U32 kMacLength = 6;
constexpr U32 kNetFrameMax = 1536;
constexpr U32 kNetMtu = 1500;

constexpr U16 kEthTypeIpv4 = 0x0800;
constexpr U16 kEthTypeArp = 0x0806;
constexpr U8 kIpProtoIcmp = 1;
constexpr U8 kIpProtoTcp = 6;
constexpr U8 kIpProtoUdp = 17;

struct IpPacket {
    U32 src_ip;
    U32 dst_ip;
    U8 protocol;
    const U8* src_mac;   // points into the caller's frame buffer
    const U8* payload;   // points into the caller's frame buffer
    U32 length;
    bool broadcast;
};

U16 net_be16(const U8* pointer);
U32 net_be32(const U8* pointer);
void net_put_be16(U8* pointer, U16 value);
void net_put_be32(U8* pointer, U32 value);
U32 net_ip(U8 a, U8 b, U8 c, U8 d);
U16 net_checksum(const void* data, U32 length);
U16 net_checksum_pseudo(U32 src, U32 dst, U8 protocol, const void* data,
                        U32 length);
U32 net_random();
void net_write_ip(U32 address);

bool net_init();
bool net_link_up();
const U8* net_mac();

U32 net_local_ip();
U32 net_subnet_mask();
U32 net_gateway_ip();
U32 net_dns_ip();
void net_configure(U32 ip, U32 mask, U32 gateway, U32 dns);

// Sends a complete IPv4 packet (header built here) through the NIC.
bool net_send_ipv4(const U8* dst_mac, U32 src_ip, U32 dst_ip, U8 protocol,
                   const void* payload, U32 length);
// Resolves ARP for the next hop and sends a payload.
bool net_ip_send(U32 dst_ip, U8 protocol, const void* payload, U32 length);

// Polls until one IPv4 frame arrives or the timeout (PIT ticks) expires.
// ARP frames are consumed and cached on the way.
bool net_recv_ipv4(IpPacket* packet, U8* frame_buffer, U32 timeout_ticks);

bool arp_resolve(U32 address, U8* mac_out, U32 timeout_ticks);

bool udp_send(U32 src_ip, U32 dst_ip, U16 src_port, U16 dst_port,
              const void* payload, U32 length, bool broadcast);
bool udp_recv(U16 local_port, U32* src_ip, U16* src_port, void* payload,
              U32* length, U32 timeout_ticks);

bool icmp_ping(U32 dst_ip, U32 timeout_ticks);

bool net_dhcp(U32 timeout_ticks);
bool net_dns_lookup(U32 server, const char* name, U32* address,
                    U32 timeout_ticks);
bool net_tcp_echo(U32 dst_ip, U16 port, const void* payload, U32 length,
                  U32 timeout_ticks);

void net_selftest();
