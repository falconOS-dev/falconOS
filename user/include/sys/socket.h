#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AF_INET 2
#define PF_INET AF_INET
#define SOCK_STREAM 1
#define IPPROTO_TCP 6

#define SOCKET_ERROR -1
#define INVALID_SOCKET -1

typedef uint32_t in_addr_t;
typedef uint16_t in_port_t;

struct in_addr {
    in_addr_t s_addr;  // network byte order
};

struct sockaddr_in {
    uint16_t sin_family;     // AF_INET
    uint16_t sin_port;       // network byte order
    struct in_addr sin_addr; // network byte order
    uint8_t sin_zero[8];
};

struct sockaddr {
    uint16_t sa_family;
    uint8_t sa_data[14];
};

uint16_t htons(uint16_t value);
uint16_t ntohs(uint16_t value);
uint32_t htonl(uint32_t value);
uint32_t ntohl(uint32_t value);
in_addr_t inet_addr(const char* address);  // returns network byte order
int inet_aton(const char* address, struct in_addr* out);

int socket(int domain, int type, int protocol);  // returns fd or -1
int connect(int fd, const struct sockaddr* addr, uint32_t addrlen);
long send(int fd, const void* buf, unsigned long len, int flags);
long recv(int fd, void* buf, unsigned long len, int flags);
int shutdown(int fd, int how);  // sends FIN; returns 0 or -1
int sock_close(int fd);         // close(3) in unistd also works

// Kernel console + socket readiness for poll().
#define POLLIN 0x0001
#define POLLOUT 0x0004
#define POLLERR 0x0008
#define POLLHUP 0x0010
#define POLLNVAL 0x0020

struct pollfd {
    int fd;
    short events;
    short revents;
};

int poll(struct pollfd* fds, unsigned long nfds, int timeout_ms);

#ifdef __cplusplus
}
#endif
