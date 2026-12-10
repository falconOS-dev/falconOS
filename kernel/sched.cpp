#include "sched.h"
#include "heap.h"
#include "idt.h"
#include "io.h"
#include "lib.h"
#include "panic.h"
#include "timer.h"

namespace {
constexpr U64 kMaxThreads = 4;
constexpr U64 kThreadStackSize = 16 * 1024;
constexpr U64 kQuantumTicks = 2;

struct alignas(16) Thread {
    U64 rsp;
    void (*function)();
    const char* name;
    U64 id;
    bool finished;
    Thread* next;
};

Thread g_threads[kMaxThreads];
U64 g_thread_count = 0;
Thread* g_current = nullptr;

Thread* choose_next(Thread* previous) {
    Thread* next = previous->next;
    while (next != previous && next->finished) {
        next = next->next;
    }
    return next;
}
}  // namespace

extern "C" void resume_frame(U64 rsp) __attribute__((noreturn));
extern "C" void thread_entry();

void sched_init() {
    memset(g_threads, 0, sizeof(g_threads));
    g_thread_count = 1;
    g_threads[0].id = 0;
    g_threads[0].name = "main";
    g_threads[0].function = nullptr;
    g_threads[0].finished = false;
    g_threads[0].next = &g_threads[0];
    g_current = &g_threads[0];

    serial_write("falconOS: scheduler initialized (preemptive, 2 ticks)\n");
}

void thread_create(void (*function)(), const char* name) {
    if (g_thread_count >= kMaxThreads) {
        panic("scheduler: too many threads");
    }

    Thread& thread = g_threads[g_thread_count];
    memset(&thread, 0, sizeof(thread));
    thread.id = g_thread_count;
    thread.function = function;
    thread.name = name;
    thread.finished = false;

    auto* stack = static_cast<U8*>(kmalloc(kThreadStackSize));
    if (stack == nullptr) {
        panic("scheduler: thread stack allocation failed");
    }

    // In 64-bit mode iretq always pops RIP, CS, RFLAGS, RSP, SS.  The frame
    // is placed so that the restored RSP is 8 mod 16, matching the state a
    // normal call leaves at a function entry point.
    const U64 top = reinterpret_cast<U64>(stack) + kThreadStackSize;
    auto* frame = reinterpret_cast<InterruptFrame*>(
        top - sizeof(InterruptFrame) - 8);
    memset(frame, 0, sizeof(*frame));
    frame->rip = reinterpret_cast<U64>(&thread_entry);
    frame->cs = 0x08;
    frame->rflags = 0x202;  // IF set
    frame->rsp = top - 8;
    frame->ss = 0x10;
    thread.rsp = reinterpret_cast<U64>(frame);

    Thread* last = &g_threads[0];
    while (last->next != &g_threads[0]) {
        last = last->next;
    }
    last->next = &thread;
    thread.next = &g_threads[0];
    ++g_thread_count;

    serial_write("falconOS: thread created ");
    serial_write(name);
    serial_write("\n");
}

void schedule_from_frame(InterruptFrame* frame) {
    if (g_current == nullptr) {
        return;
    }

    Thread* previous = g_current;
    previous->rsp = reinterpret_cast<U64>(frame);

    Thread* next = choose_next(previous);
    if (next == previous) {
        return;
    }

    g_current = next;
    resume_frame(next->rsp);
}

bool sched_preempt_due() {
    return (timer_ticks() % kQuantumTicks) == 0;
}

void thread_yield() {
    interrupts_disable();
    __asm__ volatile("int $0x30" ::: "memory");
    interrupts_enable();
}

bool sched_all_finished() {
    for (U64 index = 1; index < g_thread_count; ++index) {
        if (!g_threads[index].finished) {
            return false;
        }
    }
    return true;
}

U64 sched_thread_count() {
    return g_thread_count - 1;
}

extern "C" void thread_entry() {
    interrupts_enable();

    Thread* thread = g_current;
    if (thread != nullptr && thread->function != nullptr) {
        thread->function();
    }
    if (thread != nullptr) {
        thread->finished = true;
    }

    for (;;) {
        thread_yield();
    }
}
