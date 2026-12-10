#pragma once

#include "bootinfo.h"

struct InterruptFrame;

void sched_init();
void thread_create(void (*function)(), const char* name);
void thread_yield();
void schedule_from_frame(InterruptFrame* frame);
bool sched_preempt_due();
bool sched_all_finished();
U64 sched_thread_count();

// M5 userland threads.  `rip` is a user-mode entry point; `arg` is passed in
// RDI; `user_stack_top`/`user_stack_base` delimit an already mapped user
// stack; `cr3` selects the shared address space.  `space` is an opaque
// per-process pointer.  Returns a thread id, or 0 on failure.
U64 sched_create_user(U64 rip, U64 arg, U64 user_stack_top,
                      U64 user_stack_base, U64 user_stack_size, U64 cr3,
                      void* space, const char* name);

void sched_exit_current(InterruptFrame* frame, U64 code);
U64 sched_current_id();
U64 sched_current_cr3();
U64 sched_next_id();
void* sched_current_space();
bool sched_thread_exists(U64 id);
bool sched_thread_finished(U64 id);
bool sched_thread_join(U64 id);
