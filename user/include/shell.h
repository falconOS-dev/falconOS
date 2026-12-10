#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Runs one shell command.  If `output` is non-NULL, output is captured
 * (NUL-terminated, truncated to `output_size`); otherwise it goes to
 * stdout.  Returns non-zero when the shell should exit. */
int shell_exec_line(const char* line, char* output, size_t output_size);

/* Interactive REPL on the serial console. */
void shell_repl(void);

#ifdef __cplusplus
}
#endif
