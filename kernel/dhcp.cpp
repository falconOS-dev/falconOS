#include "net.h"
#include "lib.h"
#include "timer.h"

namespace {
constexpr U8 kBootRequest = 1;
constexpr U8 kBootReply = 2;
constexpr U32 kMagicCookie = 0x63825363;
constexpr U16 kServerPort = 67;
constexpr U16 kClientPort = 68;

bool parse_reply(const U8* data, U32 length, U32 xid, U8 expected_type,
                 U32* offered_ip, U32* server_id, U32* mask, U32* gateway,
                 U32* dns) {
    if (length < 240 || data[0] != kBootReply) {
        return false;
    }
    if (net_be32(data + 4) != xid) {
        return false;
    }
    if (net_be32(data + 236) != kMagicCookie) {
        return false;
    }

    U8 message_type = 0;
    U32 offset = 240;
    while (offset + 1 < length) {
        const U8 code = data[offset];
        if (code == 255) {
            break;
        }
        if (code == 0) {
            ++offset;
            continue;
        }
        if (offset + 2 > length) {
            break;
        }
        const U8 option_length = data[offset + 1];
        if (offset + 2 + option_length > length) {
            break;
        }
        const U8* option = data + offset + 2;
        switch (code) {
            case 53:
                if (option_length >= 1) {
                    message_type = option[0];
                }
                break;
            case 54:
                if (option_length >= 4 && server_id != nullptr) {
                    *server_id = net_be32(option);
                }
                break;
            case 1:
                if (option_length >= 4 && mask != nullptr) {
                    *mask = net_be32(option);
                }
                break;
            case 3:
                if (option_length >= 4 && gateway != nullptr) {
                    *gateway = net_be32(option);
                }
                break;
            case 6:
                if (option_length >= 4 && dns != nullptr) {
                    *dns = net_be32(option);
                }
                break;
            default:
                break;
        }
        offset += 2 + option_length;
    }

    if (message_type != expected_type) {
        return false;
    }
    if (offered_ip != nullptr) {
        *offered_ip = net_be32(data + 16);
    }
    return true;
}

U32 build_request(U8* packet, U32 xid, U8 message_type, U32 offered,
                  U32 server_id) {
    memset(packet, 0, 576);
    packet[0] = kBootRequest;
    packet[1] = 1;  // Ethernet
    packet[2] = 6;  // hardware address length
    net_put_be32(packet + 4, xid);
    net_put_be16(packet + 10, 0x8000);  // broadcast reply
    memcpy(packet + 28, net_mac(), kMacLength);
    net_put_be32(packet + 236, kMagicCookie);

    U8* cursor = packet + 240;
    *cursor++ = 53;
    *cursor++ = 1;
    *cursor++ = message_type;
    if (message_type == 3) {
        *cursor++ = 50;  // requested IP
        *cursor++ = 4;
        net_put_be32(cursor, offered);
        cursor += 4;
        *cursor++ = 54;  // server identifier
        *cursor++ = 4;
        net_put_be32(cursor, server_id);
        cursor += 4;
    }
    *cursor++ = 55;  // parameter request list
    *cursor++ = 3;
    *cursor++ = 1;
    *cursor++ = 3;
    *cursor++ = 6;
    *cursor++ = 255;
    return static_cast<U32>(cursor - packet);
}
}  // namespace

bool net_dhcp(U32 timeout_ticks) {
    const U32 xid = net_random();
    U8 packet[576];
    U8 reply[1500];

    U32 length = build_request(packet, xid, 1, 0, 0);
    if (!udp_send(0, 0xFFFFFFFFu, kClientPort, kServerPort, packet, length,
                  true)) {
        return false;
    }

    const U64 offer_deadline = timer_ticks() + timeout_ticks;
    U32 offered = 0;
    U32 server_id = 0;
    bool got_offer = false;
    while (timer_ticks() < offer_deadline && !got_offer) {
        U32 reply_length = sizeof(reply);
        if (!udp_recv(kClientPort, nullptr, nullptr, reply, &reply_length, 10)) {
            continue;
        }
        got_offer = parse_reply(reply, reply_length, xid, 2, &offered,
                                &server_id, nullptr, nullptr, nullptr);
    }
    if (!got_offer || offered == 0) {
        return false;
    }

    length = build_request(packet, xid, 3, offered, server_id);
    if (!udp_send(0, 0xFFFFFFFFu, kClientPort, kServerPort, packet, length,
                  true)) {
        return false;
    }

    const U64 ack_deadline = timer_ticks() + timeout_ticks;
    bool got_ack = false;
    U32 mask = 0;
    U32 gateway = 0;
    U32 dns = 0;
    while (timer_ticks() < ack_deadline && !got_ack) {
        U32 reply_length = sizeof(reply);
        if (!udp_recv(kClientPort, nullptr, nullptr, reply, &reply_length, 10)) {
            continue;
        }
        U32 acknowledged = 0;
        got_ack = parse_reply(reply, reply_length, xid, 5, &acknowledged,
                              nullptr, &mask, &gateway, &dns);
        if (got_ack && acknowledged != 0) {
            offered = acknowledged;
        }
    }
    if (!got_ack) {
        return false;
    }

    if (mask == 0) {
        mask = net_ip(255, 255, 255, 0);
    }
    net_configure(offered, mask, gateway, dns);
    return true;
}
