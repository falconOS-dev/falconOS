#include "sched.h"
#include "gdt.h"
#include "heap.h"
#include "idt.h"
#include "io.h"
#include "lib.h"
#include "paging.h"
#include "panic.h"
#include "timer.h"

namespace {
constexpr U64 kMaxThreads = 32;
constexpr U64 kThreadStackSize = 32 * 1024;
constexpr U64 kQuantumTicks = 2;

constexpr U64 kKernelCode = 0x08;
constexpr U64 kKernelData = 0x10;
constexpr U64 kUserCode = 0x18 | 3;  // user code selector, RPL=3 (0x1B)
constexpr U64 kUserData = 0x20 | 3;  // user data selector, RPL=3 (0x23)

struct alignas(16) Thread {
    U64 rsp;
    void (*function)();
    const char* name;
    U64 id;
    bool finished;
    bool is_user;
    Thread* next;
    U64 cr3;
    U64 kernel_stack;
    U64 kernel_stack_top;
    U64 user_stack_base;
    U64 user_stack_top;
    void* space;  // shared user address space (process), if any
    U64 exit_code;
};

Thread g_threads[kMaxThreads];
U64 g_thread_count = 0;
Thread* g_current = nullptr;
U64 g_kernel_cr3 = 0;

Thread* choose_next(Thread* previous) {
    Thread* scan = previous->next != nullptr ? previous->next : &g_threads[0];
    for (U32 attempts = 0; attempts < kMaxThreads; ++attempts) {
        if (scan == nullptr) {
            scan = &g_threads[0];
        }
        if (!scan->finished) {
            return scan;
        }
        scan = scan->next != nullptr ? scan->next : &g_threads[0];
    }
    if (scan != nullptr && !scan->finished) {
        return scan;
    }
    return &g_threads[0];
}

void link_thread(Thread& thread) {
    Thread* last = &g_threads[0];
    while (last->next != &g_threads[0] && last->next != nullptr) {
        last = last->next;
    }
    last->next = &thread;
    thread.next = &g_threads[0];
}
}  // namespace

extern "C" void resume_frame(U64 rsp) __attribute__((noreturn));
extern "C" void thread_entry();
extern "C" void write_cr3(U64 value);
extern "C" U64 read_cr3();

void sched_init() {
    memset(g_threads, 0, sizeof(g_threads));
    g_thread_count = 1;
    g_threads[0].id = 0;
    g_threads[0].name = "main";
    g_threads[0].function = nullptr;
    g_threads[0].finished = false;
    g_threads[0].is_user = false;
    g_threads[0].next = &g_threads[0];
    g_threads[0].cr3 = paging_kernel_cr3();
    g_current = &g_threads[0];
    g_kernel_cr3 = paging_kernel_cr3();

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
    // Do not expose the slot until the frame and links are complete; a timer
    // tick must never switch to a half-built thread.
    thread.finished = true;
    thread.next = &g_threads[0];
    thread.is_user = false;
    thread.cr3 = g_kernel_cr3 != 0 ? g_kernel_cr3 : paging_kernel_cr3();

    auto* stack = static_cast<U8*>(kmalloc(kThreadStackSize));
    if (stack == nullptr) {
        panic("scheduler: thread stack allocation failed");
    }
    memset(stack, 0, kThreadStackSize);
    thread.kernel_stack = reinterpret_cast<U64>(stack);
    thread.kernel_stack_top = thread.kernel_stack + kThreadStackSize;

    // Fabricate an interrupt frame; iretq pops RIP,CS,RFLAGS,RSP,SS.
    const U64 top = thread.kernel_stack_top;
    auto* frame = reinterpret_cast<InterruptFrame*>(
        top - sizeof(InterruptFrame) - 8);
    memset(frame, 0, sizeof(*frame));
    frame->rip = reinterpret_cast<U64>(&thread_entry);
    frame->cs = kKernelCode;
    frame->rflags = 0x202;  // IF set
    frame->rsp = top - 8;
    frame->ss = kKernelData;
    thread.rsp = reinterpret_cast<U64>(frame);

    interrupts_disable();
    link_thread(thread);
    ++g_thread_count;
    thread.finished = false;  // fully built: now safe to schedule
    interrupts_enable();

    serial_write("falconOS: thread created ");
    serial_write(name);
    serial_write("\n");
}

U64 sched_create_user(U64 rip, U64 arg, U64 user_stack_top,
                      U64 user_stack_base, U64 user_stack_size, U64 cr3,
                      void* space, const char* name) {
    if (g_thread_count >= kMaxThreads) {
        return 0;
    }

    const U64 id = g_thread_count;
    Thread& thread = g_threads[id];
    memset(&thread, 0, sizeof(thread));
    thread.id = id;
    thread.function = nullptr;
    thread.name = name;
    thread.finished = true;  // unrunnable until fully built
    thread.next = &g_threads[0];
    thread.is_user = true;
    thread.cr3 = cr3;
    thread.user_stack_base = user_stack_base;
    thread.user_stack_top = user_stack_top;
    thread.space = space;
    thread.exit_code = 0;
    (void)user_stack_size;

    auto* stack = static_cast<U8*>(kmalloc(kThreadStackSize));
    if (stack == nullptr) {
        return 0;
    }
    memset(stack, 0, kThreadStackSize);
    thread.kernel_stack = reinterpret_cast<U64>(stack);
    thread.kernel_stack_top = thread.kernel_stack + kThreadStackSize;

    const U64 top = thread.kernel_stack_top;
    auto* frame = reinterpret_cast<InterruptFrame*>(
        top - sizeof(InterruptFrame) - 8);
    memset(frame, 0, sizeof(*frame));
    frame->rip = rip;
    frame->cs = kUserCode;
    frame->rflags = 0x202;  // IF set
    frame->rsp = user_stack_top;
    frame->ss = kUserData;
    frame->rdi = arg;  // first argument in the falconOS ABI
    thread.rsp = reinterpret_cast<U64>(frame);

    interrupts_disable();
    link_thread(thread);
    ++g_thread_count;
    thread.finished = false;  // fully built: now safe to schedule
    interrupts_enable();
    return id;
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

    if (next->kernel_stack_top != 0) {
        tss_set_kernel_stack(next->kernel_stack_top);
    }

    const U64 current_cr3 = read_cr3();
    const U64 target_cr3 =
        next->cr3 != 0 ? next->cr3 : paging_kernel_cr3();
    if (target_cr3 != current_cr3) {
        write_cr3(target_cr3);
    }

    resume_frame(next->rsp);
}

void sched_exit_current(InterruptFrame* frame, U64 code) {
    Thread* current = g_current;
    if (current != nullptr) {
        current->finished = true;
        current->exit_code = code;
    }
    schedule_from_frame(frame);
    for (;;) {  // no other runnable thread left; idle kernel thread takes over
        thread_yield();
    }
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

U64 sched_current_id() {
    return g_current != nullptr ? g_current->id : 0;
}

U64 sched_next_id() {
    return g_thread_count;
}

U64 sched_current_cr3() {
    return read_cr3();
}

void* sched_current_space() {
    return g_current != nullptr ? g_current->space : nullptr;
}

bool sched_thread_exists(U64 id) {
    return id < g_thread_count;
}

bool sched_thread_finished(U64 id) {
    return id >= g_thread_count || g_threads[id].finished;
}

bool sched_thread_join(U64 id) {
    if (id == 0 || id >= g_thread_count) {
        return false;
    }
    if (g_current != nullptr && g_current->id == id) {
        return false;  // joining ourselves would deadlock
    }
    while (!g_threads[id].finished) {
        thread_yield();
    }
    return true;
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
