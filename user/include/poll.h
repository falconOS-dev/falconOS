#pragma once

#include <sys/socket.h>

#ifdef __cplusplus
extern "C" {
#endif

int poll(struct pollfd* fds, unsigned long nfds, int timeout_ms);

#ifdef __cplusplus
}
#endif
