/* Records a game of Snake for the picture of the device, played by a few lines that go for the
 * apple but keep room to move.
 *
 *     snake FOR_MS SEED > frames
 *
 * writes what shell.c writes. The app and its rules are the ones of apps/snake. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stage/stage.h"

#include "../../apps/snake/snake.h"

extern const os_app_t app_snake;

enum { FRAME = 40, W = 240, H = 135 };

static const game_t *game; /* In the memory of the open app. */

static void open(void *app, int64_t now)
{
    app_snake.open(app, now);
    game = &((snake_t *)app)->game;
}

static int room_from(const game_t *g, int start)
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

static int choose(const game_t *g)
{
    int best = g->cell[g->head] & 3, most = -1000000, from = g->cell[g->head] >> 2 & 3;
    for (int way = 0; way < 4; way++) {
        int next = game_next(g->head, way);
        if (way == from || next == NONE || (g->cell[next] && next != g->tail))
            continue;
        int room = room_from(g, next);
        int score = (room >= g->length ? 1000 : room * 10) - abs(next % COLS - g->apple % COLS) -
                    abs(next / COLS - g->apple / COLS);
        /* Straight on when it is as good, as a person would. */
        score = 2 * score + (way == (from ^ 2));
        if (score > most) {
            most = score;
            best = way;
        }
    }
    return best;
}

int main(int argc, char **argv)
{
    static const uint16_t codes[4] = {OS_KEY_UP, OS_KEY_RIGHT, OS_KEY_DOWN, OS_KEY_LEFT};
    if (argc != 3)
        return 2;
    int lasts = atoi(argv[1]);
    uint16_t best = 61;
    stage_id("snake");
    stage_forget();
    stage_random((uint32_t)atoi(argv[2]));
    os_save("best", &best, sizeof best);
    os_app_t app = app_snake;
    app.open = open;
    stage_open(&app);
    int64_t start = stage_now();
    int32_t steps = -1;
    int way = RIGHT;
    for (int t = 0; t < lasts; t += FRAME) {
        while (stage_run(start + t * 1000LL) < start + t * 1000LL)
            ;
        if (t == 400) {
            stage_key(OS_KEY_RIGHT, 0, OS_PRESS);
            stage_key(OS_KEY_RIGHT, 0, OS_RELEASE);
            fprintf(stderr, "%d %d\n", t, OS_KEY_RIGHT);
        } else if (game->phase == PLAYING && game->steps != steps) {
            steps = game->steps;
            int to = choose(game);
            if (to != way) {
                way = to;
                stage_key(codes[way], 0, OS_PRESS);
                stage_key(codes[way], 0, OS_RELEASE);
                fprintf(stderr, "%d %d\n", t, codes[way]);
            }
        }
        const uint16_t *pixels = stage_pixels();
        if (!pixels || game->phase == LOST)
            return 1;
        fwrite(pixels, 2, W * H, stdout);
    }
    fprintf(stderr, "score %d\n", game->score);
    stage_close();
    return 0;
}
