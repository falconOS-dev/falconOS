#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int putchar(int c);
int puts(const char* s);
int fputs(const char* s, void* stream);  // stream ignored (serial console)
int printf(const char* format, ...);
int snprintf(char* out, size_t size, const char* format, ...);
int vsnprintf(char* out, size_t size, const char* format, va_list args);
int sprintf(char* out, const char* format, ...);
int vprintf(const char* format, va_list args);
int fprintf(void* stream, const char* format, ...);  // stream ignored

int getchar(void);
char* fgets(char* s, int size, void* stream);  // serial console line read
int read_line(char* s, size_t size);            // returns bytes read
int puts_err(const char* s);                    // stderr shares serial

#ifdef __cplusplus
}
#endif
