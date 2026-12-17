/* The rules. The head glides through a cell in one step. It may still turn until it reaches the
 * middle, then the next cell is tested: a wall or the body ends the game there. Where the head
 * leaves a cell, it enters the next one and the tail leaves its cell, unless the body grows. */
#include <string.h>

#include "snake.h"

enum {
    SLOW = 250000, /* Microseconds per cell at the start, */
    FAST = 120000, /* at the end, */
    FASTER = 2600, /* and how much faster each cell of length makes it. */
    EAT_AT = 147,  /* The mouth touches the apple in the next cell. */
    VERSION = 1,
};

static const int8_t step_x[4] = {0, 1, 0, -1}, step_y[4] = {-1, 0, 1, 0};

static int way_out(int cell)
{
    return cell & 3;
}

static int way_in(int cell)
{
    return cell >> 2 & 3;
}

int game_next(int cell, int way)
{
    int x = cell % COLS + step_x[way], y = cell / COLS + step_y[way];
    return x < 0 || x >= COLS || y < 0 || y >= ROWS ? NONE : y * COLS + x;
}

static int64_t period_of(int length)
{
    int64_t period = SLOW - (int64_t)(length - START_LENGTH) * FASTER;
    return period < FAST ? FAST : period;
}

static void place_apple(game_t *g, int taken)
{
    int free = 0;
    for (int i = 0; i < CELLS; i++)
        free += !g->cell[i] && i != taken;
    g->apple = NONE;
    if (!free)
        return;
    int pick = (int)(os_random() % (uint32_t)free);
    for (int i = 0; i < CELLS && g->apple == NONE; i++)
        if (!g->cell[i] && i != taken && !pick--)
            g->apple = (uint8_t)i;
}

void game_new(game_t *g)
{
    memset(g, 0, sizeof *g);
    int row = 3 * COLS;
    g->tail = (uint8_t)(row + 2);
    g->head = (uint8_t)(row + 4);
    for (int i = g->tail; i <= g->head; i++)
        g->cell[i] = BODY | LEFT << 2 | RIGHT;
    g->length = START_LENGTH;
    g->steps = START_LENGTH - 1;
    g->apple = (uint8_t)(row + 11);
    g->period = period_of(START_LENGTH);
    g->step_at = -g->period / 2;
}

void game_start(game_t *g, int64_t now)
{
    g->step_at += now - g->time;
    g->ate_at += now - g->time;
    g->time = now;
    g->phase = PLAYING;
}

void game_pause(game_t *g)
{
    g->phase = PAUSED;
}

int game_progress(const game_t *g)
{
    int64_t p = (g->time - g->step_at) * WHOLE / g->period;
    return p < 0 ? 0 : p > WHOLE ? WHOLE : (int)p;
}

void game_turn(game_t *g, int way)
{
    int now_out = way_out(g->cell[g->head]);
    int last = g->queued ? g->queue[g->queued - 1] : now_out;
    if (way == last || way == (last ^ 2))
        return;
    /* A turn bends this cell while the head has not reached its middle, once. */
    bool straight = now_out == (way_in(g->cell[g->head]) ^ 2);
    if (!g->queued && !g->committed && straight)
        g->cell[g->head] = (uint8_t)((g->cell[g->head] & ~3) | way);
    else if (g->queued < 2)
        g->queue[g->queued++] = (uint8_t)way;
}

static bool blocked(const game_t *g, int target)
{
    if (target == NONE)
        return true;
    /* The tail leaves its cell in the same step, unless the body grows. */
    return g->cell[target] && !(target == g->tail && !g->grow);
}

static void eat(game_t *g, int target)
{
    g->score++;
    g->grow++;
    place_apple(g, target);
    g->bulge = true;
    g->ate_at = g->time;
    g->ate_way = g->steps * WHOLE + EAT_AT;
}

static void enter(game_t *g)
{
    int way = way_out(g->cell[g->head]), next = game_next(g->head, way);
    g->held = g->grow > 0;
    if (g->held) {
        g->grow--;
        g->length++;
    } else {
        int tail = g->tail;
        g->tail = (uint8_t)game_next(tail, way_out(g->cell[tail]));
        g->cell[tail] = 0;
    }
    int out = way;
    if (g->queued) {
        out = g->queue[0];
        g->queue[0] = g->queue[1];
        g->queued--;
    }
    g->cell[next] = (uint8_t)(BODY | (way ^ 2) << 2 | out);
    g->head = (uint8_t)next;
    g->steps++;
    g->step_at += g->period;
    g->period = period_of(g->length);
    g->committed = false;
}

int game_advance(game_t *g, int64_t now)
{
    int events = 0;
    while (g->phase == PLAYING) {
        int target = game_next(g->head, way_out(g->cell[g->head]));
        int64_t at = g->step_at + g->period;
        if (!g->committed)
            at = g->step_at + g->period / 2;
        else if (target == g->apple)
            at = g->step_at + g->period * EAT_AT / WHOLE;
        if (now < at)
            break;
        g->time = at;
        if (!g->committed) {
            g->committed = true;
            if (g->length == CELLS) {
                g->phase = WON;
                events |= FILLED;
            } else if (blocked(g, target)) {
                g->phase = LOST;
                events |= CRASHED;
            }
        } else if (target == g->apple) {
            eat(g, target);
            events |= ATE;
        } else {
            enter(g);
        }
    }
    if (g->phase == PLAYING && now > g->time)
        g->time = now;
    return events;
}

void game_save(const game_t *g, saved_t *out)
{
    memset(out, 0, sizeof *out);
    out->version = VERSION;
    out->length = g->length;
    out->grow = g->grow;
    out->apple = g->apple;
    out->tail_from = (uint8_t)way_in(g->cell[g->tail]);
    out->head_to = (uint8_t)way_out(g->cell[g->head]);
    out->progress = (uint8_t)(game_progress(g) < WHOLE ? game_progress(g) : WHOLE - 1);
    out->held = g->held;
    out->score = g->score;
    for (int i = 0, c = g->tail; i < g->length; c = game_next(c, way_out(g->cell[c])))
        out->cells[i++] = (uint8_t)c;
}

static int way_between(int from, int to)
{
    for (int way = 0; way < 4; way++)
        if (game_next(from, way) == to)
            return way;
    return -1;
}

/* Anything that is not a whole snake on the field gives false and leaves `g` alone. */
bool game_load(game_t *g, const saved_t *in)
{
    int n = in->length;
    if (in->version != VERSION || n < 2 || n > CELLS || in->grow > CELLS - n || in->held > 1 ||
        in->tail_from > 3 || in->head_to > 3 || in->score > CELLS)
        return false;
    game_t next = {0};
    int from = in->tail_from;
    for (int i = 0; i < n; i++) {
        int c = in->cells[i];
        int out = i + 1 < n ? way_between(c, in->cells[i + 1]) : in->head_to;
        if (c >= CELLS || next.cell[c] || out < 0 || out == from)
            return false;
        next.cell[c] = (uint8_t)(BODY | from << 2 | out);
        from = out ^ 2;
    }
    if (in->apple != NONE && (in->apple >= CELLS || next.cell[in->apple]))
        return false;
    next.tail = in->cells[0];
    next.head = in->cells[n - 1];
    next.apple = in->apple;
    next.length = (uint8_t)n;
    next.grow = in->grow;
    next.held = in->held;
    next.score = in->score;
    next.steps = n - 1;
    next.phase = PAUSED;
    next.period = period_of(n);
    next.step_at = -next.period * in->progress / WHOLE;
    *g = next;
    return true;
}
