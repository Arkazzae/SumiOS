/* GBA. The file list and the machine take turns using the large app block. */
#include "../common/ui.h"
#include "machine.h"
#include "../common/game_file.h"

enum { CARD = 0x222222, DIM = 0xbbbbbb, MUTED = 0x555555, ACCENT = 0x66e9e9 };
enum { ROWS = 3, LIMIT = 513, RETRY_US = 2000000 };
enum { LIST, LOADING, PLAY, PAUSED, SAVING, ERROR_SCREEN, SAVE_FAILED };
enum { RESUME, SKIP, LEAVE };

typedef struct {
    char name[OS_NAME_MAX + 1];
    uint32_t size;
} game_t;

typedef struct {
    machine_t machine;
    game_t *games;
    os_folder_t *folder;
    int count, selected, screen, option;
    char name[OS_PATH_MAX + 1];
    const char *error;
    bool clipped, started, opened, border, all_frames;
    uint16_t held, tapped;
    uint32_t shown;
    int64_t next;
} app_t;
_Static_assert(sizeof(app_t) <= OS_STATE_MAX, "state beside the block");
_Static_assert(LIMIT * sizeof(game_t) <= OS_BLOCK_MAX, "file list fits the block");

static int compare(const void *left, const void *right)
{
    const char *a = ((const game_t *)left)->name, *b = ((const game_t *)right)->name;
    const char *end_a = a + strlen(a), *end_b = b + strlen(b);
    while (a < end_a && b < end_b) {
        uint32_t x = folded(gfx_utf8(&a, end_a)), y = folded(gfx_utf8(&b, end_b));
        if (x != y)
            return x > y ? 1 : -1;
    }
    return (a < end_a) - (b < end_b);
}

static bool game_name(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && name[0] != '.' && name[n - 4] == '.' && lower(name[n - 3]) == 'g' &&
           lower(name[n - 2]) == 'b' && lower(name[n - 1]) == 'a';
}

static const char *read_error(os_error_t e)
{
    return e == OS_NO_CARD ? T(NO_CARD) : e == OS_NOT_FOUND || e == OS_OK ? NULL : T(READ_FAILED);
}

static void browse(app_t *a)
{
    gba_close(&a->machine);
    a->screen = LIST;
    a->selected = 0;
    a->count = 1;
    strcpy(a->games[0].name, GBA_BUILTIN);
    a->games[0].size = 0;
    a->started = a->clipped = false;
    a->folder = os_folder_open("/gba");
    a->error = a->folder ? NULL : read_error(os_error());
}

static void scan(app_t *a)
{
    for (int i = 0;; i++) {
        if (i == 32)
            return;
        os_entry_t e;
        if (!os_folder_next(a->folder, &e)) {
            a->error = read_error(os_error());
            break;
        }
        if (e.folder || !game_name(e.name))
            continue;
        if (a->count == LIMIT) {
            a->clipped = true;
            break;
        }
        game_t *game = &a->games[a->count++];
        strcpy(game->name, e.name);
        game->size = e.size;
    }
    os_folder_close(a->folder);
    a->folder = NULL;
    if (a->error)
        a->count = 1;
    qsort(a->games + 1, a->count - 1, sizeof(game_t), compare);
    for (int i = 0; i < a->count; i++)
        if (!strcmp(a->name, a->games[i].name))
            a->selected = i;
}

static void open_app(void *app, int64_t now)
{
    app_t *a = app;
    (void)now;
    a->games = os_memory(NULL);
    uint8_t all_frames = 0;
    os_load("all_frames", &all_frames, 1);
    a->all_frames = all_frames != 0;
    if (game_given(a->name))
        a->screen = LOADING;
    else
        browse(a);
}

static void close_app(void *app)
{
    app_t *a = app;
    if (a->folder)
        os_folder_close(a->folder);
    machine_t *m = &a->machine;
    if (a->screen == PLAY || a->screen == PAUSED || a->screen == SAVE_FAILED || a->screen == SAVING)
        gba_save(m);
    gba_close(m);
}

static void play(app_t *a, int64_t now)
{
    a->held = a->tapped = 0;
    a->shown = a->machine.frames;
    a->border = true;
    a->screen = PLAY;
    a->next = now;
}

static void save_and_leave(app_t *a)
{
    if (!a->machine.save[0] || !a->machine.gba->dirty) {
        browse(a);
        return;
    }
    a->screen = SAVING;
    a->started = false;
    a->option = 0;
}

static uint16_t button(unsigned code)
{
    switch (lower((int)code)) {
    case OS_KEY_UP:
        return GBA_UP;
    case OS_KEY_DOWN:
        return GBA_DOWN;
    case OS_KEY_LEFT:
        return GBA_LEFT;
    case OS_KEY_RIGHT:
        return GBA_RIGHT;
    case OS_KEY_ENTER:
        return GBA_START;
    case OS_KEY_TAB:
        return GBA_SELECT;
    case 'q':
        return GBA_L;
    case 'w':
        return GBA_R;
    case 'x':
        return GBA_A;
    case 'z':
        return GBA_B;
    default:
        return 0;
    }
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    app_t *a = app;
    unsigned c = k->code;
    bool press = k->kind == OS_PRESS;
    int by = arrow(c);
    if (a->screen == PLAY) {
        if (press && c == OS_KEY_ESC) {
            a->screen = PAUSED;
            a->option = RESUME;
        } else {
            uint16_t b = button(c);
            if (press) {
                a->held |= b;
                a->tapped |= b; /* Press and release may both arrive before the next frame. */
            } else if (k->kind == OS_RELEASE)
                a->held &= ~b;
        }
        return true;
    }
    if (k->kind == OS_RELEASE)
        return true;
    switch (a->screen) {
    case LIST:
        if (c == OS_KEY_ESC)
            return false;
        /* The built-in cartridge is ready even while a long directory is scanned. */
        if (a->folder) {
            if (!press || c != OS_KEY_ENTER)
                return true;
            os_folder_close(a->folder);
            a->folder = NULL;
        }
        if (press && c == OS_KEY_TAB)
            browse(a);
        else if (by) {
            int move = c == OS_KEY_LEFT || c == OS_KEY_RIGHT ? ROWS : 1;
            int to = a->selected + by * move;
            a->selected = to < 0 ? 0 : to >= a->count ? a->count - 1 : to;
        } else if (press && c == OS_KEY_ENTER) {
            strcpy(a->name, a->games[a->selected].name);
            a->screen = LOADING;
            a->started = a->opened = false;
        }
        break;
    case PAUSED:
        if (by)
            a->option = step(a->option, by, 3);
        if (!press)
            break;
        if (c == OS_KEY_ESC || (c == OS_KEY_ENTER && a->option == RESUME))
            play(a, now);
        else if (c == OS_KEY_ENTER && a->option == SKIP) {
            uint8_t all_frames = a->all_frames = !a->all_frames;
            os_save("all_frames", &all_frames, 1);
        } else if (c == OS_KEY_ENTER && a->option == LEAVE)
            save_and_leave(a);
        break;
    case SAVE_FAILED:
        if (by)
            a->option = step(a->option, by, 2);
        if (press && c == OS_KEY_ENTER) {
            if (a->option)
                browse(a);
            else
                save_and_leave(a);
        }
        break;
    case ERROR_SCREEN:
    case LOADING:
        if (press && c == OS_KEY_ESC && *a->name == '/')
            return false;
        if (press && (c == OS_KEY_ESC || (c == OS_KEY_ENTER && a->screen == ERROR_SCREEN)))
            browse(a);
        break;
    }
    return true;
}

static void card(gfx_surface_t *s, int y, bool focus)
{
    if (focus)
        box(s, 4, y - 1, 232, 32, 9, WHITE);
    else
        box(s, 8, y, 224, 30, 9, CARD);
}

static void cartridge(gfx_surface_t *s, int x, int y, unsigned col, unsigned bg)
{
    box(s, x, y, 16, 17, 2, col);
    fill(s, x + 3, y + 2, 8, 8, bg);
    fill(s, x + 12, y, 1, 10, bg);
    fill(s, x + 3, y + 13, 10, 4, bg);
}

static void title(gfx_surface_t *s, const char *name, int x, int y, int space, unsigned col)
{
    char text[OS_NAME_MAX + 1];
    strcpy(text, name);
    if (strcmp(name, GBA_BUILTIN))
        text[strlen(text) - 4] = 0;
    fit(x, y, text, RowB, col, space);
}

static void games(app_t *a, gfx_surface_t *s)
{
    clear(s, 0);
    L(12, 21, "GBA", Title, WHITE);
    char info[32];
    int count = a->folder ? 1 : a->count;
    if (count == 1)
        R(228, 20, "/gba", SmallB, ACCENT);
    else {
        snprintf(info, sizeof info, "%d / %d%s", a->selected + 1, count, a->clipped ? "+" : "");
        R(228, 20, info, CaptionB, DIM);
    }
    int top = first_row(a->selected, count, ROWS);
    for (int i = top; i < top + ROWS && i < count; i++) {
        const game_t *g = &a->games[i];
        bool focus = i == a->selected;
        int y = 31 + 35 * (i - top);
        card(s, y, focus);
        cartridge(s, 16, y + 6, focus ? 0x6341aa : ACCENT, focus ? WHITE : CARD);
        if (i == 0) {
            L(40, y + 20, GBA_BUILTIN, RowB, focus ? 0 : WHITE);
            R(222, y + 19, T(BUILTIN), CaptionB, focus ? 0x6341aa : ACCENT);
        } else {
            snprintf(info, sizeof info, "%u %s",
                     (unsigned)(g->size / 1024 + !!(g->size % 1024)), T(KB));
            title(s, g->name, 40, y + 20, 176 - width(info, Caption), focus ? 0 : WHITE);
            R(222, y + 19, info, Caption, focus ? MUTED : DIM);
        }
    }
    if (a->folder)
        C(120, 99, T(READING), Row, DIM);
    else if (count == 1) {
        C(120, 83, a->error ? a->error : T(EMPTY), SmallB, WHITE);
        C(120, 101, T(PUT_GAMES), Caption, DIM);
        box(s, 57, 108, 126, 23, 8, CARD);
        C(120, 124, T(REFRESH), CaptionB, WHITE);
    }
}

static void menu(app_t *a, gfx_surface_t *s)
{
    clear(s, 0);
    bool failed = a->screen == SAVE_FAILED;
    if (failed) {
        /* When a game has stopped, say why above the save that failed after it. */
        if (a->error)
            C(120, 19, a->error, SmallB, ACCENT);
        C(120, a->error ? 39 : 32, T(SAVE_FAILED), RowB, WHITE);
    } else {
        title(s, game_leaf(a->name), 12, 21, 148, WHITE);
        R(228, 20, T(PAUSED), CaptionB, ACCENT);
    }
    const char *options[] = {T(RESUME), T(SKIP),
                             *a->machine.save && a->machine.gba->dirty ? T(SAVE_LEAVE) : T(LEAVE)};
    for (int i = 0; i < (failed ? 2 : 3); i++) {
        int y = (failed ? 50 : 31) + i * 35;
        bool focus = i == a->option;
        card(s, y, focus);
        const char *word = failed ? i ? T(DISCARD) : T(RETRY) : options[i];
        L(18, y + 20, word, RowB, focus ? 0 : WHITE);
        if (!failed && i == SKIP) {
            const char *status = a->all_frames ? T(OFF) : T(AUTO);
            R(222, y + 19, status, Small, focus ? MUTED : DIM);
        }
    }
}

/* Controls stay outside the 3:2 picture. */
static void border(gfx_surface_t *s)
{
    clear(s, 0);
    static const char *const keys[] = {"Q", "Z", "W", "X"};
    static const char *const pad[] = {"L", "B", "R", "A"};
    for (int i = 0; i < 4; i++) {
        int x = i < 2 ? 9 : 231, y = 33 + (i % 2) * 62;
        box(s, x - 8, y - 10, 16, 18, 5, CARD);
        C(x, y + 3, keys[i], CaptionB, WHITE);
        C(x, y + 21, pad[i], CaptionB, ACCENT);
    }
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    app_t *a = app;
    machine_t *m = &a->machine;
    if (a->screen != PLAY || a->border)
        os_frame_acquire();
    if (a->screen == LIST) {
        if (a->folder)
            scan(a);
        else if (a->count == 1 && now >= a->next) {
            browse(a);
            if (a->folder)
                scan(a);
        }
        games(a, s);
        a->next = now + RETRY_US;
        return a->folder ? now : a->count > 1 ? OS_NEVER : a->next;
    }
    if (a->screen == LOADING || a->screen == SAVING) {
        bool loading = a->screen == LOADING;
        if (!a->started) {
            message(s, 0, WHITE, loading ? T(LOADING) : T(SAVING), NULL);
            a->started = true;
            return now;
        }
        if (!loading) {
            if (gba_save(m))
                browse(a);
            else
                a->screen = SAVE_FAILED;
            return now;
        }
        a->error = a->opened ? gba_load(m) : gba_open(m, a->name);
        a->opened = true;
        if (a->error) {
            gba_close(m);
            a->screen = ERROR_SCREEN;
            return now;
        }
        if (!m->ready)
            return now;
        if (*a->name != '/')
            os_save("last", a->name, strlen(a->name) + 1);
        play(a, now);
    }
    if (a->screen == PLAY) {
        if (a->border) {
            border(s);
            a->border = false;
        }
        int period = 16743;
        /* In Auto return to the keyboard between individual machine frames.
         * A frame without video never acquires the LCD surface. */
        int limit = a->all_frames ? 2 : 1;
        for (int i = 0; i < limit && now >= a->next; i++) {
            bool optional = !a->all_frames && m->frames - a->shown < 4;
            bool skip = optional && now >= a->next + period;
            m->gba->video_ready = optional ? os_frame_ready : NULL;
            a->error = gba_play(m, skip ? NULL : s, a->held | a->tapped);
            if (a->error) {
                /* Keep what the game has saved so far. */
                if (gba_save(m)) {
                    gba_close(m);
                    a->screen = ERROR_SCREEN;
                } else {
                    a->screen = SAVE_FAILED;
                    a->option = 0;
                }
                return now;
            }
            if (m->drawn)
                a->shown = m->frames;
            a->tapped = 0;
            a->next += period;
        }
        /* A short card stall should not throw away the machine's clock.
         * Keep at most a quarter second in Auto. */
        if (now >= a->next) {
            if (a->all_frames)
                a->next = now + period;
            else if (now - a->next > 15 * period)
                a->next = now - 15 * period;
        }
        return a->next > now ? a->next : now + 1;
    }
    if (a->screen == ERROR_SCREEN)
        message(s, 0, WHITE, a->error, T(BACK));
    else
        menu(a, s);
    return OS_NEVER;
}

const os_app_t app_gba = {
    SUMIOS_API, OS_LARGE(sizeof(app_t), OS_BLOCK_MAX), open_app, close_app, key, draw};
