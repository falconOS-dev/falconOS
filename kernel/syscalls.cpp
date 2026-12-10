#include "syscalls.h"
#include "idt.h"
#include "io.h"
#include "lib.h"
#include "paging.h"
#include "sched.h"
#include "timer.h"
#include "usermode.h"

extern "C" U64 read_cr3();

namespace {
constexpr U64 kRetError = static_cast<U64>(-1);
constexpr U64 kConsoleFd = 1;  // stdout; stderr shares serial

bool user_range_ok(U64 address, U64 length) {
    if (length == 0) {
        return true;
    }
    if (address < kUserBase) {
        return false;
    }
    const U64 end = address + length;
    if (end < address) {
        return false;  // wraparound
    }
    return end <= kUserBase + kUserRegionSize;
}

bool user_range_mapped(U64 address, U64 length) {
    if (length == 0) {
        return true;
    }
    if (!user_range_ok(address, length)) {
        return false;
    }
    const U64 cr3 = read_cr3();
    U64 first_page = address & ~0xFFFULL;
    U64 last_page = (address + length - 1) & ~0xFFFULL;
    for (U64 page = first_page; page <= last_page; page += 0x1000) {
        if (paging_user_physical(cr3, page) == 0) {
            return false;
        }
    }
    return true;
}

U64 sys_write(U32 fd, U64 buffer, U64 length) {
    if (fd == 1 || fd == 2 || fd == kConsoleFd) {
        if (!user_range_mapped(buffer, length)) {
            return kRetError;
        }
        const auto* bytes = reinterpret_cast<const U8*>(buffer);
        for (U64 index = 0; index < length; ++index) {
            const char c = static_cast<char>(bytes[index]);
            if (c == '\n') {
                serial_putc('\r');
            }
            serial_putc(c);
        }
        return length;
    }
    // sockets handled elsewhere (see syscalls_socket.cpp); console + tty only
    // here.  Unknown fds fail.
    return kRetError;
}

U64 sys_read(U32 fd, U64 buffer, U64 length) {
    if (fd != 0) {
        return kRetError;
    }
    if (length == 0) {
        return 0;
    }
    if (!user_range_ok(buffer, length) || !user_range_mapped(buffer, 1)) {
        return kRetError;
    }
    // The console read path: read whatever is available, up to `length`.
    U64 produced = 0;
    auto* out = reinterpret_cast<U8*>(buffer);
    while (produced < length) {
        const int value = serial_try_getc();
        if (value < 0) {
            break;
        }
        out[produced++] = static_cast<U8>(value);
    }
    return produced;
}

U64 sys_sbrk(S64 increment) { return usermode_sbrk(increment); }

U64 sys_thread_create(U64 rip, U64 arg) {
    void* space_ptr = sched_current_space();
    if (space_ptr == nullptr || rip < kUserBase ||
        rip >= kUserBase + kUserRegionSize) {
        return kRetError;
    }
    auto* space = static_cast<UserSpace*>(space_ptr);

    const U64 id = sched_next_id();
    if (id >= kUserStackSlots) {
        return kRetError;
    }

    const U64 user_stack_base = kUserStacksBase + id * kUserStackSize;
    const U64 user_stack_top =
        (user_stack_base + kUserStackSize - 16) & ~0xFULL;

    for (U64 offset = 0; offset < kUserStackSize; offset += 0x1000) {
        if (paging_alloc_user_page(space->pml4, user_stack_base + offset,
                                   true) == 0) {
            return kRetError;
        }
    }

    const U64 new_id = sched_create_user(rip, arg, user_stack_top,
                                         user_stack_base, kUserStackSize,
                                         space->pml4, space, "user-thread");
    return new_id == 0 ? kRetError : new_id;
}
}  // namespace

// --- sockets: implemented in sockets.cpp ------------------------------------
extern U64 socket_sys_socket(U64 domain, U64 type, U64 protocol);
extern U64 socket_sys_connect(U32 fd, U64 addr, U64 addrlen);
extern U64 socket_sys_send(U32 fd, U64 buffer, U64 length, U32 flags);
extern U64 socket_sys_recv(U32 fd, U64 buffer, U64 length, U32 flags);
extern U64 socket_sys_close(U32 fd);
extern U64 socket_sys_poll(U64 fds, U64 nfds, S64 timeout_ms);

extern "C" void syscall_dispatch(InterruptFrame* frame) {
    if (frame == nullptr) {
        return;
    }

    const U64 number = frame->rax;
    const U64 a0 = frame->rdi;
    const U64 a1 = frame->rsi;
    const U64 a2 = frame->rdx;
    const U64 a3 = frame->r10;
    (void)a3;

    U64 result = kRetError;

    switch (number) {
        case syscalls::kExit:
            sched_exit_current(frame, a0);
            break;  // unreachable
        case syscalls::kWrite:
            result = sys_write(static_cast<U32>(a0), a1, a2);
            break;
        case syscalls::kRead:
            result = sys_read(static_cast<U32>(a0), a1, a2);
            break;
        case syscalls::kGetpid:
            result = sched_current_id();
            break;
        case syscalls::kYield:
            thread_yield();
            result = 0;
            break;
        case syscalls::kSbrk:
            result = sys_sbrk(static_cast<S64>(a0));
            break;
        case syscalls::kThreadCreate:
            result = sys_thread_create(a0, a1);
            break;
        case syscalls::kThreadExit:
            sched_exit_current(frame, a0);
            break;  // unreachable
        case syscalls::kThreadJoin:
            result = sched_thread_join(a0) ? 0 : kRetError;
            break;
        case syscalls::kSocket:
            result = socket_sys_socket(a0, a1, a2);
            break;
        case syscalls::kConnect:
            result = socket_sys_connect(static_cast<U32>(a0), a1, a2);
            break;
        case syscalls::kSend:
            result = socket_sys_send(static_cast<U32>(a0), a1, a2,
                                     static_cast<U32>(a3));
            break;
        case syscalls::kRecv:
            result = socket_sys_recv(static_cast<U32>(a0), a1, a2,
                                     static_cast<U32>(a3));
            break;
        case syscalls::kClose:
            result = socket_sys_close(static_cast<U32>(a0));
            break;
        case syscalls::kPoll:
            result = socket_sys_poll(a0, a1, static_cast<S64>(a2));
            break;
        default:
            result = kRetError;
            break;
    }

    frame->rax = result;
}
