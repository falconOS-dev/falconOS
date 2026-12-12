#include "io.h"
#include "keyboard.h"
#include "lib.h"
#include "paging.h"
#include "tcp_session.h"
#include "timer.h"

extern "C" U64 read_cr3();
extern "C" void cpu_wait_interrupt();

namespace {
constexpr U64 kError = static_cast<U64>(-1);
constexpr U32 kSocketFdBase = 3;
constexpr U32 kMaxSockets = kTcpSessionMax;

constexpr U32 kAfInet = 2;   // AF_INET
constexpr U32 kSockStream = 1;  // SOCK_STREAM

constexpr short kPollIn = 0x0001;
constexpr short kPollOut = 0x0004;
constexpr short kPollHup = 0x0010;
constexpr short kPollNval = 0x0020;

struct SocketSlot {
    bool active;
    int tcp;  // tcp session slot or -1
};

SocketSlot g_sockets[kMaxSockets];

struct PollFdKernel {
    int fd;
    short events;
    short revents;
};

bool user_range_ok(U64 address, U64 length) {
    if (length == 0) return true;
    if (address < kUserBase) return false;
    const U64 end = address + length;
    if (end < address) return false;
    return end <= kUserBase + kUserRegionSize;
}

bool user_range_mapped(U64 address, U64 length) {
    if (length == 0) return true;
    if (!user_range_ok(address, length)) return false;
    const U64 cr3 = read_cr3();
    const U64 first_page = address & ~0xFFFULL;
    const U64 last_page = (address + length - 1) & ~0xFFFULL;
    for (U64 page = first_page; page <= last_page; page += 0x1000) {
        if (paging_user_physical(cr3, page) == 0) return false;
    }
    return true;
}

SocketSlot* slot_for_fd(U32 fd) {
    if (fd < kSocketFdBase) return nullptr;
    const U32 index = fd - kSocketFdBase;
    if (index >= kMaxSockets || !g_sockets[index].active) return nullptr;
    return &g_sockets[index];
}
}  // namespace

U64 socket_sys_socket(U64 domain, U64 type, U64 protocol) {
    if (domain != kAfInet || type != kSockStream) return kError;
    if (protocol != 0 && protocol != 6 /*IPPROTO_TCP*/) return kError;

    for (U32 index = 0; index < kMaxSockets; ++index) {
        if (!g_sockets[index].active) {
            g_sockets[index].active = true;
            g_sockets[index].tcp = -1;
            return kSocketFdBase + index;
        }
    }
    return kError;
}

U64 socket_sys_connect(U32 fd, U64 addr_address, U64 addrlen) {
    SocketSlot* slot = slot_for_fd(fd);
    if (slot == nullptr) return kError;
    if (addrlen < 16) return kError;  // sizeof(sockaddr_in)
    if (!user_range_mapped(addr_address, 16)) return kError;

    const auto* raw = reinterpret_cast<const U8*>(addr_address);
    const U16 family =
        static_cast<U16>(raw[0] | (static_cast<U16>(raw[1]) << 8));
    if (family != kAfInet) return kError;

    const U16 port =
        static_cast<U16>((static_cast<U16>(raw[2]) << 8) | raw[3]);
    const U32 ip = (static_cast<U32>(raw[4]) << 24) |
                   (static_cast<U32>(raw[5]) << 16) |
                   (static_cast<U32>(raw[6]) << 8) |
                   static_cast<U32>(raw[7]);

    const int tcp = tcp_session_connect(ip, port, 500 /*ticks*/);
    if (tcp < 0) return kError;
    slot->tcp = tcp;
    return 0;
}

U64 socket_sys_send(U32 fd, U64 buffer, U64 length, U32 flags) {
    (void)flags;
    SocketSlot* slot = slot_for_fd(fd);
    if (slot == nullptr || slot->tcp < 0) return kError;
    if (length == 0) return 0;
    if (!user_range_mapped(buffer, length)) return kError;

    // send_segment chunks internally; pass through
    const int sent = tcp_session_send(static_cast<U32>(slot->tcp),
                                      reinterpret_cast<const void*>(buffer),
                                      static_cast<U32>(length));
    return sent < 0 ? kError : static_cast<U64>(sent);
}

U64 socket_sys_recv(U32 fd, U64 buffer, U64 length, U32 flags) {
    (void)flags;
    SocketSlot* slot = slot_for_fd(fd);
    if (slot == nullptr || slot->tcp < 0) return kError;
    if (length == 0) return 0;
    if (!user_range_ok(buffer, length)) return kError;

    // Read into a kernel staging buffer, then copy out.  Cap at one call's
    // staging size; callers can loop.
    U8 staging[4096];
    U32 want = static_cast<U32>(length);
    if (want > sizeof(staging)) want = sizeof(staging);
    if (!user_range_mapped(buffer, want)) return kError;

    const int got = tcp_session_recv(static_cast<U32>(slot->tcp), staging,
                                     want, 500 /*ticks*/);
    if (got < 0) return kError;
    if (got != 0) {
        memcpy(reinterpret_cast<void*>(buffer), staging, (U32)got);
    }
    return static_cast<U64>(got);
}

U64 socket_sys_close(U32 fd) {
    if (fd == 0 || fd == 1 || fd == 2) return 0;  // console
    SocketSlot* slot = slot_for_fd(fd);
    if (slot == nullptr) return kError;
    if (slot->tcp >= 0) tcp_session_close(static_cast<U32>(slot->tcp));
    slot->active = false;
    slot->tcp = -1;
    return 0;
}

U64 socket_sys_poll(U64 fds_address, U64 nfds, S64 timeout_ms) {
    if (nfds == 0) return 0;
    if (nfds > 32) return kError;
    const U64 bytes = nfds * sizeof(PollFdKernel);
    if (!user_range_mapped(fds_address, bytes)) return kError;

    PollFdKernel local[32];
    memcpy(local, reinterpret_cast<const void*>(fds_address), bytes);

    U64 ticks_needed = 0;
    if (timeout_ms > 0) {
        ticks_needed = static_cast<U64>(timeout_ms) / 10 + 1;  // 100 Hz
    }
    const bool infinite = timeout_ms < 0;
    const U64 deadline = timer_ticks() + ticks_needed;

    for (;;) {
        int ready = 0;
        for (U64 index = 0; index < nfds; ++index) {
            PollFdKernel& entry = local[index];
            short revents = 0;
            const int fd = entry.fd;
            const short events = entry.events;

            if (fd < 0) { entry.revents = 0; continue; }

            if (fd == 0) {
                if ((events & kPollIn) != 0 &&
                    (keyboard_read_ready() || serial_read_ready()))
                    revents |= kPollIn;
            } else if (fd == 1 || fd == 2) {
                if ((events & kPollOut) != 0) revents |= kPollOut;
            } else if (fd >= (int)kSocketFdBase &&
                       fd < (int)(kSocketFdBase + kMaxSockets)) {
                SocketSlot* slot = slot_for_fd((U32)fd);
                if (slot == nullptr) {
                    revents |= kPollNval;
                } else if (slot->tcp < 0) {
                    // socket created but not connected; writable when connected
                    if ((events & kPollOut) != 0) { /* not ready */ }
                } else {
                    const U32 session = (U32)slot->tcp;
                    const U32 pending = tcp_session_pending(session);
                    const bool closed = tcp_session_closed(session);
                    if ((events & kPollIn) != 0 && pending != 0)
                        revents |= kPollIn;
                    if ((events & kPollOut) != 0) revents |= kPollOut;
                    if (closed) revents |= kPollHup;  // always reported
                    if (closed && pending == 0 && (events & kPollIn) != 0)
                        revents |= kPollIn;  // read returns EOF
                }
            } else {
                revents |= kPollNval;
            }

            entry.revents = revents;
            if (revents != 0) ++ready;
        }

        const bool timed_out = timeout_ms == 0 ||
                               (!infinite && timer_ticks() >= deadline);
        if (ready != 0 || timed_out) {
            memcpy(reinterpret_cast<void*>(fds_address), local, bytes);
            return static_cast<U64>(ready);
        }
        // Briefly sleep; PIT wakes us; sockets pump on re-scan.
        if (timer_ticks() + 1 < deadline || infinite) {
            cpu_wait_interrupt();
        } else {
            cpu_wait_interrupt();
        }
    }
}
