/* Snake: the rules in game.c, the screen and the keys in app.c. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sumios.h"

enum {
    COLS = 16,
    ROWS = 7,
    CELLS = COLS * ROWS,
    START_LENGTH = 3,
    NONE = 255,  /* No cell: beyond the wall, or no apple left. */
    WHOLE = 256, /* The way through one cell, as progress counts it. */
    MIDDLE = WHOLE / 2,
};

/* Ways out of a cell. A cell of the body keeps the side it was entered by and the side it is left
 * by, so it can be drawn without the rest of the body. */
enum { UP, RIGHT, DOWN, LEFT };
enum { BODY = 16 }; /* A cell is 0 when free, else BODY | from << 2 | to. */

typedef enum { READY, PLAYING, PAUSED, LOST, WON } phase_t;

/* What happened while the game ran. */
enum { ATE = 1, CRASHED = 2, FILLED = 4 };

typedef struct {
    uint8_t cell[CELLS];
    uint8_t tail, head, apple, length;
    uint8_t grow;     /* Apples eaten that the body has not grown by yet. */
    uint8_t queue[2]; /* Turns for the cells after this one. */
    uint8_t queued, phase;
    bool held;      /* The tail stays where it is during this step. */
    bool committed; /* The head is past the middle of its cell, so its way out is fixed. */
    bool bulge;     /* The last apple still travels down the body. */
    uint16_t score;
    int32_t steps;   /* Cells the head has entered. The head cell is number `steps`. */
    int32_t ate_way; /* Where the head was when it ate, in 1/256 cell along the way it went. */
    /* Microseconds. The game time only runs while it is played. */
    int64_t time, step_at, period, ate_at;
} game_t;

/* A game as it is saved. Cells go from the tail to the head. */
typedef struct {
    uint8_t version, length, grow, apple;
    uint8_t tail_from, head_to, progress, held;
    uint16_t score, best_before;
    uint8_t cells[CELLS];
} saved_t;

void game_new(game_t *g);
void game_start(game_t *g, int64_t now); /* From READY or PAUSED. */
void game_pause(game_t *g);
int game_advance(game_t *g, int64_t now); /* Returns ATE, CRASHED and FILLED. */
void game_turn(game_t *g, int way);
int game_progress(const game_t *g); /* Of the head through its cell, 0 to WHOLE. */
int game_next(int cell, int way);   /* NONE beyond the wall. */
void game_save(const game_t *g, saved_t *out);
bool game_load(game_t *g, const saved_t *in);

/* What one cell of the field shows. Two cells that look the same are equal byte for byte. */
typedef struct {
    gfx_point_t head, bulge;
    int16_t head_dx, head_dy; /* The way the head looks, in 1/4096. */
    uint16_t start, end;      /* The part of the cell's own piece of body that is there. */
    uint16_t tail_start;      /* The same for the tail, when its end reaches into this cell. */
    uint8_t bulge_r;          /* In 1/16 px. */
    uint8_t dot;              /* Of the full dot, in 1/64. */
    uint8_t ways, tail_ways;
    uint8_t apple; /* Its cell plus one, 0 when it does not reach here. */
    uint8_t flags;
} look_t;
_Static_assert(sizeof(look_t) == 32, "a look has no padding, so that memcmp can compare two");

typedef struct {
    game_t game;
    look_t shown[CELLS];
    uint16_t best, best_before, shown_score, shown_best;
    bool drawn; /* False when everything has to be drawn. */
} snake_t;
