/* falconOS text shell.  Built-in commands; output can be captured. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

/* ------------------------------------------------------------------ */
/* dispatch                                                            */
/* ------------------------------------------------------------------ */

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
