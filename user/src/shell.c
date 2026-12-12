/* falconOS text shell.  Built-in commands; output can be captured. */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <threads.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* output capture                                                      */
/* ------------------------------------------------------------------ */

static char* capture;
static size_t capture_size;
static size_t capture_used;

static void emit(const char* text, size_t length) {
    if (capture != NULL) {
        for (size_t i = 0; i < length; ++i) {
            if (capture_used + 1 < capture_size) {
                capture[capture_used++] = text[i];
            }
        }
        if (capture_size != 0) capture[capture_used] = '\0';
    } else {
        write(STDOUT_FILENO, text, length);
    }
}

static void emit_str(const char* s) { emit(s, strlen(s)); }
static void emit_char(char c) { emit(&c, 1); }
static void emit_line(const char* s) { emit_str(s); emit_char('\n'); }

static void emit_number(long value) {
    char buffer[32];
    itoa((int)value, buffer, 10);
    emit_str(buffer);
}

/* ------------------------------------------------------------------ */
/* commands                                                            */
/* ------------------------------------------------------------------ */

/* match `name` only as a full first word; args points past leading spaces */
static int match_command(char* p, const char* name, char** args_out) {
    const size_t n = strlen(name);
    if (strncmp(p, name, n) != 0) return 0;
    if (p[n] != '\0' && p[n] != ' ' && p[n] != '\t') return 0;
    if (args_out != NULL) {
        char* args = p + n;
        while (*args == ' ' || *args == '\t') ++args;
        *args_out = args;
    }
    return 1;
}

static const char kHelp[] =
    "falconOS shell\n"
    "commands:\n"
    "  help            show this help\n"
    "  echo <args...>  print arguments\n"
    "  pid             print current thread id\n"
    "  mem             print userland heap usage in bytes\n"
    "  add <a> <b>     print a + b\n"
    "  upper <text>    print text in uppercase\n"
    "  install         list disks; install <n> [ERASE FALCONOS]\n"
    "  fsmount <n>     mount FalconFS partition on disk n\n"
    "  fswrite <p> <t> write text file p\n"
    "  fscat <p>       print file p\n"
    "  fsmkdir <p>     create directory p\n"
    "  fsls <p>        list immediate children\n"
    "  lspci           list PCI devices\n"
    "  wifi [bb:dd.f]  inspect the RTL8852BE Wi-Fi card (read-only)\n"
    "  wifi on|off     power the Wi-Fi chip on or off\n"
    "  wifi dma        set up the Wi-Fi chip's DMA and memory (after wifi on)\n"
    "  wifi rings      create the Wi-Fi chip's DMA rings (after wifi dma)\n"
    "  wifi fw         check the Wi-Fi firmware file (read-only)\n"
    "  clear           clear the screen\n"
    "  exit            leave the shell\n";

int shell_exec_line(const char* line, char* output, size_t output_size);

static void cmd_echo(char* args) {
    /* print tokens separated by single spaces */
    int first = 1;
    char* save = NULL;
    char* token = strtok_r(args, " \t\r\n", &save);
    while (token != NULL) {
        if (!first) emit_char(' ');
        emit_str(token);
        first = 0;
        token = strtok_r(NULL, " \t\r\n", &save);
    }
    emit_char('\n');
}

static void cmd_add(char* args) {
    char* save = NULL;
    char* first = strtok_r(args, " \t\r\n", &save);
    char* second = strtok_r(NULL, " \t\r\n", &save);
    if (first == NULL || second == NULL) {
        emit_line("usage: add <a> <b>");
        return;
    }
    long a = strtol(first, NULL, 10);
    long b = strtol(second, NULL, 10);
    emit_number(a + b);
    emit_char('\n');
}

static void cmd_upper(char* args) {
    char* p = args;
    while (*p == ' ' || *p == '\t') ++p;
    for (; *p != '\0'; ++p) {
        char c = *p;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        emit_char(c);
    }
    emit_char('\n');
}

/* M7 in-OS installer shell front end.  Kernel enforces disk marker +
 * source + exact confirmation; shell only collects input. */
static void cmd_install(char* args) {
    while (*args == ' ' || *args == '\t') ++args;
    if (*args == '\0') {
        sys_syscall1(SYS_INSTALLER, -1);
        emit_str("usage: install <disk> [ERASE FALCONOS]\n");
        return;
    }

    char* end = NULL;
    long disk = strtol(args, &end, 10);
    if (end == args || disk < 0 || disk > 0xFFFFFFFFL) {
        emit_line("usage: install <disk> [ERASE FALCONOS]");
        return;
    }

    char confirmation[64];
    memset(confirmation, 0, sizeof(confirmation));
    if (end == NULL || *end == '\0') {
        emit_str("WARNING: erase entire scratch disk. Type ERASE FALCONOS: ");
        read_line(confirmation, sizeof(confirmation));
    } else {
        char* rest = end;
        while (*rest == ' ' || *rest == '\t') ++rest;
        size_t used = 0;
        while (rest[used] != '\0' && used + 1 < sizeof(confirmation)) {
            confirmation[used] = rest[used];
            ++used;
        }
        confirmation[used] = '\0';
        while (used != 0 && (confirmation[used - 1] == ' ' ||
                             confirmation[used - 1] == '\t' ||
                             confirmation[used - 1] == '\r' ||
                             confirmation[used - 1] == '\n')) {
            confirmation[--used] = '\0';
        }
    }

    if (sys_syscall2(SYS_INSTALLER, disk, (long)(uintptr_t)confirmation) == -1)
        emit_line("installer: FAILED");
    else
        emit_line("installer: OK");
}

/* ------------------------------------------------------------------ */
/* dispatch                                                            */
/* ------------------------------------------------------------------ */

static void cmd_fsmount(char* args) {
    while (*args == ' ' || *args == '\t') ++args;
    if (*args == '\0') { emit_line("usage: fsmount <disk>"); return; }
    long disk = strtol(args, NULL, 10);
    if (disk < 0 || disk > 0xFFFFFFFFL) { emit_line("usage: fsmount <disk>"); return; }
    if (sys_syscall1(SYS_FS_MOUNT, disk) == -1) emit_line("fsmount: FAILED");
    else emit_line("fsmount: OK");
}

static void cmd_fswrite(char* args) {
    while (*args == ' ' || *args == '\t') ++args;
    if (*args == '\0') { emit_line("usage: fswrite <path> <text...>"); return; }
    char* path = args;
    char* rest = args;
    while (*rest != '\0' && *rest != ' ' && *rest != '\t') ++rest;
    if (*rest == '\0') { emit_line("usage: fswrite <path> <text...>"); return; }
    *rest++ = '\0';
    while (*rest == ' ' || *rest == '\t') ++rest;
    const long length = (long)strlen(rest);
    if (sys_syscall3(SYS_FS_WRITE, (long)(uintptr_t)path,
                     (long)(uintptr_t)rest, length) == -1)
        emit_line("fswrite: FAILED");
    else
        emit_line("fswrite: OK");
}

static void cmd_fscat(char* args) {
    while (*args == ' ' || *args == '\t') ++args;
    if (*args == '\0') { emit_line("usage: fscat <path>"); return; }
    char* end = args;
    while (*end != '\0' && *end != ' ' && *end != '\t') ++end;
    *end = '\0';

    char data[2048];
    long got = sys_syscall3(SYS_FS_READ, (long)(uintptr_t)args,
                            (long)(uintptr_t)data, sizeof(data) - 1);
    if (got == -1) { emit_line("fscat: FAILED"); return; }
    if (got > (long)sizeof(data) - 1) got = sizeof(data) - 1;
    if (got > 0) emit(data, (size_t)got);  // `data` was NUL-padded by kernel
    if (got == 0 || data[got - 1] != '\n') emit_char('\n');
}

static void cmd_fsmkdir(char* args) {
    while (*args == ' ' || *args == '\t') ++args;
    if (*args == '\0') { emit_line("usage: fsmkdir <path>"); return; }
    char* end = args;
    while (*end != '\0' && *end != ' ' && *end != '\t') ++end;
    *end = '\0';
    if (sys_syscall1(SYS_FS_MKDIR, (long)(uintptr_t)args) == -1)
        emit_line("fsmkdir: FAILED");
    else
        emit_line("fsmkdir: OK");
}

static void cmd_fsls(char* args) {
    while (*args == ' ' || *args == '\t') ++args;
    const char* path = *args == '\0' ? "/" : args;
    char* end = (char*)path;
    while (*end != '\0' && *end != ' ' && *end != '\t') ++end;
    *end = '\0';
    char data[2048];
    long got = sys_syscall3(SYS_FS_LIST, (long)(uintptr_t)path,
                            (long)(uintptr_t)data, sizeof(data) - 1);
    if (got == -1) { emit_line("fsls: FAILED"); return; }
    if (got > (long)sizeof(data) - 1) got = sizeof(data) - 1;
    if (got > 0) emit(data, (size_t)got);
    if (got == 0 || data[got - 1] != '\n') emit_char('\n');
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Parse "bb:dd.f" (hex bus, hex device, fn digit) into a devinfo request. */
static int parse_pci_address(const char* text, long* request) {
    int bus = 0, device = 0, function;
    int digits = 0, d;
    while ((d = hex_digit(*text)) >= 0 && digits < 2) { bus = bus * 16 + d; ++text; ++digits; }
    if (digits == 0 || *text != ':') return 0;
    ++text;
    digits = 0;
    while ((d = hex_digit(*text)) >= 0 && digits < 2) { device = device * 16 + d; ++text; ++digits; }
    if (digits == 0 || *text != '.' || device > 31) return 0;
    ++text;
    if (*text < '0' || *text > '7') return 0;
    function = *text - '0';
    *request = (long)(0x100 | ((long)bus << 16) | ((long)device << 24) |
                      ((long)function << 29));
    return 1;
}

/* Hardware reports are built by the kernel as text. */
static void cmd_devinfo(long topic, const char* name) {
    static char report[4096];
    long got = sys_syscall3(SYS_DEVINFO, topic, (long)(uintptr_t)report,
                            sizeof(report));
    if (got < 0) {
        emit_str(name);
        emit_line(": FAILED");
        return;
    }
    if (got > (long)sizeof(report)) got = (long)sizeof(report);
    emit(report, (size_t)got);
}

int shell_exec_line(const char* line, char* output, size_t output_size) {
    if (line == NULL) return 0;

    char work[256];
    size_t len = strlen(line);
    if (len >= sizeof(work)) len = sizeof(work) - 1;
    memcpy(work, line, len);
    work[len] = '\0';

    /* strip leading spaces */
    char* p = work;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;

    /* capture setup */
    char* saved_capture = capture;
    size_t saved_size = capture_size;
    size_t saved_used = capture_used;
    capture = output;
    capture_size = output_size;
    capture_used = 0;
    if (output != NULL && output_size != 0) output[0] = '\0';

    int leave = 0;
    char* args = NULL;

    if (*p == '\0') {
        /* blank line: nothing */
    } else if (match_command(p, "echo", &args)) {
        cmd_echo(args);
    } else if (match_command(p, "help", NULL)) {
        emit_str(kHelp);
    } else if (match_command(p, "pid", NULL)) {
        emit_number(getpid());
        emit_char('\n');
    } else if (match_command(p, "mem", NULL)) {
        emit_str("mem: heap_used=");
        emit_number((long)malloc_heap_used());
        emit_char('\n');
    } else if (match_command(p, "add", &args)) {
        cmd_add(args);
    } else if (match_command(p, "upper", &args)) {
        cmd_upper(args);
    } else if (match_command(p, "install", &args)) {
        cmd_install(args);
    } else if (match_command(p, "fsmount", &args)) {
        cmd_fsmount(args);
    } else if (match_command(p, "fswrite", &args)) {
        cmd_fswrite(args);
    } else if (match_command(p, "fscat", &args)) {
        cmd_fscat(args);
    } else if (match_command(p, "fsmkdir", &args)) {
        cmd_fsmkdir(args);
    } else if (match_command(p, "fsls", &args)) {
        cmd_fsls(args);
    } else if (match_command(p, "lspci", NULL)) {
        cmd_devinfo(1, "lspci");
    } else if (match_command(p, "wifi", &args)) {
        long request = 2;
        if (*args == '\0') {
            cmd_devinfo(request, "wifi");
        } else if (strcmp(args, "on") == 0) {
            cmd_devinfo(3, "wifi on");
        } else if (strcmp(args, "off") == 0) {
            cmd_devinfo(4, "wifi off");
        } else if (strcmp(args, "dma") == 0) {
            cmd_devinfo(5, "wifi dma");
        } else if (strcmp(args, "rings") == 0) {
            cmd_devinfo(6, "wifi rings");
        } else if (strcmp(args, "fw") == 0) {
            cmd_devinfo(7, "wifi fw");
        } else if (parse_pci_address(args, &request)) {
            cmd_devinfo(2 | request, "wifi");
        } else {
            emit_line("usage: wifi [on|off|dma|rings|fw|bb:dd.f]   (see lspci for addresses)");
        }
    } else if (match_command(p, "clear", NULL)) {
        emit_str("\x1B[2J\x1B[H");
    } else if (match_command(p, "exit", NULL)) {
        emit_line("bye");
        leave = 1;
    } else {
        emit_str("shell: command not found: ");
        char* word = p;
        char* end = p;
        while (*end != '\0' && *end != ' ' && *end != '\t') ++end;
        char saved = *end;
        *end = '\0';
        emit_str(word);
        *end = saved;
        emit_char('\n');
    }

    /* restore capture */
    capture = saved_capture;
    capture_size = saved_size;
    capture_used = saved_used;
    return leave;
}

void shell_repl(void) {
    char line[256];
    emit_line("falconOS shell. Type 'help'.");
    for (;;) {
        emit_str("falconOS$ ");
        int count = read_line(line, sizeof(line));
        if (count < 0) count = 0;
        line[count] = '\0';
        if (shell_exec_line(line, NULL, 0)) break;
    }
}
