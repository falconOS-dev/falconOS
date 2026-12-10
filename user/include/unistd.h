#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

long write(int fd, const void* buf, unsigned long count);
long read(int fd, void* buf, unsigned long count);
int close(int fd);
long sbrk(long increment);  // returns previous break or -1
int getpid(void);
void yield(void);
void sleep_ticks(unsigned long ticks);  // best effort; no timer syscall yet

#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

#ifdef __cplusplus
}
#endif
