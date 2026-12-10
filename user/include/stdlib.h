#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void* malloc(size_t size);
void* calloc(size_t count, size_t size);
void* realloc(void* ptr, size_t size);
void free(void* ptr);

long strtol(const char* s, char** endptr, int base);
unsigned long strtoul(const char* s, char** endptr, int base);
int atoi(const char* s);
long atol(const char* s);
char* itoa(int value, char* out, int base);
char* ltoa(long value, char* out, int base);
void itoa_u(unsigned long value, char* out, int base, int uppercase);

int abs(int x);
long labs(long x);

void exit(int status);
void abort(void);

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

unsigned long malloc_heap_used(void);
unsigned long malloc_heap_free_list(void);

int rand(void);
void srand(unsigned int seed);
#define RAND_MAX 0x7FFFFFFF

#ifdef __cplusplus
}
#endif
