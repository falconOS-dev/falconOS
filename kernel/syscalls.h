#pragma once

#include "bootinfo.h"

// falconOS userland ABI (int 0x80), POSIX-shaped names but a compact arg set.

namespace syscalls {
// numbers shared verbatim with userland `sys/syscall.h`
enum Numbers : U64 {
    kExit = 0,
    kWrite = 1,
    kRead = 2,
    kGetpid = 3,
    kYield = 4,
    kSbrk = 5,
    kThreadCreate = 6,
    kThreadExit = 7,
    kThreadJoin = 8,
    kSocket = 9,
    kConnect = 10,
    kSend = 11,
    kRecv = 12,
    kClose = 13,
    kPoll = 14,
    kInstaller = 15,  // M7 in-OS GPT + ESP + FalconFS scratch installer
    kFsMount = 16,    // FS shell + userland checkpoint
    kFsWrite = 17,
    kFsRead = 18,
    kFsMkdir = 19,
    kFsList = 20,
    kBootmode = 21,   // FALCON_BOOT_FLAG_* bits
    kDevInfo = 22,    // (topic, buffer, length) -> bytes of text written
};
}

struct InterruptFrame;

extern "C" void syscall_dispatch(InterruptFrame* frame);