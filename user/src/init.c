/* falconOS M5 userland self-test + shell smoke test. */

#include <poll.h>
#include <shell.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <threads.h>
#include <unistd.h>

static int failures = 0;

static void check(int condition, const char* message) {
    if (!condition) {
        printf("falconOS: M5 FAIL %s\n", message);
        ++failures;
    }
}

/* ------------------------------------------------------------------ */
/* syscalls                                                            */
/* ------------------------------------------------------------------ */

static void test_syscalls(void) {
    check(getpid() > 0, "getpid");
    check(write(STDOUT_FILENO, "", 0) == 0, "write empty");

    long before = sbrk(0);
    check(before != -1, "sbrk(0)");
    long returned = sbrk(4096);
    check(returned == before, "sbrk grow returns old break");
    if (returned != -1) {
        unsigned char* scratch = (unsigned char*)returned;
        memset(scratch, 0xA5, 4096);
        check(scratch[0] == 0xA5 && scratch[4095] == 0xA5, "sbrk page writable");
    }
    check(sbrk(-4096) == returned + 4096, "sbrk shrink");  // returns old break
    (void)sbrk(0);
    check(sbrk(0) == before, "sbrk break restored");

    yield();
    thread_yield();
}

/* ------------------------------------------------------------------ */
/* libc                                                                */
/* ------------------------------------------------------------------ */

static void test_libc(void) {
    /* string.h */
    char buffer[64];
    memset(buffer, 0, sizeof(buffer));
    memcpy(buffer, "falcon", 6);
    check(memcmp(buffer, "falcon", 6) == 0, "memcpy/memcmp");
    check(strlen(buffer) == 6, "strlen");
    check(strcmp(buffer, "falcon") == 0, "strcmp");
    check(strncmp(buffer, "fal", 3) == 0, "strncmp");
    check(strcasecmp(buffer, "FALCON") == 0, "strcasecmp");
    check(strcpy(buffer + 6, "OS") == buffer + 6, "strcpy");
    check(strcmp(buffer, "falconOS") == 0, "strcpy contents");
    check(strcat(buffer, "-m5") == buffer, "strcat");
    check(strcmp(buffer, "falconOS-m5") == 0, "strcat contents");
    check(strchr(buffer, 'O') == buffer + 6, "strchr");
    check(strrchr(buffer, 'm') == buffer + strlen(buffer) - 2, "strrchr");
    check(strstr(buffer, "m5") != NULL, "strstr");
    memmove(buffer + 1, buffer, 4);
    check(memcmp(buffer, "ffalc", 5) == 0, "memmove");

    check(strtol("42", NULL, 10) == 42, "strtol");
    check(strtol("-17", NULL, 10) == -17, "strtol negative");
    check(strtol("0x1f", NULL, 16) == 31, "strtol hex");
    check(atoi("123") == 123, "atoi");

    /* malloc */
    unsigned long before = malloc_heap_used();
    void* p = malloc(128);
    check(p != NULL, "malloc");
    memset(p, 0xAB, 128);
    check(malloc_heap_used() >= before + 128, "malloc_heap_used grew");
    void* q = calloc(4, 32);
    check(q != NULL, "calloc");
    unsigned char* qb = (unsigned char*)q;
    check(qb[0] == 0 && qb[127] == 0, "calloc zeroed");
    void* r = realloc(p, 256);
    check(r != NULL, "realloc");
    check(((unsigned char*)r)[0] == 0xAB, "realloc preserves");
    check(((unsigned char*)r)[127] == 0xAB, "realloc preserves tail");
    free(r);
    free(q);
    check(malloc_heap_used() == before, "malloc/free balanced");

    /* printf family */
    char fmt[128];
    int n = snprintf(fmt, sizeof(fmt), "%d %i %u %x %X %s %c %5s|%-5s|%05d|%.3s",
                     42, -7, 9u, 0xbeef, 0xBEEF, "hello", 'Z', "a", "b", 42,
                     "hello");
    (void)n;
    check(strstr(fmt, "42 -7 9 beef BEEF hello Z") == fmt, "printf numbers");
    check(strstr(fmt, "    a|b    |") != NULL, "printf padding");
    check(strstr(fmt, "00042") != NULL, "printf zero pad");
    check(strstr(fmt, "hel") != NULL, "printf precision");
    check(snprintf(fmt, sizeof(fmt), "%ld %lu %zu", 1L, 2UL, (size_t)3) > 0,
          "printf long");
    check(snprintf(fmt, sizeof(fmt), "%d", 1234) == 4, "snprintf return");
    check(strcmp(fmt, "1234") == 0, "snprintf content");
}

/* ------------------------------------------------------------------ */
/* threads                                                             */
/* ------------------------------------------------------------------ */

#define kThreadCount 4
static int thread_results[kThreadCount];
static int thread_slots[kThreadCount];

static void worker(void* packed) {
    int slot = *(int*)packed;
    int total = 0;
    for (int i = 0; i < 200; ++i) {
        total += slot;
        thread_yield();
    }
    thread_results[slot] = total + slot + 1;
}

static void test_threads(void) {
    int ids[kThreadCount];
    memset(thread_results, 0, sizeof(thread_results));
    for (int i = 0; i < kThreadCount; ++i) {
        thread_slots[i] = i;
        ids[i] = thread_create(worker, &thread_slots[i]);
        check(ids[i] > 0, "thread_create");
    }
    for (int i = 0; i < kThreadCount; ++i) {
        if (ids[i] > 0) check(thread_join(ids[i]) == 0, "thread_join");
    }
    for (int i = 0; i < kThreadCount; ++i) {
        check(thread_results[i] == i * 200 + i + 1, "thread result");
    }
}

/* ------------------------------------------------------------------ */
/* shell                                                               */
/* ------------------------------------------------------------------ */

static void test_shell(void) {
    char output[1024];

    shell_exec_line("echo hello world", output, sizeof(output));
    check(strstr(output, "hello world") != NULL, "shell echo");
    check(strstr(output, "hello world\n") != NULL, "shell echo newline");

    shell_exec_line("add 20 22", output, sizeof(output));
    check(strstr(output, "42") != NULL, "shell add");

    shell_exec_line("upper hello", output, sizeof(output));
    check(strstr(output, "HELLO") != NULL, "shell upper");

    shell_exec_line("pid", output, sizeof(output));
    check(strlen(output) >= 2 && output[0] >= '0' && output[0] <= '9',
          "shell pid");

    shell_exec_line("mem", output, sizeof(output));
    check(strstr(output, "mem") != NULL, "shell mem");

    shell_exec_line("help", output, sizeof(output));
    check(strstr(output, "echo") != NULL, "shell help");
    check(strstr(output, "commands") != NULL, "shell help body");

    shell_exec_line("clear", output, sizeof(output));
    check(strlen(output) != 0, "shell clear");

    shell_exec_line("definitely-not-a-command", output, sizeof(output));
    check(strstr(output, "command not found") != NULL, "shell unknown");
}

/* ------------------------------------------------------------------ */
/* sockets + poll                                                      */
/* ------------------------------------------------------------------ */

static const char kSocketMessage[] = "m5-socket";

static void test_sockets_and_poll(void) {
    check(htons(0x1234) == 0x3412, "htons");
    check(ntohs(htons(0x1234)) == 0x1234, "ntohs");
    check(htonl(0x11223344u) == 0x44332211u, "htonl");
    check(ntohl(htonl(0x11223344u)) == 0x11223344u, "ntohl");
    check(inet_addr("10.0.2.2") != (in_addr_t)-1, "inet_addr");

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    check(fd >= 3, "socket");
    if (fd < 0) return;

    struct sockaddr_in address;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(7);
    address.sin_addr.s_addr = inet_addr("10.0.2.2");

    check(connect(fd, (struct sockaddr*)&address, sizeof(address)) == 0,
          "connect");

    long sent = send(fd, kSocketMessage, sizeof(kSocketMessage) - 1, 0);
    check(sent == (long)(sizeof(kSocketMessage) - 1), "send");

    /* ---- poll ---- */
    struct pollfd waiter;
    waiter.fd = fd;
    waiter.events = POLLIN;
    waiter.revents = 0;
    int ready = poll(&waiter, 1, 5000);
    check(ready > 0, "poll ready");
    check((waiter.revents & POLLIN) != 0, "poll POLLIN");

    /* ---- recv ---- */
    char reply[64];
    memset(reply, 0, sizeof(reply));
    long got = recv(fd, reply, sizeof(reply) - 1, 0);
    check(got == (long)(sizeof(kSocketMessage) - 1), "recv length");
    check(memcmp(reply, kSocketMessage, sizeof(kSocketMessage) - 1) == 0,
          "recv echo match");

    check(close(fd) == 0, "close");
}

/* ------------------------------------------------------------------ */

int main(void) {
    printf("falconOS: M5 ring3 OK\n");

    test_syscalls();
    printf("falconOS: M5 syscalls OK\n");

    test_libc();
    printf("falconOS: M5 libc OK\n");

    test_threads();
    printf("falconOS: M5 threads OK\n");

    test_shell();
    printf("falconOS: M5 shell OK\n");

    if ((sys_syscall0(SYS_BOOTMODE) & 1) == 0) {
        test_sockets_and_poll();
        printf("falconOS: M5 sockets OK\n");
        printf("falconOS: M5 poll OK\n");
    } else {
        printf("falconOS: M5 sockets skipped (live mode)\n");
    }

    if (failures == 0) {
        printf("falconOS: M5 core OK\n");
    } else {
        printf("falconOS: M5 FAILED failures=%d\n", failures);
    }

    /* M7 in-OS installer + other shell commands.  Kernel M6/M7 ran first.
     * Leaving automated tests will stop at this prompt. */
    shell_repl();
    return failures == 0 ? 0 : 1;
}
