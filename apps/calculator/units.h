/* The units the calculator converts between. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "text.h"

enum { KINDS = 12, TEMPERATURE = 2 };

/* Where the result goes when nobody chose: metric goes to US, US to metric, the rest to what the
 * language uses. RARE is added for units that are in the list but never the first answer, because
 * people say 5.9 ft and not 1.97 yd. Every kind has at least two that are not. */
enum { METRIC, US, OTHER, RARE = 4 };

/* Before a name: the first one of the unit in French, Spanish or German. */
#define FR "\1"
#define ES "\2"
#define DE "\3"

typedef struct {
    double size;       /* In the unit each kind is counted in, see units.c. */
    double zero;       /* Where its 0 is in that unit. Only temperatures have one. */
    const char *names; /* By spaces, with or without accents. The first is written into the line and
                          shown, unless the language has one of its own. */
    const char *ru;    /* The same in Russian, which knows both. NULL: only the other names. */
    char *(*word)(const char *language, char *out, size_t size, int count); /* NULL: the symbol. */
    uint8_t part; /* A text_t: the name after a fraction, for units with a word. */
    uint8_t kind, group;
} unit_t;

/* Kinds in order, the units of each from the largest down. The unit somebody chose is saved as its
 * place here, so a table in a different order needs a new CHOSEN_VERSION. */
extern const unit_t UNITS[];
extern const int UNIT_COUNT;
extern const uint8_t KIND_NAMES[KINDS]; /* text_t */
