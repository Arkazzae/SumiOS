/**
 * The rules of 2048. A tile is its exponent: 1 is 2, 2 is 4, and 11 is 2048.
 * Every line is read from the edge the tiles move towards; equal neighbours
 * merge once, from that edge. A move that changes the board adds a new tile,
 * 2 nine times out of ten and 4 the rest.
 */

#include <string.h>

#include "2048.h"

enum { VERSION = 1 };

static void add_tile(game_t *g)
{
    int free = 0;

    for (int i = 0; i < CELLS; i++)
        free += !g->cell[i];
    if (!free)
        return;

    int pick = (int)(os_random() % (uint32_t)free);

    for (int i = 0; i < CELLS; i++) {
        if (!g->cell[i] && !pick--) {
            g->cell[i] = (uint8_t)(os_random() % 10 == 9 ? 2 : 1);
            return;
        }
    }
}

static bool has_move(const game_t *g)
{
    for (int i = 0; i < CELLS; i++) {
        int x = i % COLS;
        int y = i / COLS;

        if (!g->cell[i])
            return true;

        if (x + 1 < COLS && g->cell[i] == g->cell[i + 1])
            return true;

        if (y + 1 < ROWS && g->cell[i] == g->cell[i + COLS])
            return true;
    }

    return false;
}

void game_new(game_t *g)
{
    memset(g, 0, sizeof *g);
    g->phase = PLAYING;
    add_tile(g);
    add_tile(g);
}

void game_pause(game_t *g)
{
    if (g->phase == PLAYING)
        g->phase = PAUSED;
}

void game_resume(game_t *g)
{
    if (g->phase == PAUSED)
        g->phase = PLAYING;
}

int game_move(game_t *g, int way)
{
    /* From the edge the tiles move towards, into the line. */
    static const int8_t step_x[4] = {0, -1, 0, 1};
    static const int8_t step_y[4] = {1, 0, -1, 0};
    uint8_t before[CELLS];
    int events = 0;
    uint32_t added = 0;
    bool reached = false;
    int dx, dy;

    if (g->phase != PLAYING || way < UP || way > LEFT)
        return 0;

    memcpy(before, g->cell, sizeof before);
    dx = step_x[way];
    dy = step_y[way];

    for (int line = 0; line < ROWS; line++) {
        uint8_t in[4];
        uint8_t out[4] = {0};
        int n = 0;
        bool combined = false;
        int x, y;

        switch (way) {
        case UP:
            x = line;
            y = 0;
            break;
        case RIGHT:
            x = COLS - 1;
            y = line;
            break;
        case DOWN:
            x = line;
            y = ROWS - 1;
            break;
        case LEFT:
            x = 0;
            y = line;
            break;
        }

        for (int k = 0; k < COLS; k++)
            in[k] = g->cell[(y + dy * k) * COLS + x + dx * k];

        for (int k = 0; k < COLS; k++) {
            uint8_t v = in[k];

            if (!v)
                continue;
            if (n > 0 && out[n - 1] == v && !combined) {
                out[n - 1] = (uint8_t)(v + 1);
                added += 1u << out[n - 1];
                combined = true;
                events |= MERGED;
                if (out[n - 1] >= WIN_EXP)
                    reached = true;
            } else {
                out[n++] = v;
                combined = false;
            }
        }

        for (int k = 0; k < COLS; k++)
            g->cell[(y + dy * k) * COLS + x + dx * k] = out[k];
    }

    if (!memcmp(before, g->cell, sizeof before))
        return 0;

    g->score += added;
    events |= MOVED;

    if (reached) {
        g->phase = WON;
        return events | REACHED;
    }

    add_tile(g);

    if (!has_move(g)) {
        g->phase = LOST;
        events |= STUCK;
    }

    return events;
}

void game_save(const game_t *g, saved_t *out)
{
    memset(out, 0, sizeof *out);
    out->version = VERSION;
    memcpy(out->cells, g->cell, sizeof out->cells);
    out->score = g->score;
}

bool game_load(game_t *g, const saved_t *in)
{
    game_t next = {0};
    int tiles = 0;

    if (in->version != VERSION || in->score > MAX_SCORE)
        return false;

    for (int i = 0; i < CELLS; i++) {
        if (in->cells[i] > MAX_SAVED_EXP)
            return false;
        tiles += in->cells[i] != 0;
    }

    if (!tiles)
        return false;

    memcpy(next.cell, in->cells, sizeof next.cell);
    next.phase = PAUSED;
    next.score = in->score;

    if (!has_move(&next))
        return false;

    *g = next;

    return true;
}
