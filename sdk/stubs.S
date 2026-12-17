/* The functions of the system, as an app sees them: each one jumps through the system's table.
 *
 * An app calls with call8, so the return address is in a8, the arguments start at a10 and only a9
 * is free until the function's own `entry`. The jump leaves all of them as they were, so the
 * system's function runs as if the app had called it. tools/apps/build.py checks both in every
 * app. Each stub has its own section, so an app keeps only those it uses. */
#include "package.h"

    .set os_index, 0

#define EXPORT(name)                                                                               \
    .section .text.name, "ax";                                                                     \
    .global name;                                                                                  \
    .type name, @function;                                                                         \
    .align 4;                                                                                      \
    name:                                                                                          \
    movi a9, OS_TABLE_AT;                                                                          \
    l32i a9, a9, 0;                                                                                \
    .if os_index > 254;                                                                            \
    .error "the table is out of reach of l32i";                                                    \
    .endif;                                                                                        \
    l32i a9, a9, 4 + 4 * os_index;                                                                 \
    jx a9;                                                                                         \
    .size name, . - name;                                                                          \
    .set os_index, os_index + 1;

#include "exports.h"
