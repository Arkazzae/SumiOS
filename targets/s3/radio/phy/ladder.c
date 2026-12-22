/* SumiOS's own receive gain ladder. The gains are our measurements of what
 * the bits of a gain code do; the rule and the numbers are in
 * ../notes/phy.md, "Gain ladder". */
#include "rxcal.h"

enum {
    TOP = 229,      /* gain of the last index */
    STEP = 10,      /* one index, and one fine step: 1 dB */
    FINE_STEPS = 6, /* codes 0 to 5; 6 and 7 add nothing */
};

/* Gains in 0.1 dB against front end 0x7e alone. */
typedef struct {
    uint8_t byte;
    uint8_t first; /* index from which this front-end gain is in use */
    int16_t gain;
} front_t;

static const front_t FRONT[] = {
    {0x34, 0, -290}, {0x50, 37, -226}, {0x70, 41, -182}, {0x7a, 54, -48}, {0x7e, 59, 0},
};

/* Baseband stages. Each set adds one bit to the one before. */
static const struct {
    uint8_t bits, gain;
} STAGES[] = {{0x00, 0}, {0x01, 61}, {0x03, 121}, {0x13, 180}};

uint16_t rxcal_ladder(unsigned index)
{
    const front_t *f = FRONT;
    for (unsigned i = 1; i < sizeof FRONT / sizeof FRONT[0]; i++)
        if (index >= FRONT[i].first)
            f = &FRONT[i];
    int want = TOP - STEP * (int)(PHY_GAINS - 1 - index) - f->gain;
    int least = INT16_MAX;
    unsigned code = 0;
    /* The nearest stage and fine step. Below index 30 that is always the
     * lowest gain. */
    for (unsigned s = 0; s < sizeof STAGES / sizeof STAGES[0]; s++)
        for (unsigned fine = 0; fine < FINE_STEPS; fine++) {
            int off = want - STAGES[s].gain - STEP * (int)fine;
            off = off < 0 ? -off : off;
            if (off < least) {
                least = off;
                code = (unsigned)STAGES[s].bits << 3 | fine;
            }
        }
    return (uint16_t)((unsigned)f->byte << 8 | code);
}
