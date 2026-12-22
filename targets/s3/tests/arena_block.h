/* The arena of a host test: the two symbols that ram_plan.ld gives on the
 * chip. The block between them is smaller than the size in the product's
 * header, as in a session with --room, and no multiple of 16. What is behind
 * it is a guard: whoever takes the header's size writes there. Included by
 * one file of a test. */
#pragma once
#include "ram_plan.h"

enum { ARENA_BYTES = RAM_ARENA_SIZE - 1536 - 8 };

/* Initialised, so that it is no common symbol, which has no place to count
 * from. */
_Alignas(16) unsigned char ram_arena[RAM_ARENA_SIZE] = {0};

#define ARENA_TEXT_(x) #x
#define ARENA_TEXT(x) ARENA_TEXT_(x)
#define ARENA_SYMBOL(name) ARENA_TEXT(__USER_LABEL_PREFIX__) name
__asm__(".globl " ARENA_SYMBOL("ram_arena_end") "\n"
        ".set " ARENA_SYMBOL("ram_arena_end") ", " ARENA_SYMBOL("ram_arena") " + "
        ARENA_TEXT(RAM_ARENA_SIZE) " - 1544\n");
_Static_assert(ARENA_BYTES == RAM_ARENA_SIZE - 1544, "as the symbol says");
