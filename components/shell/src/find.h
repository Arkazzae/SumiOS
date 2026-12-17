/* Comparing typed text with names, both UTF-8. Case and the marks of Polish letters do not count,
 * so `zolty` finds `Żółty`. */
#pragma once

#include <stddef.h>

enum { FIND_NAME_MAX = 32 }; /* Characters of a name that are compared. */

/* 0 when `typed` starts a word of `name`, 1 when it is only inside one, -1 when it is not there. */
int find_match(const char *name, const char *typed);

/* The fewest edits that turn `typed` into the start of `name`: a character added, removed, changed,
 * or two neighbours swapped. */
int find_distance(const char *name, const char *typed);

/* Bytes of `name` that make up as many characters as `typed` has. */
size_t find_skip(const char *name, const char *typed);
