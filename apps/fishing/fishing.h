/* Fishing. The kinds and how they look are in kinds.c, a round without the screen in round.c, the
 * screens in paint.c, the keys and the course of the game in app.c, the sensor in motion.c. */
#pragma once

#include "sumios.h"
#include "motion.h"
#include "shape.h"
#include "text.h"

/* --- What lives in the water --- */

enum { KINDS = 14 };
#define FULL UINT32_MAX /* For kind_draw: in its own colours. */

typedef enum { DAY, EVENING, NIGHT } hour_t;
enum { BY_DAY = 1 << DAY, BY_EVENING = 1 << EVENING, BY_NIGHT = 1 << NIGHT, ALWAYS = 7 };

/* How a kind is drawn besides its body. */
enum { BELLY = 1, GILL = 2, SCALES = 4, BEARD = 8, SHARP = 16 };

typedef struct {
    const tenth_t *p;
    uint8_t n;
} poly_t;

#define POLY(...)                                                                                  \
    {(const tenth_t[]){__VA_ARGS__}, sizeof((tenth_t[]){__VA_ARGS__}) / sizeof(tenth_t)}

typedef struct {
    uint32_t colour;
    poly_t shape;
} mark_t;

/* Outlines are 100 units wide and look to the left, the middle is at 0. Colours are 0xRRGGBB. */
typedef struct {
    text_t name;
    poly_t body;         /* Smooth unless SHARP. */
    const poly_t *fins;  /* Behind the body in the colour of the fins, until one with n = 0. */
    const mark_t *marks; /* On the body, until one with n = 0. */
    poly_t mouth, spots;
    const uint8_t *bars; /* Where dark bars go across, until 0. */
    tenth_t eye;
    uint8_t eye_r;  /* 1/10 unit, 0 for none. */
    uint8_t spot_r; /* 1/100 unit. */
    uint32_t colour, belly, fin, detail;
    uint8_t looks;
    uint8_t width; /* In the album, in px. Fish are 45. */
    int8_t lower;  /* In the album, in px. */
    /* Where and when it bites. */
    uint8_t often;  /* Against the others that could bite. */
    uint8_t metres; /* It lives at least this far from the bank. */
    uint8_t hours;
    uint8_t pull; /* 0 to 100. */
    uint8_t cm_least, cm_most;
    uint32_t density; /* Grams are cm³ times this, over a million. */
} kind_t;

extern const kind_t kinds[KINDS];

/* Left edge at `x`, middle at `y`, `w` wide, all in 1/256 px. `flat` is one colour for the whole
 * shape, or FULL. `turn` in 1/10 degree. */
void kind_draw(gfx_surface_t *s, int kind, gfx_fx_t x, gfx_fx_t y, gfx_fx_t w, uint32_t flat,
               int32_t turn, bool flip);
/* Where the line is tied, for a kind drawn as above. */
gfx_point_t kind_mouth(int kind, gfx_fx_t x, gfx_fx_t y, gfx_fx_t w, int32_t turn);
uint32_t kind_grams(int kind, int cm);
/* How far it reaches above and below the middle, in 1/10 unit. */
void kind_extent(int kind, int *top, int *bottom);

/* --- A round --- */

typedef enum { QUIET, NEAR, NIBBLE, BITE, GONE } phase_t;

/* The next one to come to the float. Times in microseconds, as `now`. */
typedef struct {
    int64_t near_at;  /* Its shadow starts to come closer. */
    int64_t bite_at;  /* Nibbles come before, NIBBLE_GAP apart. */
    int64_t bite_end; /* Too late from here. */
    uint16_t cm;
    uint8_t kind, nibbles;
    bool from_left;
} fish_t;

enum {
    WAIT_LEAST = 4000000,
    WAIT_MOST = 25000000,
    NEAR_TIME = 2500000,
    NIBBLE_GAP = 1300000,
    NIBBLE_TIME = 400000,
};

/* From the cast to the splash. */
int64_t flight_time(int metres);

int fish_pick(int metres, hour_t hour, uint32_t random);
fish_t fish_next(int64_t from, int metres, hour_t hour);
phase_t fish_phase(const fish_t *f, int64_t at);
/* The nibble going on at `at`: 1 is the last one before the bite, 0 is none. */
int fish_nibble(const fish_t *f, int64_t at);
/* How far the float is pulled down, 0 to 1000. */
int fish_dip(const fish_t *f, int64_t at);
/* 0 to 1000, how big it is among its kind. */
int fish_size(const fish_t *f);

typedef struct {
    int32_t left;                /* Millimetres of line out. */
    int32_t strain;              /* 0 to 1000, where it breaks. */
    int64_t at;                  /* Worked out until here. */
    int64_t spell_at, spell_end; /* The fish pulls away. */
    int64_t ended;               /* The last spell. */
    uint8_t pull;
} reel_t;

typedef enum { REELING, LANDED, BROKE } reel_end_t;

enum { STRAINED = 300 }; /* From here it is shown. */

void reel_start(reel_t *r, int metres, int kind, int64_t at);
/* `wind` from -1000, giving line as fast as it goes, to 1000, winding in as fast as it goes. */
reel_end_t reel_step(reel_t *r, int64_t now, int wind);
/* How hard the fish pulls now, 0 to 1000. */
int reel_pulling(const reel_t *r, int64_t now);

/* --- Saved --- */

enum { RECORD_VERSION = 1 };

typedef struct {
    uint8_t version, best_throw; /* Metres. */
    uint16_t count[KINDS];
    uint16_t longest[KINDS]; /* Centimetres. */
    uint32_t throws;
} record_t;

/* --- The game --- */

typedef enum { CAST, FLY, WAIT, REEL, CAUGHT, ALBUM, NO_SCREEN } screen_t;

/* What a catch was for its kind. */
typedef enum { FIRST, LONGER, SHORTER } verdict_t;

enum { NO_NOTE = TEXT_COUNT };

/* Letters larger than the fonts are drawn small first, then enlarged. */
enum { BIG_W = 128, BIG_H = 28 };

/* What is on the screen, so that only what changed is drawn again. */
typedef struct {
    screen_t screen;
    hour_t hour;
    bool keys, bar; /* The bar is the red one at the bottom, or the bite while waiting. */
    int16_t note, rod, bend, dy, rings, metres, strain, pull;
    uint16_t shadow;
    uint8_t chosen;
    gfx_rect_t box; /* Of the rod or the shadow. */
} shown_t;

typedef struct {
    record_t record;
    motion_t motion;
    bool sensor;    /* It answered the last time it was asked, or is still starting. */
    int64_t waking; /* Until then it may be starting. 0 once it has answered. */
    screen_t screen, back;
    hour_t hour;
    int64_t shown_at; /* When the screen was first seen. */
    int16_t note;     /* Something to say, or NO_NOTE. */
    int64_t note_until;
    /* Casting. */
    bool holding;
    int64_t hold_at;
    int16_t rod, bend; /* As the screen shows them. */
    uint8_t metres, best_before;
    /* Waiting. */
    fish_t fish;
    int64_t splash_at, jerk_at;
    uint8_t heard; /* Nibbles that made a sound, BITE_HEARD after the bite. */
    /* Winding in. */
    reel_t reel;
    int32_t hooked_pitch;
    bool wind_key, give_key;
    /* Caught. */
    verdict_t verdict;
    uint8_t kind;
    uint16_t cm;
    /* My fish. */
    uint8_t chosen, top;
    shown_t shown;
    uint8_t letters[BIG_W / 2 * BIG_H];
} game_t;

enum { BITE_HEARD = 255 };

/* Draws what changed and returns when it wants to draw again. */
int64_t paint(game_t *g, gfx_surface_t *s, int64_t now);
