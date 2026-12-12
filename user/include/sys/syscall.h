#pragma once

// falconOS userland system call numbers (int 0x80 ABI).

#define SYS_EXIT 0
#define SYS_WRITE 1
#define SYS_READ 2
#define SYS_GETPID 3
#define SYS_YIELD 4
#define SYS_SBRK 5
#define SYS_THREAD_CREATE 6
#define SYS_THREAD_EXIT 7
#define SYS_THREAD_JOIN 8
#define SYS_SOCKET 9
#define SYS_CONNECT 10
#define SYS_SEND 11
#define SYS_RECV 12
#define SYS_CLOSE 13
#define SYS_POLL 14
#define SYS_INSTALLER 15
#define SYS_FS_MOUNT 16
#define SYS_FS_WRITE 17
#define SYS_FS_READ 18
#define SYS_FS_MKDIR 19
#define SYS_FS_LIST 20
#define SYS_BOOTMODE 21
#define SYS_DEVINFO 22

#define SYSCALL_VECTOR 0x80

#ifdef __cplusplus
extern "C" {
#endif

long sys_syscall0(long number);
long sys_syscall1(long number, long a0);
long sys_syscall2(long number, long a0, long a1);
long sys_syscall3(long number, long a0, long a1, long a2);
long sys_syscall4(long number, long a0, long a1, long a2, long a3);

#ifdef __cplusplus
}
#endif
