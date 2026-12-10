#include "net.h"
#include "lib.h"
#include "timer.h"

namespace {
constexpr U8 kFin = 0x01;
constexpr U8 kSyn = 0x02;
constexpr U8 kRst = 0x04;
constexpr U8 kPsh = 0x08;
constexpr U8 kAck = 0x10;

struct Segment {
    U16 src_port;
    U16 dst_port;
    U32 seq;
    U32 ack_number;
    U8 flags;
    const U8* payload;
    U32 length;
};

extern "C" void cpu_wait_interrupt();

bool send_segment(U32 dst_ip, U16 src_port, U16 dst_port, U32 seq, U32 ack,
                  U8 flags, const U8* payload, U32 length) {
    if (length > 1200) {
        return false;
    }

    U8 buffer[20 + 1200];
    net_put_be16(buffer + 0, src_port);
    net_put_be16(buffer + 2, dst_port);
    net_put_be32(buffer + 4, seq);
    net_put_be32(buffer + 8, ack);
    buffer[12] = 5 << 4;  // 20-byte header
    buffer[13] = flags;
    net_put_be16(buffer + 14, 8192);
    net_put_be16(buffer + 16, 0);
    net_put_be16(buffer + 18, 0);
    if (length != 0) {
        memcpy(buffer + 20, payload, length);
    }

    const U16 sum = net_checksum_pseudo(net_local_ip(), dst_ip, kIpProtoTcp,
                                        buffer, 20 + length);
    net_put_be16(buffer + 16, sum == 0 ? 0xFFFF : sum);
    return net_ip_send(dst_ip, kIpProtoTcp, buffer, 20 + length);
}

bool wait_segment(U16 local_port, U32 peer_ip, U16 peer_port, Segment* out,
                  U8* frame, U32 timeout_ticks) {
    const U64 deadline = timer_ticks() + timeout_ticks;
    for (;;) {
        IpPacket packet;
        if (net_recv_ipv4(&packet, frame, 0)) {
            if (packet.protocol == kIpProtoTcp && packet.length >= 20 &&
                packet.src_ip == peer_ip) {
                const U8* tcp = packet.payload;
                const U32 header_length =
                    static_cast<U32>(tcp[12] >> 4) * 4;
                if (header_length >= 20 && header_length <= packet.length) {
                    const U16 source = net_be16(tcp + 0);
                    const U16 destination = net_be16(tcp + 2);
                    if (source == peer_port && destination == local_port) {
                        out->src_port = source;
                        out->dst_port = destination;
                        out->seq = net_be32(tcp + 4);
                        out->ack_number = net_be32(tcp + 8);
                        out->flags = tcp[13];
                        out->payload = tcp + header_length;
                        out->length = packet.length - header_length;
                        return true;
                    }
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
}  // namespace

bool net_tcp_echo(U32 dst_ip, U16 port, const void* payload_data, U32 length,
                  U32 timeout_ticks) {
    const auto* payload = static_cast<const U8*>(payload_data);
    if (length == 0 || length > 1200 || payload == nullptr) {
        return false;
    }

    const U16 local_port = static_cast<U16>(49152 + (net_random() & 0x3FFF));
    const U32 initial_seq = net_random();
    U8 frame[kNetFrameMax];
    Segment segment;

    bool established = false;
    for (U32 attempt = 0; attempt < 3 && !established; ++attempt) {
        if (!send_segment(dst_ip, local_port, port, initial_seq, 0, kSyn,
                          nullptr, 0)) {
            return false;
        }
        const U64 deadline = timer_ticks() + 100;
        while (timer_ticks() < deadline) {
            if (!wait_segment(local_port, dst_ip, port, &segment, frame, 10)) {
                continue;
            }
            if ((segment.flags & kRst) != 0) {
                return false;
            }
            if ((segment.flags & (kSyn | kAck)) == (kSyn | kAck) &&
                segment.ack_number == initial_seq + 1) {
                established = true;
                break;
            }
        }
    }
    if (!established) {
        return false;
    }

    U32 receive_next = segment.seq + 1;
    const U32 send_next = initial_seq + 1 + length;
    if (!send_segment(dst_ip, local_port, port, initial_seq + 1, receive_next,
                      kAck, nullptr, 0)) {
        return false;
    }

    U8 echo[1200];
    U32 received = 0;
    bool sent_data = false;
    U32 attempts = 0;
    U64 retry_at = 0;
    bool echoed = false;

    const U64 deadline = timer_ticks() + timeout_ticks;
    while (timer_ticks() < deadline) {
        if (!sent_data || (attempts < 3 && timer_ticks() >= retry_at)) {
            if (!send_segment(dst_ip, local_port, port, initial_seq + 1,
                              receive_next, kPsh | kAck, payload, length)) {
                return false;
            }
            sent_data = true;
            ++attempts;
            retry_at = timer_ticks() + 50;
        }

        if (!wait_segment(local_port, dst_ip, port, &segment, frame, 5)) {
            continue;
        }
        if ((segment.flags & kRst) != 0) {
            return false;
        }
        if (segment.length != 0 && segment.seq == receive_next) {
            U32 copy = segment.length;
            if (received + copy > sizeof(echo)) {
                copy = static_cast<U32>(sizeof(echo)) - received;
            }
            memcpy(echo + received, segment.payload, copy);
            received += copy;
            receive_next += segment.length;
            if (!send_segment(dst_ip, local_port, port, initial_seq + 1,
                              receive_next, kAck, nullptr, 0)) {
                return false;
            }
        }
        if (received >= length) {
            echoed = memcmp(echo, payload, length) == 0;
            break;
        }
    }
    if (!echoed) {
        return false;
    }

    send_segment(dst_ip, local_port, port, send_next, receive_next,
                 kFin | kAck, nullptr, 0);
    return true;
}
