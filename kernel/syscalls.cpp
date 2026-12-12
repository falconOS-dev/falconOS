#include "syscalls.h"
#include "bootmode.h"
#include "devinfo.h"
#include "heap.h"
#include "idt.h"
#include "io.h"
#include "keyboard.h"
#include "lib.h"
#include "m7_installer.h"
#include "paging.h"
#include "sched.h"
#include "syscalls.h"
#include "timer.h"
#include "usermode.h"
#include "vfs.h"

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
        int value = keyboard_try_getc();
        if (value < 0) {
            value = serial_try_getc();  // serial REPL still works
        }
        if (value < 0) {
            break;
        }
        out[produced++] = static_cast<U8>(value);
    }
    return produced;
}

U64 sys_sbrk(S64 increment) { return usermode_sbrk(increment); }

bool copy_user_string(U64 address, char* out, U32 capacity) {
    if (address == 0 || out == nullptr || capacity == 0) return false;
    U32 i = 0;
    while (i + 1 < capacity) {
        const U64 current = address + i;
        if (current < address || !user_range_ok(current, 1)) return false;
        if (!user_range_mapped(current, 1)) return false;
        const char value = *reinterpret_cast<const char*>(current);
        out[i] = value;
        if (value == '\0') return true;
        ++i;
    }
    out[capacity - 1] = '\0';
    return false;
}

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

namespace {
// Kept out of syscall_dispatch: FsDirEntry is large, and the whole list must
// not inflate the interrupt-time stack frame of every syscall.
__attribute__((noinline)) U64 fs_syscall(U64 number, U64 a0, U64 a1, U64 a2) {
    char path[kFsNameMax];

    switch (number) {
        case syscalls::kFsMount:
            return a0 <= 0xFFFFFFFFULL &&
                           m7_mount_falconfs_disk_index(static_cast<U32>(a0))
                       ? 0
                       : kRetError;
        case syscalls::kFsWrite:
            if (!copy_user_string(a0, path, sizeof(path))) return kRetError;
            if (a2 != 0 && !user_range_mapped(a1, a2)) return kRetError;
            return vfs_write(path, reinterpret_cast<const void*>(a1),
                             static_cast<U32>(a2))
                       ? a2
                       : kRetError;
        case syscalls::kFsRead: {
            if (!copy_user_string(a0, path, sizeof(path))) return kRetError;
            if (a2 != 0 && !user_range_ok(a1, a2)) return kRetError;
            if (a2 != 0 && !user_range_mapped(a1, a2)) return kRetError;
            U32 read_len = 0;
            if (!vfs_read(path, reinterpret_cast<void*>(a1), static_cast<U32>(a2),
                          &read_len)) {
                return kRetError;
            }
            return read_len;
        }
        case syscalls::kFsMkdir:
            if (!copy_user_string(a0, path, sizeof(path))) return kRetError;
            return vfs_mkdir(path) ? 0 : kRetError;
        case syscalls::kFsList: {
            if (!copy_user_string(a0, path, sizeof(path))) return kRetError;
            if (a1 == 0 || a2 == 0) return kRetError;
            if (!user_range_mapped(a1, a2)) return kRetError;

            auto* entries = static_cast<FsDirEntry*>(
                kmalloc(sizeof(FsDirEntry) * 16));
            if (entries == nullptr) return kRetError;
            memset(entries, 0, sizeof(FsDirEntry) * 16);
            const U32 count = vfs_list(path, entries, 16);
            U32 used = 0;
            auto* out = reinterpret_cast<U8*>(a1);
            for (U32 i = 0; i < count && used + 1 < a2; ++i) {
                for (U32 j = 0; entries[i].name[j] != '\0' && used + 1 < a2;
                     ++j) {
                    out[used++] = static_cast<U8>(entries[i].name[j]);
                }
                if (entries[i].is_dir && used + 1 < a2) out[used++] = '/';
                if (used + 1 < a2) out[used++] = '\n';
            }
            out[used] = 0;
            kfree(entries);
            return used;
        }
        default:
            return kRetError;
    }
}
}  // namespace

namespace {
// Out of line for the same reason as fs_syscall: keep the 4 KiB report
// buffer off every syscall's stack frame.
__attribute__((noinline)) U64 devinfo_syscall(U64 topic, U64 buffer, U64 length) {
    if (length == 0 || length > 8192 || !user_range_mapped(buffer, length)) {
        return kRetError;
    }
    auto* text = static_cast<char*>(kmalloc(length));
    if (text == nullptr) return kRetError;

    TextBuf out;
    out.init(text, static_cast<U32>(length));
    devinfo_report(topic, out);

    memcpy(reinterpret_cast<void*>(buffer), text, out.used);
    kfree(text);
    return out.used;
}
}  // namespace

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
        case syscalls::kInstaller:
            if (a0 == static_cast<U64>(-1)) {
                m7_installer_list_disks();
                result = 0;
            } else if (a0 > 0xFFFFFFFFULL) {
                result = kRetError;
            } else {
                char confirmation[64];
                memset(confirmation, 0, sizeof(confirmation));
                if (a1 != 0) copy_user_string(a1, confirmation, sizeof(confirmation));
                result = m7_installer_install(static_cast<U32>(a0), confirmation)
                             ? 0
                             : kRetError;
            }
            break;
        case syscalls::kFsMount:
        case syscalls::kFsWrite:
        case syscalls::kFsRead:
        case syscalls::kFsMkdir:
        case syscalls::kFsList:
            result = fs_syscall(number, a0, a1, a2);
            break;
        case syscalls::kBootmode:
            result = bootmode_live() ? FALCON_BOOT_FLAG_LIVE : 0;
            break;
        case syscalls::kDevInfo:
            result = devinfo_syscall(a0, a1, a2);
            break;
        default:
            result = kRetError;
            break;
    }

    frame->rax = result;
}
