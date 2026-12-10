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
