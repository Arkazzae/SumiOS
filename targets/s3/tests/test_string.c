/* The freestanding string functions of app_string.c on the host, renamed
 * so that they do not replace the C library's. The C library's headers
 * come first: glibc defines some of these functions inline in them, and
 * those definitions must keep their own names. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#define __errno t_errno
#define strcpy t_strcpy
#define strcat t_strcat
#define atoi t_atoi
#define abs t_abs
#define memmove t_memmove
#define memchr t_memchr
#define strchr t_strchr
#define strrchr t_strrchr
#define strcmp t_strcmp
#define strncmp t_strncmp
#define strnlen t_strnlen
#define strspn t_strspn
#define strcspn t_strcspn
#define strncasecmp t_strncasecmp
#define strcasecmp t_strcasecmp
#define strstr t_strstr
#define strncat t_strncat
#define strpbrk t_strpbrk
#define strsep t_strsep
#define S3_BOOT_APPS 1
#include <stddef.h>
int *__errno(void);
char *strcpy(char *dst, const char *src);
char *strcat(char *dst, const char *src);
int atoi(const char *text);
int abs(int n);
void *memmove(void *dst, const void *src, size_t n);
void *memchr(const void *src, int value, size_t n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
int strcmp(const char *s, const char *t);
int strncmp(const char *s, const char *t, size_t n);
size_t strnlen(const char *s, size_t n);
size_t strspn(const char *s, const char *set);
size_t strcspn(const char *s, const char *set);
int strncasecmp(const char *a, const char *b, size_t n);
int strcasecmp(const char *a, const char *b);
char *strstr(const char *s, const char *pattern);
char *strncat(char *dst, const char *src, size_t n);
char *strpbrk(const char *s, const char *set);
char *strsep(char **cursor, const char *set);
#include "../app_string.c"
#include "test.h"

int main(void)
{
    /* strcasecmp folds ASCII only and orders like strcmp after folding. */
    CHECK_EQ(strcasecmp("Type", "tYPE"), 0);
    CHECK_EQ(strcasecmp("dir", "DIR"), 0);
    CHECK(strcasecmp("file", "files") < 0);
    CHECK(strcasecmp("b", "A") > 0);
    CHECK(strcasecmp("\xc5\x81", "\xc5\x82") != 0);
    CHECK_EQ(strcasecmp("", ""), 0);

    const char *s = "Content-Type: multipart/mixed";
    CHECK(strstr(s, "multipart") == s + 14);
    CHECK(strstr(s, "") == s);
    CHECK(strstr(s, "mixed!") == NULL);
    CHECK(strstr("aab", "ab") != NULL && strstr("ab", "abc") == NULL);
    CHECK(strstr("", "") != NULL && strstr("", "a") == NULL);

    /* strncat stops at n bytes or the end of src, and always terminates. */
    char b[16] = "ab";
    CHECK(strncat(b, "cdef", 2) == b);
    CHECK(!strcmp(b, "abcd"));
    CHECK(!strcmp(strncat(b, "xy", 10), "abcdxy"));
    CHECK(!strcmp(strncat(b, "zzz", 0), "abcdxy"));
    char c[4] = "abc";
    CHECK(!strcmp(strncat(c, "q", 0), "abc"));
    TEST_END();
}
