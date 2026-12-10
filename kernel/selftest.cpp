#include "selftest.h"
#include "heap.h"
#include "interrupts.h"
#include "io.h"
#include "lib.h"
#include "panic.h"
#include "pmm.h"
#include "sched.h"
#include "timer.h"

namespace {
void check_bytes(const U8* memory, U8 value, U64 count, const char* what) {
    for (U64 index = 0; index < count; ++index) {
        if (memory[index] != value) {
            panic(what);
        }
    }
}

volatile U64 g_worker_a = 0;
volatile U64 g_worker_b = 0;
volatile bool g_a_saw_b = false;
volatile bool g_b_saw_a = false;

// These workers deliberately never call thread_yield().  Each waits for the
// other; only timer preemption can make both flags true.
void worker_a() {
    g_worker_a = 1;
    const U64 deadline = timer_ticks() + 50;
    while (g_worker_b == 0 && timer_ticks() < deadline) {
        __asm__ volatile("pause" ::: "memory");
    }
    g_a_saw_b = (g_worker_b != 0);
}

void worker_b() {
    g_worker_b = 1;
    const U64 deadline = timer_ticks() + 50;
    while (g_worker_a == 0 && timer_ticks() < deadline) {
        __asm__ volatile("pause" ::: "memory");
    }
    g_b_saw_a = (g_worker_a != 0);
}
}  // namespace

void selftest_pmm() {
    const U64 before = pmm_free_page_count();
    const U64 first = pmm_alloc_page();
    const U64 second = pmm_alloc_page();
    if (first == 0 || second == 0 || first == second ||
        ((first | second) & 0xFFF) != 0) {
        panic("PMM: allocation failed");
    }

    memset(reinterpret_cast<void*>(first), 0xA5, 4096);
    check_bytes(reinterpret_cast<const U8*>(first), 0xA5, 4096,
                "PMM: page write failed");

    pmm_free_page(first);
    pmm_free_page(second);
    if (pmm_free_page_count() != before) {
        panic("PMM: page leak");
    }

    serial_write("falconOS: M3 pmm OK free_pages=");
    serial_write_dec(pmm_free_page_count());
    serial_write("\n");
}

void selftest_heap() {
    const U64 before = heap_used();
    void* small = kmalloc(64);
    void* medium = kmalloc(200);
    void* large = kmalloc(4096);
    if (small == nullptr || medium == nullptr || large == nullptr) {
        panic("heap: allocation failed");
    }

    memset(small, 0x11, 64);
    memset(medium, 0x22, 200);
    memset(large, 0x33, 4096);
    check_bytes(static_cast<const U8*>(small), 0x11, 64, "heap: small corrupt");
    check_bytes(static_cast<const U8*>(medium), 0x22, 200,
                "heap: medium corrupt");
    check_bytes(static_cast<const U8*>(large), 0x33, 4096,
                "heap: large corrupt");

    kfree(medium);
    void* reused = kmalloc(100);
    if (reused == nullptr) {
        panic("heap: reuse failed");
    }
    memset(reused, 0x44, 100);
    check_bytes(static_cast<const U8*>(reused), 0x44, 100,
                "heap: reuse corrupt");

    kfree(small);
    kfree(large);
    kfree(reused);

    if (heap_used() != before) {
        panic("heap: leak");
    }

    serial_write("falconOS: M3 heap OK total=");
    serial_write_dec(heap_total());
    serial_write(" used=");
    serial_write_dec(heap_used());
    serial_write("\n");
}

void selftest_interrupts() {
    __asm__ volatile("int $3" ::: "memory");
    if (breakpoint_count() != 1) {
        panic("interrupts: breakpoint not handled");
    }

    const U64 start = timer_ticks();
    timer_wait_ticks(20);
    if (timer_ticks() - start < 20) {
        panic("interrupts: timer did not tick");
    }

    serial_write("falconOS: M3 interrupts OK ticks=");
    serial_write_dec(timer_ticks());
    serial_write("\n");
}

void selftest_scheduler() {
    sched_init();
    thread_create(worker_a, "worker-a");
    thread_create(worker_b, "worker-b");

    while (!sched_all_finished()) {
        thread_yield();
    }

    if (g_worker_a == 0 || g_worker_b == 0) {
        panic("scheduler: worker did not run");
    }
    if (!g_a_saw_b || !g_b_saw_a) {
        panic("scheduler: timer preemption did not interleave workers");
    }

    serial_write("falconOS: M3 scheduler OK (preemptive) threads=");
    serial_write_dec(sched_thread_count());
    serial_write(" a=");
    serial_write_dec(g_worker_a);
    serial_write(" b=");
    serial_write_dec(g_worker_b);
    serial_write("\n");
}
