#include <string.h>

#include "stage/stage.h"
#include "test.h"
#include "words.h"

#include "2048.h"

extern const os_app_t app_slide2048;

static game_t board(const uint8_t cells[CELLS])
{
    game_t g = {.phase = PLAYING};
    memcpy(g.cell, cells, CELLS);
    return g;
}

/* Two equal tiles merge once in a move, from the edge the tiles go to. */
static void rules(void)
{
    game_t g = board((uint8_t[CELLS]){1, 1, 1, 1, 2, 1, 1, 0, 0, 0, 0, 3, 1, 1, 1, 0});
    CHECK(game_move(&g, LEFT) == (MOVED | MERGED));
    CHECK(g.cell[0] == 2 && g.cell[1] == 2);
    CHECK(g.cell[4] == 2 && g.cell[5] == 2);
    CHECK(g.cell[8] == 3);
    CHECK(g.cell[12] == 2 && g.cell[13] == 1);
    CHECK(g.score == 16);

    g = board((uint8_t[CELLS]){1, 1, 1});
    game_move(&g, RIGHT);
    CHECK(g.cell[3] == 2 && g.cell[2] == 1);

    g = board((uint8_t[CELLS]){1, 0, 0, 0, 1, 0, 0, 0, 1});
    game_move(&g, DOWN);
    CHECK(g.cell[12] == 2 && g.cell[8] == 1);
    g = board((uint8_t[CELLS]){1, 0, 0, 0, 1, 0, 0, 0, 1});
    game_move(&g, UP);
    CHECK(g.cell[0] == 2 && g.cell[4] == 1);

    /* Nothing moves, so no tile is added. */
    g = board((uint8_t[CELLS]){1, 2, 3});
    game_t before = g;
    CHECK(!game_move(&g, LEFT) && !memcmp(&g, &before, sizeof g));

    g = board((uint8_t[CELLS]){10, 10});
    CHECK(game_move(&g, LEFT) == (MOVED | MERGED | REACHED));
    CHECK(g.phase == WON && g.score == 2048 && !game_move(&g, RIGHT));

    /* The new tile takes the last cell and leaves no move. */
    g = board((uint8_t[CELLS]){3, 4, 5, 6, 4, 5, 6, 7, 5, 6, 7, 8, 0, 7, 8, 9});
    CHECK(game_move(&g, LEFT) == (MOVED | STUCK) && g.phase == LOST);
}

static void saving(void)
{
    game_t g = board((uint8_t[CELLS]){1, 0, 0, 0, 10}), back = {0};
    saved_t saved;
    g.score = 300;
    game_save(&g, &saved);
    CHECK(game_load(&back, &saved));
    CHECK(back.phase == PAUSED && back.score == 300 && !memcmp(back.cell, g.cell, CELLS));

    saved_t bad = saved;
    bad.version++;
    CHECK(!game_load(&back, &bad));
    bad = saved;
    bad.cells[3] = MAX_SAVED_EXP + 1;
    CHECK(!game_load(&back, &bad));
    bad = saved;
    memset(bad.cells, 0, sizeof bad.cells);
    CHECK(!game_load(&back, &bad));
}

/* A saved game to come back to. */
static void leave(const uint8_t cells[CELLS], uint32_t score, uint32_t best)
{
    game_t g = board(cells);
    saved_t saved;
    g.score = score;
    game_save(&g, &saved);
    saved.best_before = best;
    stage_forget();
    os_save("best", &best, sizeof best);
    os_save("game", &saved, sizeof saved);
}

static const uint8_t near_win[CELLS] = {1, 2, 3, 4, 8, 7, 6, 5, 9, 10, 10, 0, 1};
static const uint8_t near_end[CELLS] = {3, 4, 5, 6, 4, 5, 6, 7, 5, 6, 7, 8, 0, 7, 8, 9};

/* The first key of a slide also resumes the paused game. */
static void screens(const char *lang, const char *paused, const char *won, const char *lost)
{
    stage_language(lang);
    leave(near_win, 18204, 19000);
    stage_random(7);
    stage_open(&app_slide2048);
    CHECK(stage_picture(paused));
    stage_press(OS_KEY_LEFT, 0);
    CHECK(stage_tone() == 1320);
    CHECK(stage_picture(won));
    stage_close();

    leave(near_end, 9000, 12000);
    stage_random(7);
    stage_open(&app_slide2048);
    stage_press('a', 0);
    CHECK(stage_tone() == 110);
    CHECK(stage_picture(lost));
    stage_close();
}

static void playing(void)
{
    uint32_t best = 0;
    saved_t saved;

    stage_language("en");
    leave(near_win, 18204, 19000);
    stage_random(7);
    stage_open(&app_slide2048);
    stage_press(' ', 0);
    CHECK(stage_picture("board"));
    stage_press(OS_KEY_DOWN, 0);
    stage_close();
    CHECK(os_load("game", &saved, sizeof saved) == sizeof saved && saved.version == 1);

    /* A finished game is not kept, its record is. */
    stage_open(&app_slide2048);
    stage_press('r', 0);
    CHECK(stage_picture("new"));
    stage_close();
    leave(near_win, 18204, 100);
    stage_open(&app_slide2048);
    stage_press(OS_KEY_LEFT, 0);
    stage_close();
    CHECK(os_load("best", &best, sizeof best) == sizeof best && best == 18204 + 2048);
    CHECK(os_load("game", &saved, sizeof saved) == sizeof saved && saved.version == 0);
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_PAUSED, OS_FONT_12_BOLD, 113, 0},
        {TEXT_WON, OS_FONT_12_BOLD, 113, 0},
        {TEXT_GAME_OVER, OS_FONT_12_BOLD, 113, 0},
        {TEXT_NEW_BEST, OS_FONT_12_BOLD, 113, 0},
        {TEXT_RESUME, OS_FONT_12, 113, 0},
        {TEXT_AGAIN, OS_FONT_12, 113, 0},
        {TEXT_SCORE, OS_FONT_12_BOLD, 91, 0},
        {TEXT_BEST, OS_FONT_12_BOLD, 91, 0},
        {TEXT_PAUSE_HINT, OS_FONT_12, 99, 0},
        {TEXT_RESTART_HINT, OS_FONT_12, 99, 0},
    };
    WORDS_FIT(places);
}

int main(void)
{
    rules();
    saving();
    playing();
    screens("en", "paused", "won", "lost");
    screens("pl", "paused-pl", "won-pl", "lost-pl");
    screens("es", "paused-es", "won-es", "lost-es");
    screens("de", "paused-de", "won-de", "lost-de");
    screens("fr", "paused-fr", "won-fr", "lost-fr");
    screens("ru", "paused-ru", "won-ru", "lost-ru");
    words();
    TEST_END();
}
