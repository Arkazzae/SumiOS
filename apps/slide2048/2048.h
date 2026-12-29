/**
 * 2048: the rules in game.c, the screen and the keys in app.c.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sumios.h"

enum {
    COLS = 4,
    ROWS = 4,
    CELLS = COLS * ROWS,
    WIN_EXP = 11,       /* 2^11 is 2048. */
    MAX_SAVED_EXP = 10, /* 1024 is the largest tile a game still being played holds. */
    MAX_SCORE = 100000000u,
};

/* Ways to slide the tiles. */
enum { UP, RIGHT, DOWN, LEFT };

typedef enum { PLAYING, PAUSED, WON, LOST } phase_t;

/* What happened in a move. */
enum {
    MOVED = 1,
    MERGED = 2,
    REACHED = 4,
    STUCK = 8,
};

typedef struct {
    uint8_t cell[CELLS]; /* 0 empty, 1 is 2, 2 is 4, ... 11 is 2048. */
    uint8_t phase;
    uint32_t score;
} game_t;

/* The game as it is kept while it is played or paused. */
typedef struct {
    uint8_t version;
    uint8_t cells[CELLS];
    uint32_t score, best_before;
} saved_t;

void game_new(game_t *g);
int game_move(game_t *g, int way); /* MOVED, MERGED, REACHED, STUCK, or 0. */
void game_pause(game_t *g);
void game_resume(game_t *g);
void game_save(const game_t *g, saved_t *out);
bool game_load(game_t *g, const saved_t *in);

/* The board lies on the left and the score panel on the right. */
enum {
    BOARD_X = 5,
    BOARD_Y = 5,
    BOARD_SIZE = 125,
    BOARD_PAD = 4,
    TILE = 27,
    GAP = 3,
    PANEL_X = 136,
    PANEL_W = 99,
};

typedef struct {
    game_t game;
    uint32_t best, best_before;
} twenty_t;
