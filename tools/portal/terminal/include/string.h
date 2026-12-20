#pragma once
#include <stddef.h>

/* Keep these shell helpers private when the S3 runtime also provides them. */
#define strcmp terminal_strcmp
#define strspn terminal_strspn

void *memcpy(void *dst, const void *src, size_t n);
void *memchr(const void *src, int value, size_t n);
void *memset(void *dst, int value, size_t n);
size_t strlen(const char *s);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
int strncmp(const char *s, const char *t, size_t n);
int strcmp(const char *s, const char *t);
char *strcpy(char *dst, const char *src);
char *strstr(const char *s, const char *pattern);
size_t strspn(const char *s, const char *set);
size_t strcspn(const char *s, const char *set);
