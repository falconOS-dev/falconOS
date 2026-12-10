/* falconOS own libc (freestanding, no host runtime). */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <threads.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* syscalls                                                            */
/* ------------------------------------------------------------------ */

long sys_syscall0(long number) {
    __asm__ volatile("int $0x80" : "+a"(number) :: "memory");
    return number;
}

long sys_syscall1(long number, long a0) {
    register long rdi __asm__("rdi") = a0;
    __asm__ volatile("int $0x80" : "+a"(number) : "r"(rdi) : "memory");
    return number;
}

long sys_syscall2(long number, long a0, long a1) {
    register long rdi __asm__("rdi") = a0;
    register long rsi __asm__("rsi") = a1;
    __asm__ volatile("int $0x80"
                 : "+a"(number)
                 : "r"(rdi), "r"(rsi)
                 : "memory");
    return number;
}

long sys_syscall3(long number, long a0, long a1, long a2) {
    register long rdi __asm__("rdi") = a0;
    register long rsi __asm__("rsi") = a1;
    register long rdx __asm__("rdx") = a2;
    __asm__ volatile("int $0x80"
                 : "+a"(number)
                 : "r"(rdi), "r"(rsi), "r"(rdx)
                 : "memory");
    return number;
}

long sys_syscall4(long number, long a0, long a1, long a2, long a3) {
    register long rdi __asm__("rdi") = a0;
    register long rsi __asm__("rsi") = a1;
    register long rdx __asm__("rdx") = a2;
    register long r10 __asm__("r10") = a3;
    __asm__ volatile("int $0x80"
                 : "+a"(number)
                 : "r"(rdi), "r"(rsi), "r"(rdx), "r"(r10)
                 : "memory");
    return number;
}

/* ------------------------------------------------------------------ */
/* string.h                                                            */
/* ------------------------------------------------------------------ */

void* memcpy(void* dest, const void* src, size_t n) {
    unsigned char* d = (unsigned char*)dest;
    const unsigned char* s = (const unsigned char*)src;
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dest;
}

void* memmove(void* dest, const void* src, size_t n) {
    unsigned char* d = (unsigned char*)dest;
    const unsigned char* s = (const unsigned char*)src;
    if (d == s || n == 0) return dest;
    if (d < s) {
        for (size_t i = 0; i < n; ++i) d[i] = s[i];
    } else {
        for (size_t i = n; i != 0; --i) d[i - 1] = s[i - 1];
    }
    return dest;
}

void* memset(void* dest, int value, size_t n) {
    unsigned char* d = (unsigned char*)dest;
    for (size_t i = 0; i < n; ++i) d[i] = (unsigned char)value;
    return dest;
}

int memcmp(const void* a, const void* b, size_t n) {
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    for (size_t i = 0; i < n; ++i) {
        if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    }
    return 0;
}

void* memchr(const void* s, int c, size_t n) {
    const unsigned char* p = (const unsigned char*)s;
    for (size_t i = 0; i < n; ++i)
        if (p[i] == (unsigned char)c) return (void*)(p + i);
    return NULL;
}

size_t strlen(const char* s) {
    size_t n = 0;
    while (s[n] != '\0') ++n;
    return n;
}

size_t strnlen(const char* s, size_t max) {
    size_t n = 0;
    while (n < max && s[n] != '\0') ++n;
    return n;
}

int strcmp(const char* a, const char* b) {
    while (*a != '\0' && *a == *b) { ++a; ++b; }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca != cb) return ca - cb;
        if (ca == '\0') return 0;
    }
    return 0;
}

static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

int strcasecmp(const char* a, const char* b) {
    while (*a != '\0' && lower(*a) == lower(*b)) { ++a; ++b; }
    return lower((unsigned char)*a) - lower((unsigned char)*b);
}

int strncasecmp(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        int ca = lower((unsigned char)a[i]);
        int cb = lower((unsigned char)b[i]);
        if (ca != cb) return ca - cb;
        if (ca == 0) return 0;
    }
    return 0;
}

int strcoll(const char* a, const char* b) { return strcmp(a, b); }

char* strcpy(char* dest, const char* src) {
    char* out = dest;
    while ((*out++ = *src++) != '\0') {
    }
    return dest;
}

char* strncpy(char* dest, const char* src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i] != '\0'; ++i) dest[i] = src[i];
    for (; i < n; ++i) dest[i] = '\0';
    return dest;
}

char* strcat(char* dest, const char* src) {
    char* p = dest + strlen(dest);
    while ((*p++ = *src++) != '\0') {
    }
    return dest;
}

char* strncat(char* dest, const char* src, size_t n) {
    char* p = dest + strlen(dest);
    for (size_t i = 0; i < n && src[i] != '\0'; ++i) *p++ = src[i];
    *p = '\0';
    return dest;
}

char* strchr(const char* s, int c) {
    for (; *s != '\0'; ++s)
        if (*s == (char)c) return (char*)s;
    return (c == '\0') ? (char*)s : NULL;
}

char* strrchr(const char* s, int c) {
    const char* last = NULL;
    for (; *s != '\0'; ++s)
        if (*s == (char)c) last = s;
    if (c == '\0') return (char*)s;
    return (char*)last;
}

char* strstr(const char* haystack, const char* needle) {
    if (*needle == '\0') return (char*)haystack;
    size_t needle_len = strlen(needle);
    for (; *haystack != '\0'; ++haystack) {
        if (strncmp(haystack, needle, needle_len) == 0)
            return (char*)haystack;
    }
    return NULL;
}

char* strdup(const char* s) {
    size_t n = strlen(s) + 1;
    char* copy = (char*)malloc(n);
    if (copy != NULL) memcpy(copy, s, n);
    return copy;
}

char* strndup(const char* s, size_t n) {
    size_t len = strnlen(s, n);
    char* copy = (char*)malloc(len + 1);
    if (copy != NULL) {
        memcpy(copy, s, len);
        copy[len] = '\0';
    }
    return copy;
}

static size_t span(const char* s, const char* set, int accept) {
    size_t n = 0;
    for (; *s != '\0'; ++s) {
        int in_set = strchr(set, *s) != NULL;
        if (in_set != accept) break;
        ++n;
    }
    return n;
}

size_t strspn(const char* s, const char* accept) { return span(s, accept, 1); }
size_t strcspn(const char* s, const char* reject) {
    return span(s, reject, 0);
}

char* strpbrk(const char* s, const char* accept) {
    for (; *s != '\0'; ++s)
        if (strchr(accept, *s) != NULL) return (char*)s;
    return NULL;
}

char* strtok(char* s, const char* delim) {
    static char* saved;
    return strtok_r(s, delim, &saved);
}

char* strtok_r(char* s, const char* delim, char** saveptr) {
    if (s == NULL) s = *saveptr;
    if (s == NULL) return NULL;
    s += strspn(s, delim);
    if (*s == '\0') { *saveptr = s; return NULL; }
    char* token = s;
    s += strcspn(s, delim);
    if (*s != '\0') { *s = '\0'; ++s; }
    *saveptr = s;
    return token;
}

/* ------------------------------------------------------------------ */
/* malloc: K&R free list + exact requested-size accounting             */
/* ------------------------------------------------------------------ */

typedef long Align;

union header {
    struct {
        union header* ptr;
        unsigned long size;       /* block size in units of header */
        unsigned long requested;  /* requested payload size */
    } s;
    Align x;
};

typedef union header Header;

static Header base;
static Header* freep = NULL;
static unsigned long heap_used = 0;

#define NALLOC 1024

static void free_internal(void* ptr);

void* malloc(size_t nbytes) {
    if (nbytes == 0) nbytes = 1;

    const unsigned long nunits =
        (unsigned long)((nbytes + sizeof(Header) - 1) / sizeof(Header)) + 1;
    Header* previous = freep;
    Header* scan;
    if (previous == NULL) {
        base.s.ptr = freep = previous = &base;
        base.s.size = 0;
        base.s.requested = 0;
    }

    for (scan = previous->s.ptr;; previous = scan, scan = scan->s.ptr) {
        if (scan->s.size >= nunits) {
            if (scan->s.size == nunits) {
                previous->s.ptr = scan->s.ptr;
            } else {
                scan->s.size -= nunits;
                scan += scan->s.size;
                scan->s.size = nunits;
            }
            scan->s.requested = (unsigned long)nbytes;
            freep = previous;
            heap_used += (unsigned long)nbytes;
            return (void*)(scan + 1);
        }
        if (scan == freep) {
            /* more core */
            unsigned long want = nunits;
            if (want < NALLOC) want = NALLOC;
            long bytes = (long)(want * sizeof(Header));
            char* chunk = (char*)sbrk(bytes);
            if (chunk == (char*)-1 || chunk == NULL) return NULL;
            Header* up = (Header*)chunk;
            up->s.size = want;
            up->s.requested = 0;
            free_internal((void*)(up + 1));
            scan = freep;
            previous = scan;  /* restart scan; free_internal resets freep */
        }
    }
}

static void free_internal(void* ptr) { free(ptr); }

void free(void* ptr) {
    if (ptr == NULL) return;
    Header* block = (Header*)ptr - 1;

    if (block->s.requested <= heap_used) heap_used -= block->s.requested;
    else heap_used = 0;
    block->s.requested = 0;

    Header* scan = freep;
    if (scan == NULL) scan = freep = &base, base.s.ptr = &base, base.s.size = 0;

    /* find insertion point in address order */
    while (!(block > scan && block < scan->s.ptr)) {
        if (scan >= scan->s.ptr && (block > scan || block < scan->s.ptr))
            break;
        scan = scan->s.ptr;
    }

    if (block + block->s.size == scan->s.ptr) {
        block->s.size += scan->s.ptr->s.size;
        block->s.ptr = scan->s.ptr->s.ptr;
    } else {
        block->s.ptr = scan->s.ptr;
    }
    if (scan + scan->s.size == block) {
        scan->s.size += block->s.size;
        scan->s.ptr = block->s.ptr;
    } else {
        scan->s.ptr = block;
    }
    freep = scan;
}

void* calloc(size_t count, size_t size) {
    if (count != 0 && size > (size_t)-1 / count) return NULL;
    size_t total = count * size;
    void* p = malloc(total);
    if (p != NULL) memset(p, 0, total);
    return p;
}

void* realloc(void* ptr, size_t size) {
    if (ptr == NULL) return malloc(size);
    if (size == 0) { free(ptr); return NULL; }

    Header* block = (Header*)ptr - 1;
    unsigned long old_requested = block->s.requested;
    if (size <= old_requested) return ptr;  /* shrink in place */

    void* replacement = malloc(size);
    if (replacement == NULL) return NULL;
    memcpy(replacement, ptr, old_requested);
    free(ptr);
    return replacement;
}

unsigned long malloc_heap_used(void) { return heap_used; }
unsigned long malloc_heap_free_list(void) {
    unsigned long blocks = 0;
    if (freep == NULL) return 0;
    Header* scan = freep->s.ptr;
    for (unsigned long guard = 0; scan != freep && guard < 100000; ++guard) {
        ++blocks;
        scan = scan->s.ptr;
    }
    return blocks;
}

/* ------------------------------------------------------------------ */
/* stdlib: number conversion + misc                                    */
/* ------------------------------------------------------------------ */

int atoi(const char* s) { return (int)strtol(s, NULL, 10); }
long atol(const char* s) { return strtol(s, NULL, 10); }

int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }

static int digit_value(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return -1;
}

long strtol(const char* s, char** endptr, int base) {
    const char* p = s;
    while (*p == ' ' || *p == '\t' || *p == '\n') ++p;
    int negative = 0;
    if (*p == '+' || *p == '-') { negative = *p == '-'; ++p; }

    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
        { p += 2; base = 16; }
    if (base == 0) base = (p[0] == '0') ? 8 : 10;
    if (base < 2 || base > 36) { if (endptr) *endptr = (char*)s; return 0; }

    long value = 0;
    int any = 0;
    for (;;) {
        int digit = digit_value((unsigned char)*p);
        if (digit < 0 || digit >= base) break;
        value = value * base + digit;
        ++p; any = 1;
    }
    if (endptr) *endptr = (char*)(any ? p : s);
    return negative ? -value : value;
}

unsigned long strtoul(const char* s, char** endptr, int base) {
    return (unsigned long)strtol(s, endptr, base);
}

static void reverse(char* s, int length) {
    for (int i = 0, j = length - 1; i < j; ++i, --j) {
        char tmp = s[i]; s[i] = s[j]; s[j] = tmp;
    }
}

void itoa_u(unsigned long value, char* out, int base, int uppercase) {
    const char* digits = uppercase ? "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                   : "0123456789abcdefghijklmnopqrstuvwxyz";
    int i = 0;
    if (value == 0) { out[i++] = '0'; }
    while (value != 0) { out[i++] = digits[value % (unsigned)base]; value /= (unsigned)base; }
    out[i] = '\0';
    reverse(out, i);
}

char* itoa(int value, char* out, int base) {
    if (base == 10 && value < 0) {
        out[0] = '-';
        itoa_u((unsigned long)(-(value + 1)) + 1, out + 1, base, 0);
    } else {
        itoa_u((unsigned long)value, out, base, 0);
    }
    return out;
}

char* ltoa(long value, char* out, int base) {
    if (base == 10 && value < 0) {
        out[0] = '-';
        itoa_u((unsigned long)(-(value + 1)) + 1, out + 1, base, 0);
    } else {
        itoa_u((unsigned long)value, out, base, 0);
    }
    return out;
}

void exit(int status) { sys_syscall1(SYS_EXIT, status); __builtin_unreachable(); }
void abort(void) { sys_syscall1(SYS_EXIT, 1); __builtin_unreachable(); }

static unsigned long rng_state = 1;
int rand(void) {
    rng_state = rng_state * 1103515245UL + 12345UL;
    return (int)((rng_state / 65536UL) % (RAND_MAX + 1UL));
}
void srand(unsigned int seed) { rng_state = seed ? seed : 1; }

/* ------------------------------------------------------------------ */
/* unistd                                                              */
/* ------------------------------------------------------------------ */

long write(int fd, const void* buf, unsigned long count) {
    return sys_syscall3(SYS_WRITE, fd, (long)(uintptr_t)buf, (long)count);
}

long read(int fd, void* buf, unsigned long count) {
    return sys_syscall3(SYS_READ, fd, (long)(uintptr_t)buf, (long)count);
}

int close(int fd) { return (int)sys_syscall1(SYS_CLOSE, fd); }
int sock_close(int fd) { return close(fd); }

long sbrk(long increment) { return sys_syscall1(SYS_SBRK, increment); }

int getpid(void) { return (int)sys_syscall0(SYS_GETPID); }
int thread_id(void) { return (int)sys_syscall0(SYS_GETPID); }
void yield(void) { (void)sys_syscall0(SYS_YIELD); }

void sleep_ticks(unsigned long ticks) {
    for (unsigned long i = 0; i < ticks; ++i) yield();
}

/* ------------------------------------------------------------------ */
/* stdio                                                               */
/* ------------------------------------------------------------------ */

int putchar(int c) {
    char ch = (char)c;
    write(STDOUT_FILENO, &ch, 1);
    return c;
}

int puts(const char* s) {
    write(STDOUT_FILENO, s, strlen(s));
    write(STDOUT_FILENO, "\n", 1);
    return 0;
}

int puts_err(const char* s) { return puts(s); }

int fputs(const char* s, void* stream) {
    (void)stream;
    write(STDOUT_FILENO, s, strlen(s));
    return 0;
}

int fprintf(void* stream, const char* format, ...) {
    (void)stream;
    va_list args;
    va_start(args, format);
    int result = vprintf(format, args);
    va_end(args);
    return result;
}

/* ---- formatted output --------------------------------------------- */

struct output {
    char* buffer;
    size_t size;   /* total capacity (including NUL); 0 = printf mode */
    size_t pos;    /* bytes emitted (would-be) */
    int to_stdout; /* printf mode: stream to stdout instead of buffer */
    char scratch[512]; /* printf mode accumulator */
    size_t scratch_len;
};

static void out_flush(struct output* out) {
    if (out->to_stdout && out->scratch_len != 0) {
        write(STDOUT_FILENO, out->scratch, out->scratch_len);
        out->scratch_len = 0;
    }
}

static void out_char(struct output* out, char c) {
    if (out->to_stdout) {
        if (out->scratch_len + 1 >= sizeof(out->scratch)) out_flush(out);
        out->scratch[out->scratch_len++] = c;
    } else if (out->size != 0 && out->pos + 1 < out->size) {
        out->buffer[out->pos] = c;
    }
    ++out->pos;
}

static void out_string(struct output* out, const char* s, size_t len) {
    for (size_t i = 0; i < len; ++i) out_char(out, s[i]);
}

static void out_pad(struct output* out, char pad, int count) {
    while (count-- > 0) out_char(out, pad);
}

/* prints an unsigned number with width/precision/flags */
static void out_uint(struct output* out, unsigned long value, int base,
                     int uppercase, int width, int precision, int left,
                     int zero_pad, int precision_given, char sign,
                     int prefix) {
    char digits[32];
    int digit_count = 0;
    const char* table = uppercase ? "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                  : "0123456789abcdefghijklmnopqrstuvwxyz";
    unsigned long temp = value;
    if (temp == 0) {
        digits[digit_count++] = '0';
    }
    while (temp != 0) {
        digits[digit_count++] = table[temp % (unsigned)base];
        temp /= (unsigned)base;
    }

    int precision_zeros = 0;
    if (precision_given && precision > digit_count)
        precision_zeros = precision - digit_count;
    const int prefix_len = prefix ? 2 : 0;
    const int sign_len = sign ? 1 : 0;
    const int content = digit_count + precision_zeros + prefix_len + sign_len;
    const int pad_len = width > content ? width - content : 0;

    const int zero_pad_active = zero_pad && !precision_given && !left;
    const char pad_char = zero_pad_active ? '0' : ' ';

    if (!left && pad_char == ' ') out_pad(out, ' ', pad_len);
    if (sign) out_char(out, sign);
    if (prefix) { out_char(out, '0'); out_char(out, uppercase ? 'X' : 'x'); }
    if (!left && pad_char == '0') out_pad(out, '0', pad_len);
    if (precision_zeros > 0) out_pad(out, '0', precision_zeros);
    for (int i = digit_count - 1; i >= 0; --i) out_char(out, digits[i]);
    if (left) out_pad(out, ' ', pad_len);
}

int vsnprintf(char* out_buffer, size_t size, const char* format, va_list args) {
    struct output out;
    memset(&out, 0, sizeof(out));
    out.buffer = out_buffer;
    out.size = size;
    out.pos = 0;
    out.to_stdout = 0;

    const char* p = format;
    while (*p != '\0') {
        if (*p != '%') { out_char(&out, *p++); continue; }
        ++p;

        int left = 0, zero_pad = 0, plus = 0, space_flag = 0, alt = 0;
        for (;;) {
            if (*p == '-') left = 1;
            else if (*p == '0') zero_pad = 1;
            else if (*p == '+') plus = 1;
            else if (*p == ' ') space_flag = 1;
            else if (*p == '#') alt = 1;
            else break;
            ++p;
        }
        (void)alt;

        int width = 0;
        if (*p == '*') { width = va_arg(args, int); ++p; if (width < 0) { left = 1; width = -width; } }
        else { while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); ++p; } }

        int precision = 0;
        int precision_given = 0;
        if (*p == '.') {
            precision_given = 1;
            ++p;
            if (*p == '*') { precision = va_arg(args, int); ++p; }
            else { while (*p >= '0' && *p <= '9') { precision = precision * 10 + (*p - '0'); ++p; } }
            if (precision < 0) precision_given = 0;
        }

        int longs = 0;  /* 1 = long, 2 = long long; -1 = short; -2 = hh */
        if (*p == 'l') { longs = 1; ++p; if (*p == 'l') { longs = 2; ++p; } }
        else if (*p == 'h') { longs = -1; ++p; if (*p == 'h') { longs = -2; ++p; } }
        else if (*p == 'z' || *p == 'j' || *p == 't') { longs = 1; ++p; }
        else if (*p == 'L') { ++p; }

        const int conversion = *p != '\0' ? *p++ : 0;
        switch (conversion) {
            case 'd':
            case 'i': {
                long long value;
                if (longs == 2) value = va_arg(args, long long);
                else if (longs == 1) value = va_arg(args, long);
                else value = va_arg(args, int);
                if (value < 0) {
                    out_uint(&out, (unsigned long long)(-(value + 1)) + 1,
                             10, 0, width, precision, left, zero_pad,
                             precision_given, '-', 0);
                } else {
                    char sign = plus ? '+' : (space_flag ? ' ' : 0);
                    out_uint(&out, (unsigned long long)value, 10, 0, width,
                             precision, left, zero_pad, precision_given, sign,
                             0);
                }
                break;
            }
            case 'u': {
                unsigned long long value;
                if (longs == 2) value = va_arg(args, unsigned long long);
                else if (longs == 1) value = va_arg(args, unsigned long);
                else value = va_arg(args, unsigned int);
                out_uint(&out, value, 10, 0, width, precision, left,
                         zero_pad, precision_given, 0, 0);
                break;
            }
            case 'x':
            case 'X': {
                unsigned long long value;
                if (longs == 2) value = va_arg(args, unsigned long long);
                else if (longs == 1) value = va_arg(args, unsigned long);
                else value = va_arg(args, unsigned int);
                out_uint(&out, value, 16, conversion == 'X', width, precision,
                         left, zero_pad, precision_given, 0, alt ? 1 : 0);
                break;
            }
            case 'o': {
                unsigned long long value;
                if (longs == 2) value = va_arg(args, unsigned long long);
                else if (longs == 1) value = va_arg(args, unsigned long);
                else value = va_arg(args, unsigned int);
                out_uint(&out, value, 8, 0, width, precision, left, zero_pad,
                         precision_given, 0, 0);
                break;
            }
            case 'c': {
                char c = (char)va_arg(args, int);
                int pad_len = width > 1 ? width - 1 : 0;
                if (!left) out_pad(&out, ' ', pad_len);
                out_char(&out, c);
                if (left) out_pad(&out, ' ', pad_len);
                break;
            }
            case 's': {
                const char* s = va_arg(args, const char*);
                if (s == NULL) s = "(null)";
                size_t len = strlen(s);
                if (precision_given && (size_t)precision < len)
                    len = (size_t)precision;
                int pad_len = width > (int)len ? width - (int)len : 0;
                if (!left) out_pad(&out, ' ', pad_len);
                out_string(&out, s, len);
                if (left) out_pad(&out, ' ', pad_len);
                break;
            }
            case 'p': {
                void* ptr = va_arg(args, void*);
                out_string(&out, "0x", 2);
                out_uint(&out, (uintptr_t)ptr, 16, 0, width, precision,
                         left, zero_pad, precision_given, 0, 0);
                /* note: out_uint would add no prefix; printed above */
                break;
            }
            case '%': out_char(&out, '%'); break;
            case '\0': out_char(&out, '%'); goto done;
            default:
                out_char(&out, '%');
                out_char(&out, (char)conversion);
                break;
        }
    }

done:
    if (size != 0 && out_buffer != NULL) {
        size_t terminate = out.pos < size - 1 ? out.pos : size - 1;
        out_buffer[terminate] = '\0';
    }
    return (int)out.pos;
}

int snprintf(char* out, size_t size, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int result = vsnprintf(out, size, format, args);
    va_end(args);
    return result;
}

int sprintf(char* out, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int result = vsnprintf(out, (size_t)-1, format, args);
    va_end(args);
    return result;
}

int vprintf(const char* format, va_list args) {
    /* formatted printing without a large user buffer */
    struct output out;
    memset(&out, 0, sizeof(out));
    out.to_stdout = 1;

    /* Reuse vsnprintf into a heap buffer; sizes are small in M5. */
    /* Simplest correct path: two-pass sizing, then emit. */
    va_list args_copy;
    va_copy(args_copy, args);
    int needed = vsnprintf(NULL, 0, format, args_copy);
    va_end(args_copy);
    if (needed < 0) return needed;
    size_t capacity = (size_t)needed + 1;
    char* temporary = (char*)malloc(capacity);
    if (temporary == NULL) {
        /* tiny fallback */
        return vsnprintf(NULL, 0, format, args);
    }
    int result = vsnprintf(temporary, capacity, format, args);
    size_t len = result > 0 ? (size_t)result : 0;
    write(STDOUT_FILENO, temporary, len);
    free(temporary);
    (void)out_flush;
    return result;
}

int printf(const char* format, ...) {
    va_list args;
    va_start(args, format);
    int result = vprintf(format, args);
    va_end(args);
    return result;
}

/* ---- console input ------------------------------------------------- */

int getchar(void) {
    for (;;) {
        unsigned char c = 0;
        long n = read(STDIN_FILENO, &c, 1);
        if (n == 1) return (int)c;
        yield();
    }
}

char* fgets(char* s, int size, void* stream) {
    (void)stream;
    if (s == NULL || size <= 0) return NULL;
    int count = read_line(s, (size_t)(size - 1));
    s[count] = '\0';
    return s;
}

int read_line(char* s, size_t size) {
    if (s == NULL || size == 0) return 0;
    size_t count = 0;
    while (count + 1 < size) {
        int c = getchar();
        if (c == '\r' || c == '\n') { putchar('\n'); break; }
        if (c == 127 || c == '\b') {
            if (count != 0) { --count; fputs("\b \b", NULL); }
            continue;
        }
        s[count++] = (char)c;
        putchar(c);
    }
    return (int)count;
}

/* ------------------------------------------------------------------ */
/* threads                                                             */
/* ------------------------------------------------------------------ */

struct thread_wrapper {
    thread_fn fn;
    void* arg;
};

static void thread_shim(void* packed) {
    struct thread_wrapper* wrapper = (struct thread_wrapper*)packed;
    thread_fn fn = wrapper->fn;
    void* arg = wrapper->arg;
    free(wrapper);
    fn(arg);
    sys_syscall1(SYS_THREAD_EXIT, 0);
    __builtin_unreachable();
}

int thread_create(thread_fn fn, void* arg) {
    if (fn == NULL) return -1;
    struct thread_wrapper* wrapper =
        (struct thread_wrapper*)malloc(sizeof(*wrapper));
    if (wrapper == NULL) return -1;
    wrapper->fn = fn;
    wrapper->arg = arg;
    long id = sys_syscall2(SYS_THREAD_CREATE, (long)(uintptr_t)&thread_shim,
                           (long)(uintptr_t)wrapper);
    if (id == -1 || id == 0) { free(wrapper); return -1; }
    return (int)id;
}

int thread_join(int id) {
    if (id <= 0) return -1;
    return (int)sys_syscall1(SYS_THREAD_JOIN, id) == -1 ? -1 : 0;
}

void thread_exit(int code) {
    sys_syscall1(SYS_THREAD_EXIT, code);
    __builtin_unreachable();
}

void thread_yield(void) { yield(); }
