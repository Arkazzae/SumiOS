/* Comparing typed text with names, both UTF-8. Case and the marks of Polish letters and of
 * Latin-1 do not count, so `zolty` finds `Żółty` and `sao` finds `São Paulo`. Nor does the case of
 * Cyrillic, where ё is е, and й is a letter of its own. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

enum { FIND_NAME_MAX = 32 }; /* Characters of a name that are compared. */

/* 0 when `typed` starts a word of `name`, 1 when it is only inside one, -1 when it is not there. */
int find_match(const char *name, const char *typed);

/* True when `typed` is the start of `name`. */
bool find_starts(const char *name, const char *typed);

/* Below 0, 0 or above 0 as `a` sorts before, with or after `b`. Cyrillic comes after Latin. */
int find_order(const char *a, const char *b);

/* The fewest edits that turn `typed` into the start of `name`: a character added, removed, changed,
 * or two neighbours swapped. */
int find_distance(const char *name, const char *typed);

/* Bytes of `name` that make up as many characters as `typed` has. */
size_t find_skip(const char *name, const char *typed);
