#include <stdlib.h>
#include <string.h>

#include "stage/stage.h"
#include "test.h"
#include "words.h"

#include "snake.h"

extern const os_app_t app_snake;

enum { FRAME = 16812 };

static int at(int x, int y)
{
    return y * COLS + x;
}

/* --- The rules, without drawing --- */

/* The body is one unbroken line of cells from the tail to the head, and nothing else is taken. */
static bool whole(const game_t *g)
{
    int taken = 0, c = g->tail;
    for (int i = 0; i < CELLS; i++)
        taken += g->cell[i] != 0;
    for (int i = 1; i < g->length; i++) {
        if (!g->cell[c] || c == g->head)
            return false;
        c = game_next(c, g->cell[c] & 3);
        if (c == NONE)
            return false;
    }
    bool apple_ok = g->apple == NONE ? g->length >= CELLS - 1 : !g->cell[g->apple];
    return c == g->head && taken == g->length && apple_ok;
}

static bool counted(const game_t *g)
{
    return whole(g) && g->score == g->length - START_LENGTH + g->grow;
}

static int free_from(const game_t *g, int start)
{
    uint8_t seen[CELLS] = {0}, todo[CELLS];
    int n = 0, count = 0;
    todo[n++] = (uint8_t)start;
    seen[start] = 1;
    while (n) {
        int c = todo[--n];
        count++;
        for (int way = 0; way < 4; way++) {
            int next = game_next(c, way);
            if (next != NONE && !seen[next] && (!g->cell[next] || next == g->tail)) {
                seen[next] = 1;
                todo[n++] = (uint8_t)next;
            }
        }
    }
    return count;
}

/* A player that goes for the apple but keeps room to move. */
static int choose(const game_t *g)
{
    int best = -1, best_score = -1000000;
    int from = (g->cell[g->head] >> 2 & 3);
    for (int way = 0; way < 4; way++) {
        int next = game_next(g->head, way);
        if (way == from || next == NONE || (g->cell[next] && next != g->tail))
            continue;
        int room = free_from(g, next);
        int dx = abs(next % COLS - g->apple % COLS), dy = abs(next / COLS - g->apple / COLS);
        int score = (room >= g->length ? 1000 : room * 10) - (dx + dy);
        if (score > best_score) {
            best_score = score;
            best = way;
        }
    }
    return best < 0 ? g->cell[g->head] & 3 : best;
}

/* Every cell once: back along the top row, then down and up the columns. */
static int round_trip(int cell)
{
    int x = cell % COLS, y = cell / COLS;
    if (y == 0)
        return x ? LEFT : DOWN;
    if (x % 2 == 0)
        return y < ROWS - 1 ? DOWN : RIGHT;
    return y > 1 || x == COLS - 1 ? UP : RIGHT;
}

static saved_t snake_of(const int *xy, int n, int from, int to, int apple)
{
    saved_t s = {1, (uint8_t)n, 0,  (uint8_t)apple, (uint8_t)from, (uint8_t)to, MIDDLE, 0,
                 0, 0,          {0}};
    for (int i = 0; i < n; i++)
        s.cells[i] = (uint8_t)at(xy[2 * i], xy[2 * i + 1]);
    return s;
}

static void random_games(void)
{
    int broken = 0;
    for (int game = 0; game < 300; game++) {
        game_t g;
        game_new(&g);
        game_start(&g, 0);
        for (int64_t t = 0; g.phase == PLAYING && t < 600000000; t += 1000 + os_random() % 60000) {
            if (os_random() % 3 == 0)
                game_turn(&g, (int)(os_random() % 4));
            game_advance(&g, t);
            broken += !counted(&g);
        }
        CHECK(g.phase == LOST);
    }
    CHECK_EQ(broken, 0);
}

/* Plays like a person who looks ahead, and says how long a game takes and how far it gets. */
static void good_games(void)
{
    int64_t total_time = 0;
    int64_t longest = 0;
    int total_score = 0, broken = 0, games = 40, longest_score = 0;
    for (int game = 0; game < games; game++) {
        game_t g;
        game_new(&g);
        game_start(&g, 0);
        int steps = -1;
        int64_t t = 0;
        while (g.phase == PLAYING) {
            if (g.steps != steps) {
                steps = g.steps;
                game_turn(&g, choose(&g));
            }
            t += FRAME;
            game_advance(&g, t);
            broken += !counted(&g);
        }
        total_time += g.time;
        total_score += g.score;
        if (g.score > longest_score) {
            longest_score = g.score;
            longest = g.time;
        }
    }
    CHECK_EQ(broken, 0);
    printf("A careful player: score %d in %d s on average, at best %d in %d s\n",
           total_score / games, (int)(total_time / games / 1000000), longest_score,
           (int)(longest / 1000000));
}

static void filling(void)
{
    static const int start[] = {0, 1, 0, 2, 0, 3};
    saved_t s = snake_of(start, 3, UP, DOWN, at(5, 5));
    game_t g;
    CHECK(game_load(&g, &s));
    game_start(&g, 0);
    int steps = -1, broken = 0;
    for (int64_t t = 0; g.phase == PLAYING; t += FRAME) {
        if (g.steps != steps) {
            steps = g.steps;
            game_turn(&g, round_trip(g.head));
        }
        game_advance(&g, t);
        broken += !counted(&g);
    }
    CHECK_EQ(broken, 0);
    CHECK_EQ(g.phase, WON);
    CHECK_EQ(g.length, CELLS);
    CHECK_EQ(g.score, CELLS - START_LENGTH);
}

static void rules(void)
{
    game_t g;
    /* Into the neck: nothing. */
    game_new(&g);
    game_start(&g, 0);
    game_turn(&g, LEFT);
    game_advance(&g, 1000000);
    CHECK_EQ(g.head, at(8, 3));

    /* Two turns in one cell both count: up, then left. */
    game_new(&g);
    game_start(&g, 0);
    game_advance(&g, 10000);
    game_turn(&g, UP);
    game_turn(&g, LEFT);
    game_advance(&g, 400000);
    CHECK_EQ(g.head, at(5, 2));
    CHECK_EQ(g.cell[g.head] & 3, LEFT);

    /* The head can go where the tail is leaving, but not where it stays to grow. */
    static const int ring[] = {0, 0, 1, 0, 1, 1, 0, 1};
    saved_t s = snake_of(ring, 4, LEFT, UP, at(9, 5));
    CHECK(game_load(&g, &s));
    game_start(&g, 0);
    for (int64_t t = 0; t < 3000000 && g.phase == PLAYING; t += FRAME) {
        static const uint8_t round[4] = {RIGHT, DOWN, UP, LEFT}; /* By cell, in a ring of four. */
        game_advance(&g, t);
        game_turn(&g, round[g.head % 2 + g.head / COLS * 2]);
    }
    CHECK_EQ(g.phase, PLAYING);
    CHECK_EQ(g.steps, 15); /* Three cells, then one every 250 ms after the first 125. */
    s.grow = 1;
    s.score = 1;
    CHECK(game_load(&g, &s));
    game_start(&g, 0);
    game_advance(&g, 3000000);
    CHECK_EQ(g.phase, LOST);
    CHECK_EQ(g.head, at(0, 1));

    /* An apple: the body grows at the tail in the next step. */
    game_new(&g);
    g.apple = at(5, 3);
    game_start(&g, 0);
    int events = game_advance(&g, 100000);
    CHECK_EQ(events, ATE);
    CHECK_EQ(g.score, 1);
    CHECK(g.apple != NONE && !g.cell[g.apple] && g.apple != at(5, 3));
    game_advance(&g, 130000);
    CHECK(g.held && g.tail == at(2, 3) && g.length == 4);

    /* What is loaded is checked. */
    static const int apart[] = {0, 0, 2, 0, 3, 0};
    s = snake_of(apart, 3, LEFT, RIGHT, at(9, 5));
    CHECK(!game_load(&g, &s));
    static const int twice[] = {0, 0, 1, 0, 0, 0};
    s = snake_of(twice, 3, LEFT, RIGHT, at(9, 5));
    CHECK(!game_load(&g, &s));
    s = snake_of(ring, 4, LEFT, UP, at(1, 1));
    CHECK(!game_load(&g, &s));
    s = snake_of(ring, 4, LEFT, RIGHT, at(9, 5));
    CHECK(!game_load(&g, &s));
    /* Snakes that wander at random, half of them with one byte changed. */
    int fine = 0;
    for (int i = 0; i < 20000; i++) {
        memset(&s, 0, sizeof s);
        s.version = 1;
        s.length = (uint8_t)(2 + os_random() % 40);
        s.apple = NONE;
        s.cells[0] = (uint8_t)(os_random() % CELLS);
        for (int k = 1; k < s.length; k++) {
            int next = game_next(s.cells[k - 1], (int)(os_random() % 4));
            s.cells[k] = (uint8_t)(next == NONE ? s.cells[k - 1] : next);
        }
        s.tail_from = (uint8_t)(os_random() % 4);
        s.head_to = (uint8_t)(os_random() % 4);
        s.apple = (uint8_t)(os_random() % CELLS);
        if (i % 2)
            ((uint8_t *)&s)[os_random() % sizeof s] = (uint8_t)os_random();
        if (game_load(&g, &s)) {
            fine++;
            CHECK(whole(&g));
        }
    }
    printf("%d of 20000 random saves were whole snakes\n", fine);
}

/* --- Drawing only what changed --- */

static void put(const saved_t *game, uint16_t best)
{
    stage_forget();
    os_save("game", game, sizeof *game);
    os_save("best", &best, sizeof best);
}

/* Every cell taken but one, with the apple, and the head just before it. */
static saved_t last_apple(void)
{
    saved_t s = {1, CELLS - 1, 0, (uint8_t)at(1, 0), RIGHT, LEFT, MIDDLE, 0, CELLS - 4, 61, {0}};
    for (int i = 0, c = 0; i < CELLS - 1; i++, c = game_next(c, round_trip(c)))
        s.cells[i] = (uint8_t)c;
    return s;
}

static uint16_t screen[GFX_W * GFX_ROWS], fresh[GFX_W * GFX_ROWS];

/* The same moment drawn from nothing, as after opening the app. */
static bool same_as_whole(const snake_t *a, int64_t now)
{
    static snake_t copy;
    memcpy(&copy, a, sizeof copy);
    copy.drawn = false;
    gfx_surface_t s;
    memset(fresh, 0, sizeof fresh);
    gfx_surface_init(&s, fresh, GFX_W, GFX_ROWS, GFX_RGB565);
    app_snake.draw(&copy, &s, now);
    return !memcmp(screen, fresh, sizeof fresh);
}

static bool press(snake_t *a, unsigned code, int64_t now)
{
    return app_snake.key(a, &(os_key_t){(uint16_t)code, 0, OS_PRESS}, now);
}

/* Plays several games through the app like the system would, and after every frame compares the
 * screen with one drawn from nothing. */
static void drawing(void)
{
    static const unsigned keys[2][4] = {{OS_KEY_UP, OS_KEY_RIGHT, OS_KEY_DOWN, OS_KEY_LEFT},
                                        {'e', 'd', 's', 'a'}};
    stage_forget();
    stage_random(5);
    snake_t *a = calloc(1, app_snake.memory);
    gfx_surface_t s;
    gfx_surface_init(&s, screen, GFX_W, GFX_ROWS, GFX_RGB565);
    int64_t now = 0, next = 0, ended = 0;
    int frames = 0, wrong = 0, groups = 0, most = 0, games = 0, steps = -1, cells = 0,
        most_cells = 0, moving = 0;
    static look_t before[CELLS];
    app_snake.open(a, now);
    while (games < 4) {
        now += FRAME;
        const game_t *g = &a->game;
        bool pressed = false, playing = g->phase == PLAYING;
        if (g->phase == READY || (g->phase == PAUSED && os_random() % 20 == 0)) {
            pressed = press(a, keys[0][os_random() % 4], now);
        } else if (g->phase == PLAYING && g->steps != steps) {
            steps = g->steps;
            /* Now and then a careless move, so that games end. */
            int way = os_random() % 40 ? choose(g) : (int)(os_random() % 4);
            pressed = press(a, keys[os_random() % 2][way], now);
        } else if (g->phase == PLAYING && os_random() % 400 == 0) {
            pressed = press(a, ' ', now);
        } else if (g->phase == LOST || g->phase == WON) {
            ended = ended ? ended : now;
            if (now > ended + 700000) {
                pressed = press(a, OS_KEY_ENTER, now);
                ended = 0;
                games++;
            }
        }
        if (!pressed && now < next)
            continue;
        gfx_surface_clean(&s);
        memcpy(before, a->shown, sizeof before);
        next = app_snake.draw(a, &s, now);
        int changed = 0;
        for (int i = 0; i < CELLS; i++)
            changed += memcmp(&before[i], &a->shown[i], sizeof before[i]) != 0;
        if (playing && g->phase == PLAYING) {
            moving++;
            cells += changed;
            most_cells = changed > most_cells ? changed : most_cells;
        }
        if (s.dirty_x1 > s.dirty_x0) {
            int n = (s.dirty_x1 + 15) / 16 - s.dirty_x0 / 16;
            groups += n;
            most = n > most ? n : most;
        }
        frames++;
        wrong += !same_as_whole(a, now);
    }
    CHECK_EQ(wrong, 0);
    printf("%d frames, %d.%d groups of 16 columns sent per frame, %d at most\n", frames,
           groups / frames, groups * 10 / frames % 10, most);
    printf("While playing, %d.%d cells drawn per frame, %d at most\n", cells / moving,
           cells * 10 / moving % 10, most_cells);
    free(a);
}

/* The last apple, through the app: the field fills, then darkens. */
static void filling_drawn(void)
{
    saved_t full = last_apple();
    put(&full, 61);
    snake_t *a = calloc(1, app_snake.memory);
    gfx_surface_t s;
    gfx_surface_init(&s, screen, GFX_W, GFX_ROWS, GFX_RGB565);
    app_snake.open(a, 0);
    app_snake.draw(a, &s, 0);
    press(a, OS_KEY_ENTER, FRAME);
    int wrong = 0;
    for (int64_t now = FRAME; now < 1500000; now += FRAME) {
        app_snake.draw(a, &s, now);
        wrong += !same_as_whole(a, now);
    }
    CHECK_EQ(wrong, 0);
    CHECK_EQ(a->game.phase, WON);
    free(a);
}

/* --- On the stage, like a person --- */

/* The snake of the approved picture. */
static saved_t picture_snake(void)
{
    static const int way[] = {1, 1, 2, 1, 3, 1, 4, 1, 4,  2, 4,  3, 4,  4, 5,  4, 6,  4, 7,  4,
                              7, 3, 7, 2, 8, 2, 9, 2, 10, 2, 10, 3, 10, 4, 10, 5, 11, 5, 12, 5};
    saved_t s = snake_of(way, 20, LEFT, RIGHT, at(14, 5));
    s.score = 24;
    s.best_before = 61;
    return s;
}

static void screens(void)
{
    /* The first screen waits for an arrow. Other keys do nothing, Esc leaves. */
    stage_forget();
    stage_open(&app_snake);
    CHECK(stage_picture("ready"));
    stage_press('x', 0);
    stage_wait(1000);
    CHECK(stage_picture("ready"));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());

    /* The picture as it was designed, then gliding, eating, turning, and a turn for later. */
    saved_t design = picture_snake();
    put(&design, 61);
    stage_open(&app_snake);
    CHECK(stage_picture("paused"));
    stage_wait(500);
    stage_tone();
    stage_press(OS_KEY_RIGHT, 0);
    CHECK(stage_picture("design"));
    stage_wait(50);
    CHECK(stage_picture("glide"));
    stage_wait(170);
    CHECK_EQ(stage_tone(), 1760);
    CHECK(stage_picture("eaten"));
    stage_wait(250);
    CHECK(stage_picture("bulge"));
    stage_press(OS_KEY_UP, 0);
    stage_wait(60);
    CHECK(stage_picture("corner"));
    stage_wait(80);
    stage_press(OS_KEY_LEFT, 0);
    CHECK(stage_picture("glance"));

    /* Closing in the middle keeps the game, paused. */
    stage_close();
    stage_open(&app_snake);
    stage_wait(1000);
    CHECK_EQ(stage_drawn(), 1);
    stage_close();
    saved_t kept;
    CHECK_EQ(os_load("game", &kept, sizeof kept), sizeof kept);
    CHECK_EQ(kept.length, 21);
    CHECK_EQ(kept.cells[20], at(15, 5));
    CHECK_EQ(kept.score, 25);

    /* An apple straight ahead, the wall after it. */
    stage_forget();
    stage_open(&app_snake);
    stage_tone();
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(1460);
    CHECK_EQ(stage_tone(), 0);
    stage_wait(40);
    CHECK_EQ(stage_tone(), 1760);
    stage_wait(1300);
    CHECK_EQ(stage_tone(), 110);
    CHECK(stage_picture("stopped"));
    stage_wait(500);
    CHECK(stage_picture("new-best"));

    /* Enter plays again at once. Up and into the wall, with no apple. */
    stage_press(OS_KEY_ENTER, 0);
    stage_press('e', 0);
    stage_wait(2000);
    CHECK(stage_picture("lost"));
    stage_close();
    uint16_t best = 0;
    CHECK_EQ(os_load("best", &best, sizeof best), sizeof best);
    CHECK_EQ(best, 1);
    CHECK_EQ(os_load("game", &kept, sizeof kept), sizeof kept);
    CHECK_EQ(kept.version, 0);

    /* e s a d turn like the arrows, Space pauses, and the way back into the neck is ignored. */
    stage_forget();
    stage_open(&app_snake);
    stage_press('E', 0);
    stage_wait(300);
    stage_press('a', 0);
    stage_wait(330);
    stage_press('d', 0);
    stage_press('s', 0);
    stage_wait(200);
    stage_press(' ', 0);
    stage_wait(1000);
    CHECK(stage_picture("keys"));
    stage_close();
    CHECK_EQ(os_load("game", &kept, sizeof kept), sizeof kept);
    CHECK_EQ(kept.cells[kept.length - 1], at(3, 2));

    /* The last free cell. */
    saved_t full = last_apple();
    put(&full, 61);
    stage_open(&app_snake);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(400);
    CHECK_EQ(stage_tone(), 1320);
    stage_wait(500);
    CHECK(stage_picture("won"));
    stage_close();

    /* Saved values that are broken start a new game. */
    put(&design, 5000);
    os_save("game", &design, sizeof design - 1);
    stage_open(&app_snake);
    CHECK(stage_picture("ready"));
    stage_close();
    design.version = 2;
    put(&design, 0);
    stage_open(&app_snake);
    CHECK(stage_picture("ready"));
    stage_close();
}

static void polish(void)
{
    stage_language("pl");
    stage_forget();
    stage_open(&app_snake);
    CHECK(stage_picture("pl-ready"));
    stage_press(OS_KEY_UP, 0);
    stage_press(' ', 0);
    CHECK(stage_picture("pl-paused"));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(2000);
    CHECK(stage_picture("pl-lost"));
    stage_close();
}

/* Every text has room where it stands. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_START, OS_FONT_15_BOLD, 216, 0},
        {TEXT_PAUSED, OS_FONT_19_BOLD, 216, 0},
        {TEXT_RESUME, OS_FONT_12, 216, 0},
        {TEXT_WON, OS_FONT_15_BOLD, 216, 0},
        {TEXT_NEW_BEST, OS_FONT_15_BOLD, 216, 0},
        {TEXT_AGAIN, OS_FONT_12, 216, 0},
        {TEXT_SCORE, OS_FONT_12_BOLD, 60, 0}, /* In a half of the strip, after three digits. */
        {TEXT_BEST, OS_FONT_12_BOLD, 60, 0},
    };
    WORDS_FIT(places);
}

int main(void)
{
    rules();
    random_games();
    good_games();
    filling();
    drawing();
    filling_drawn();
    screens();
    polish();
    words();
    TEST_END();
}
