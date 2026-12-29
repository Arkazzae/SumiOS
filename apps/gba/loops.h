/* The loops of a mixer made up in test.c, for the table in components/gba/src/internal.h. */
#include <stdbool.h>
extern unsigned gba_ran;
extern bool gba_off;
#define GBA_RAN(rounds) (gba_ran += (rounds))
#define GBA_OFF         gba_off
#define GBA_MORE_LOOPS(X)                                                                          \
    X(0x1912, 2, 15, PLAIN, 0x296a7c00, 0x894b007a)                                                \
    X(0x7d29, 2, 27, VOICE_LR, 0x3803a134, 0x2d704162)                                             \
    X(0x7d29, 2, 27, VOICE_R9, 0x46914489, 0xe5b2d58f)                                             \
    X(0xdb1e, 0, 15, ECHO, 0x3d7b883a, 0xf561104f)
