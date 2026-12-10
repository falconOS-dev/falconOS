#include "net.h"
#include "lib.h"
#include "timer.h"
#include "tcp_session.h"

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

/* ------------------------------------------------------------------ */
/* M5: persistent TCP sessions                                         */
/* ------------------------------------------------------------------ */

namespace {
struct TcpSessionSlot {
    bool active;
    U32 remote_ip;
    U16 remote_port;
    U16 local_port;
    U32 send_next;
    U32 recv_next;
    U8 rx_pending[kTcpSessionRxSize];
    U32 rx_len;
    bool peer_closed;
};

TcpSessionSlot g_sessions[kTcpSessionMax];

bool session_ok(U32 slot) {
    return slot < kTcpSessionMax && g_sessions[slot].active;
}

// Consume one matching incoming segment for `s`, if any, in-order; append
// payload; handle ACK/FIN/RST; send ACKs.  Returns true if a segment was
// consumed.
bool session_pump_once(TcpSessionSlot& s, U32 timeout_ticks) {
    U8 frame[kNetFrameMax];
    Segment segment;
    if (!wait_segment(s.local_port, s.remote_ip, s.remote_port, &segment,
                      frame, timeout_ticks)) {
        return false;
    }
    if ((segment.flags & kRst) != 0) {
        s.peer_closed = true;
        s.active = false;
        return true;
    }

    if (segment.length != 0 && segment.seq == s.recv_next) {
        const U32 space = kTcpSessionRxSize - s.rx_len;
        const U32 copy =
            segment.length < space ? segment.length : space;
        memcpy(s.rx_pending + s.rx_len, segment.payload, copy);
        s.rx_len += copy;
        s.recv_next += segment.length;  // count full segment, drop overflow
        if (!send_segment(s.remote_ip, s.local_port, s.remote_port,
                          s.send_next, s.recv_next, kAck, nullptr, 0)) {
            // keep going; retransmission is out of scope
        }
    } else {
        // duplicate / out-of-order / pure ACK; resend current ACK
        send_segment(s.remote_ip, s.local_port, s.remote_port, s.send_next,
                     s.recv_next, kAck, nullptr, 0);
    }

    if ((segment.flags & kFin) != 0) {
        const U32 fin_seq = segment.seq + segment.length;
        if (fin_seq == s.recv_next) {
            s.recv_next += 1;
            s.peer_closed = true;
            send_segment(s.remote_ip, s.local_port, s.remote_port,
                         s.send_next, s.recv_next, kAck, nullptr, 0);
        }
    }
    return true;
}
}  // namespace

int tcp_session_connect(U32 ip, U16 port, U32 timeout_ticks) {
    U32 slot_index = kTcpSessionMax;
    for (U32 index = 0; index < kTcpSessionMax; ++index) {
        if (!g_sessions[index].active) { slot_index = index; break; }
    }
    if (slot_index == kTcpSessionMax) return -1;

    TcpSessionSlot& s = g_sessions[slot_index];
    memset(&s, 0, sizeof(s));
    s.remote_ip = ip;
    s.remote_port = port;
    s.local_port =
        static_cast<U16>(49152 + (net_random() & 0x3FFF));
    const U32 initial_seq = net_random();
    s.send_next = initial_seq;

    bool established = false;
    U8 frame[kNetFrameMax];
    Segment segment;
    for (U32 attempt = 0; attempt < 3 && !established; ++attempt) {
        if (!send_segment(ip, s.local_port, port, initial_seq, 0, kSyn,
                          nullptr, 0)) {
            memset(&s, 0, sizeof(s));
            return -1;
        }
        const U64 deadline = timer_ticks() + (timeout_ticks > 300 ? 300 : timeout_ticks);
        while (timer_ticks() < deadline) {
            if (!wait_segment(s.local_port, ip, port, &segment, frame, 10)) {
                continue;
            }
            if ((segment.flags & kRst) != 0) {
                memset(&s, 0, sizeof(s));
                return -1;
            }
            if ((segment.flags & (kSyn | kAck)) == (kSyn | kAck) &&
                segment.ack_number == initial_seq + 1) {
                established = true;
                break;
            }
        }
    }
    if (!established) {
        memset(&s, 0, sizeof(s));
        return -1;
    }

    s.recv_next = segment.seq + 1;
    s.send_next = initial_seq + 1;
    s.active = true;
    if (!send_segment(ip, s.local_port, port, s.send_next, s.recv_next,
                      kAck, nullptr, 0)) {
        memset(&s, 0, sizeof(s));
        return -1;
    }
    return (int)slot_index;
}

int tcp_session_send(U32 slot, const void* data, U32 length) {
    if (!session_ok(slot) || data == nullptr || length == 0) return -1;
    TcpSessionSlot& s = g_sessions[slot];
    const auto* bytes = static_cast<const U8*>(data);
    U32 sent = 0;
    while (sent < length) {
        U32 chunk = length - sent;
        if (chunk > 1200) chunk = 1200;
        if (!send_segment(s.remote_ip, s.local_port, s.remote_port,
                          s.send_next, s.recv_next, kPsh | kAck,
                          bytes + sent, chunk)) {
            return sent == 0 ? -1 : (int)sent;
        }
        s.send_next += chunk;
        sent += chunk;
    }
    return (int)sent;
}

int tcp_session_recv(U32 slot, void* data, U32 length, U32 timeout_ticks) {
    if (!session_ok(slot) || data == nullptr || length == 0) return -1;
    TcpSessionSlot& s = g_sessions[slot];

    if (s.rx_len == 0) {
        const U64 deadline = timer_ticks() + timeout_ticks;
        for (;;) {
            if (session_pump_once(s, timeout_ticks != 0 ? 5 : 0)) {
                if (s.rx_len != 0) break;
                if (s.peer_closed || !s.active) break;
                if (timer_ticks() >= deadline) break;
                continue;
            }
            if (s.rx_len != 0) break;
            if (timer_ticks() >= deadline || !s.active) break;
            if (timeout_ticks == 0) break;
            cpu_wait_interrupt();
        }
    }

    U32 take = s.rx_len < length ? s.rx_len : length;
    memcpy(data, s.rx_pending, take);
    s.rx_len -= take;
    if (s.rx_len != 0) {
        memmove(s.rx_pending, s.rx_pending + take, s.rx_len);
    }
    return (int)take;
}

bool tcp_session_readable(U32 slot) {
    if (!session_ok(slot)) return false;
    TcpSessionSlot& s = g_sessions[slot];
    // Pump with a tiny timeout only if we have nothing yet.
    if (s.rx_len == 0) session_pump_once(s, 0);
    return s.rx_len != 0 || s.peer_closed || !s.active;
}

U32 tcp_session_pending(U32 slot) {
    if (slot >= kTcpSessionMax) return 0;
    // pump without blocking
    if (g_sessions[slot].active && g_sessions[slot].rx_len == 0) {
        session_pump_once(g_sessions[slot], 0);
    }
    return slot < kTcpSessionMax ? g_sessions[slot].rx_len : 0;
}

bool tcp_session_closed(U32 slot) {
    if (slot >= kTcpSessionMax) return false;
    return g_sessions[slot].peer_closed || !g_sessions[slot].active;
}

bool tcp_session_active(U32 slot) { return session_ok(slot); }

void tcp_session_close(U32 slot) {
    if (slot >= kTcpSessionMax) return;
    TcpSessionSlot& s = g_sessions[slot];
    if (s.active) {
        send_segment(s.remote_ip, s.local_port, s.remote_port, s.send_next,
                     s.recv_next, kFin | kAck, nullptr, 0);
    }
    memset(&s, 0, sizeof(s));
}
