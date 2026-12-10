#pragma once

// falconOS user threads.  Threads share one address space; each thread has
// its own kernel stack and a private 64 KiB user stack.  No cancellation,
// no TLS, no scheduling hints.  The kernel scheduler is preemptive
// round-robin on the BSP.

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*thread_fn)(void* arg);

int thread_create(thread_fn fn, void* arg);  // returns thread id or -1
int thread_join(int id);                     // waits; returns 0 or -1
void thread_exit(int code);                  // never returns
int thread_id(void);                         // current thread id
void thread_yield(void);                     // scheduler hint

#ifdef __cplusplus
}
#endif
