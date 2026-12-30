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
    X(0xdb1e, 0, 15, ECHO, 0x3d7b883a, 0xf561104f)                                                 \
    X(0x7f16, 0, 11, ADD_1, 0xe0b3e7b1, 0x21e99482)                                                \
    X(0xe049, 0, 38, ADD_4, 0x552af2d4, 0x8b181bcd)                                                \
    X(0xe51a, 0, 13, UPPER_1, 0xad52e0b4, 0xb67fd68c)                                              \
    X(0x7858, 0, 46, UPPER_4, 0xd4058040, 0x990a571d)                                              \
    X(0x8c51, 0, 42, CLIP, 0xe21f6637, 0x057327d0)                                                 \
    X(0x547e, 0, 66, CLIP_128, 0x7a7891af, 0xa56f219f)                                             \
    X(0xdc6f, 0, 58, FOLD, 0xca7de3a7, 0x8a930fc6)                                                 \
    X(0xd64d, 0, 40, PACKED_1, 0xfa9936a8, 0xc5fa33d5)                                             \
    X(0xd64d, 0, 40, PACKED_2, 0x2a326d79, 0x40bf8c96)                                             \
    X(0xa725, 0, 19, SINGLE, 0xa65cbe0f, 0x8d35f3ef)
