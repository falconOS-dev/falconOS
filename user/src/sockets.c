/* falconOS userland sockets + poll on top of kernel TCP sessions. */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

uint16_t htons(uint16_t value) {
    return (uint16_t)((value >> 8) | (value << 8));
}

uint16_t ntohs(uint16_t value) { return htons(value); }

uint32_t htonl(uint32_t value) {
    return ((value & 0x000000FFu) << 24) | ((value & 0x0000FF00u) << 8) |
           ((value & 0x00FF0000u) >> 8) | ((value & 0xFF000000u) >> 24);
}

uint32_t ntohl(uint32_t value) { return htonl(value); }

static int parse_octet(const char** p, int* out) {
    int value = 0;
    int digits = 0;
    while (**p >= '0' && **p <= '9') {
        value = value * 10 + (**p - '0');
        if (value > 255) return 0;
        ++*p;
        ++digits;
    }
    if (digits == 0) return 0;
    *out = value;
    return 1;
}

int inet_aton(const char* address, struct in_addr* out) {
    if (address == NULL || out == NULL) return 0;
    const char* p = address;
    int a = 0, b = 0, c = 0, d = 0;
    if (!parse_octet(&p, &a) || *p++ != '.') return 0;
    if (!parse_octet(&p, &b) || *p++ != '.') return 0;
    if (!parse_octet(&p, &c) || *p++ != '.') return 0;
    if (!parse_octet(&p, &d)) return 0;
    if (*p != '\0') return 0;
    uint32_t host_order = ((uint32_t)a << 24) | ((uint32_t)b << 16) |
                          ((uint32_t)c << 8) | (uint32_t)d;
    out->s_addr = htonl(host_order);
    return 1;
}

in_addr_t inet_addr(const char* address) {
    struct in_addr parsed;
    if (!inet_aton(address, &parsed)) return (in_addr_t)-1;
    return parsed.s_addr;
}

int socket(int domain, int type, int protocol) {
    return (int)sys_syscall3(SYS_SOCKET, domain, type, protocol);
}

int connect(int fd, const struct sockaddr* addr, uint32_t addrlen) {
    if (addr == NULL) return -1;
    return (int)sys_syscall3(SYS_CONNECT, fd, (long)(uintptr_t)addr,
                             (long)addrlen);
}

long send(int fd, const void* buf, unsigned long len, int flags) {
    return sys_syscall4(SYS_SEND, fd, (long)(uintptr_t)buf, (long)len,
                        flags);
}

long recv(int fd, void* buf, unsigned long len, int flags) {
    return sys_syscall4(SYS_RECV, fd, (long)(uintptr_t)buf, (long)len,
                        flags);
}

int shutdown(int fd, int how) {
    (void)how;
    return close(fd);
}

int sock_close(int fd);  // in libc

int poll(struct pollfd* fds, unsigned long nfds, int timeout_ms) {
    return (int)sys_syscall3(SYS_POLL, (long)(uintptr_t)fds, (long)nfds,
                             timeout_ms);
}
