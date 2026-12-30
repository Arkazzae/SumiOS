/* Game Boy. The file list and the machine take turns using the large app block. */
#include "machine.h"
#include "../common/game_file.h"
#include "../common/cartridge.h"

enum { CARD = 0x222222, DIM = 0xbbbbbb, MUTED = 0x555555, GREEN = 0xa2e9ab };
enum { ROWS = 3, LIMIT = 1 + 512, RETRY_US = 2000000, FRAME_US = 16743 };
enum { LIST, LOADING, PLAY, PAUSED, SAVING, ERROR_SCREEN, SAVE_FAILED };
enum { RESUME, SOUND, LEAVE };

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
    seen_t seen;
    bool clipped, started, told, border, muted, no_audio;
    uint8_t held, tapped;
    int64_t next, paused, retry_sound, since;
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
    const char *dot = strrchr(name, '.');
    return name[0] != '.' && dot && lower(dot[1]) == 'g' && lower(dot[2]) == 'b' &&
           (!dot[3] || (lower(dot[3]) == 'c' && !dot[4]));
}

/* In a sorted list, Dawn.gb immediately precedes Dawn.gbc. Decide before
 * the console takes over the same block as the file list. */
static bool paired(const app_t *a)
{
    if (a->selected < 2)
        return false;
    game_t twin = a->games[a->selected];
    size_t last = strlen(twin.name) - 1;
    if (lower(twin.name[last]) != 'c')
        return false;
    twin.name[last] = 0;
    return compare(&twin, a->games + a->selected - 1) == 0;
}

static const char *read_error(os_error_t e)
{
    return e == OS_NO_CARD ? T(NO_CARD) : e == OS_NOT_FOUND || e == OS_OK ? NULL : T(READ_FAILED);
}

static void browse(app_t *a)
{
    machine_close(&a->machine);
    a->screen = LIST;
    a->selected = 0;
    a->count = 1;
    strcpy(a->games[0].name, GB_BUILTIN);
    a->games[0].size = 0;
    a->started = a->clipped = false;
    a->folder = os_folder_open("/gb");
    a->error = a->folder ? NULL : read_error(os_error());
    a->seen = a->folder ? UNSEEN : seen(a->error);
    a->since = 0;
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
    a->seen = seen(a->error);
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
    uint8_t muted = 0;
    os_load("muted", &muted, 1);
    a->muted = muted != 0;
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
    machine_sound(m, false);
    /* A system exit may arrive during a save. Always finish a writer before close. */
    bool playing = a->screen == PLAY || a->screen == PAUSED || a->screen == SAVE_FAILED;
    if ((playing || a->screen == SAVING) && (m->file || machine_save(m)))
        while (machine_transfer(m) == IO_MORE) {
        }
    machine_close(m);
}

static void advance_clock(app_t *a, int64_t now)
{
    if (a->paused && now > a->paused)
        gb_clock_pass(&a->machine.console->gb, (uint32_t)((now - a->paused) / 1000000));
    a->paused = 0;
}

static void play(app_t *a, int64_t now)
{
    advance_clock(a, now);
    machine_sound(&a->machine, !a->muted);
    a->no_audio = !a->muted && !a->machine.sound;
    a->retry_sound = now + 1000000;
    a->held = a->tapped = 0;
    a->border = true;
    a->screen = PLAY;
    a->next = now;
}

static void save_and_leave(app_t *a, int64_t now)
{
    if (!a->machine.save[0]) {
        browse(a);
        return;
    }
    advance_clock(a, now);
    a->screen = SAVING;
    a->started = false;
    a->option = 0;
}

static uint8_t button(unsigned code)
{
    switch (lower((int)code)) {
    case OS_KEY_UP: return GB_UP;
    case OS_KEY_DOWN: return GB_DOWN;
    case OS_KEY_LEFT: return GB_LEFT;
    case OS_KEY_RIGHT: return GB_RIGHT;
    case OS_KEY_ENTER: return GB_START;
    case OS_KEY_TAB: return GB_SELECT;
    case 'x': return GB_A;
    case 'z': return GB_B;
    default: return 0;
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
            machine_sound(&a->machine, false);
            a->paused = now;
            a->screen = PAUSED;
            a->option = RESUME;
        } else {
            uint8_t b = button(c);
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
        /* Flux Flip is ready even while a long directory is being read. */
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
            a->started = false;
        }
        break;
    case PAUSED:
        if (by)
            a->option = step(a->option, by, 3);
        if (!press)
            break;
        if (c == OS_KEY_ESC || (c == OS_KEY_ENTER && a->option == RESUME))
            play(a, now);
        else if (c == OS_KEY_ENTER && a->option == SOUND && !a->no_audio) {
            uint8_t muted = a->muted = !a->muted;
            os_save("muted", &muted, 1);
        } else if (c == OS_KEY_ENTER && a->option == LEAVE)
            save_and_leave(a, now);
        break;
    case SAVE_FAILED:
        if (by)
            a->option = step(a->option, by, 2);
        if (press && c == OS_KEY_ENTER) {
            if (a->option)
                browse(a);
            else
                save_and_leave(a, now);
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
    box(s, x, y, 15, 17, 2, col);
    fill(s, x + 3, y + 3, 9, 6, bg);
    for (int i = 0; i < 3; i++)
        fill(s, x + 4 + 3 * i, y + 13, 1, 4, bg);
}

static void big_cartridge(gfx_surface_t *s, int y, const char *name, bool file)
{
    enum { X = CART_X };
    box(s, X, y, 72, 86, 5, GREEN);
    fill(s, X + 65, y, 7, 10, 0);
    box(s, X + 8, y + 5, 50, 8, 4, 0x7ccb8c);
    box(s, X + 7, y + 18, 58, 47, 5, 0x247458);
    box(s, X + 9, y + 20, 54, 43, 3, 0xf4fbe9);
    cart_name(s, X + 13, y + 38, 48, 2, name, file, 0x17523d);
    tri(s, X + 28, y + 71, X + 44, y + 71, X + 36, y + 80, 0x247458);
}

static void title(gfx_surface_t *s, const char *name, int x, int y, int space, unsigned col)
{
    char text[OS_NAME_MAX + 1];
    strcpy(text, name);
    if (strcmp(name, GB_BUILTIN))
        *strrchr(text, '.') = 0;
    fit(x, y, text, RowB, col, space);
}

static void games(app_t *a, gfx_surface_t *s, int64_t now)
{
    clear(s, 0);
    L(12, 21, "Game Boy", Title, WHITE);
    char info[32];
    int count = a->folder ? 1 : a->count;
    if (count == 1)
        R(228, 20, "/gb", SmallB, GREEN);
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
        cartridge(s, 16, y + 6, focus ? 0x247458 : GREEN, focus ? WHITE : CARD);
        if (!i) {
            L(40, y + 20, GB_BUILTIN, RowB, focus ? 0 : WHITE);
            R(222, y + 19, T(BUILTIN), CaptionB, focus ? 0x247458 : GREEN);
            continue;
        }
        unsigned kb = g->size / 1024;
        const char *prefix = strrchr(g->name, '.')[3] ? "GBC  " : "";
        if (kb && kb % 1024 == 0)
            snprintf(info, sizeof info, "%s%u MB", prefix, kb / 1024);
        else
            snprintf(info, sizeof info, "%s%u KB", prefix, kb);
        title(s, g->name, 40, y + 20, 176 - width(info, Caption), focus ? 0 : WHITE);
        R(222, y + 19, info, Caption, focus ? MUTED : DIM);
    }
    if (count == 1)
        empty_places(s, a->seen, now < a->since + UNSAID, GREEN, 0x40624a);
}

static void menu(app_t *a, gfx_surface_t *s)
{
    clear(s, 0);
    bool failed = a->screen == SAVE_FAILED;
    if (failed)
        cart_unsaved(s, game_leaf(a->name), strcmp(a->name, GB_BUILTIN),
                     a->error ? a->error : T(SAVE_FAILED));
    else {
        title(s, game_leaf(a->name), 12, 21, 148, WHITE);
        R(228, 20, T(PAUSED), CaptionB, GREEN);
    }
    const char *options[] = {T(RESUME), T(SOUND), *a->machine.save ? T(SAVE_LEAVE) : T(LEAVE)};
    for (int i = 0; i < (failed ? 2 : 3); i++) {
        int y = (failed ? 62 : 31) + i * 35;
        bool focus = i == a->option;
        card(s, y, focus);
        const char *word = failed ? i ? T(DISCARD) : T(RETRY) : options[i];
        L(18, y + 20, word, RowB, focus ? 0 : WHITE);
        if (!failed && i == SOUND) {
            const char *status = a->no_audio ? T(UNAVAILABLE) : a->muted ? T(OFF) : T(ON);
            R(222, y + 19, status, Small, focus ? MUTED : DIM);
        }
    }
}

/* Controls stay outside the whole 150 x 135 picture. */
static void border(gfx_surface_t *s, uint16_t light)
{
    clear(s, 0);
    gfx_rect(s, LCD_X, 0, LCD_W, 135, (gfx_ink_t){light, 255});
    for (int i = 0; i < 2; i++) {
        int y = 28 + i * 53;
        circle(s, 22, y, 11, CARD);
        C(22, y + 5, i ? "Z" : "X", SmallB, WHITE);
        C(22, y + 28, i ? "B" : "A", CaptionB, GREEN);
        box(s, 198, y - 10, 39, 20, 6, CARD);
        C(217, y + 4, i ? "Tab" : "Enter", CaptionB, WHITE);
        C(217, y + 28, i ? "Select" : "Start", CaptionB, GREEN);
    }
    C(211, 130, "Esc", Caption, DIM);
    fill(s, 226, 121, 3, 9, DIM);
    fill(s, 231, 121, 3, 9, DIM);
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    app_t *a = app;
    machine_t *m = &a->machine;
    bool file = strcmp(a->name, GB_BUILTIN);
    if (a->screen == LIST) {
        if (!a->folder && a->count == 1 && now >= a->next) {
            seen_t last = a->seen;
            browse(a);
            if (a->folder)
                a->seen = last;
        }
        if (!a->since)
            a->since = now;
        if (a->folder)
            scan(a);
        games(a, s, now);
        a->next = now + RETRY_US;
        return a->folder ? now : a->count > 1 ? OS_NEVER : a->next;
    }
    if (a->screen == LOADING || a->screen == SAVING) {
        bool loading = a->screen == LOADING;
        if (!a->started) {
            cart_waits(s, game_leaf(a->name), file, NULL);
            a->started = true;
            a->told = false;
            a->since = now;
            return now;
        }
        if (!a->told && now >= a->since + UNSAID) {
            cart_waits(s, game_leaf(a->name), file, loading ? T(LOADING) : T(SAVING));
            a->told = true;
        }
        if (loading && !m->rom) {
            a->error = machine_open(m, a->name, paired(a));
            if (a->error) {
                machine_close(m);
                a->screen = ERROR_SCREEN;
                return now;
            }
        }
        if (!loading && !m->file && !machine_save(m)) {
            a->screen = SAVE_FAILED;
            return now;
        }
        transfer_t transfer = machine_transfer(m);
        if (transfer == IO_MORE)
            return now;
        if (transfer == IO_FAILED) {
            if (loading) {
                machine_close(m);
                a->error = T(BAD_SAVE);
            }
            a->screen = loading ? ERROR_SCREEN : SAVE_FAILED;
            return now;
        }
        if (!loading) {
            browse(a);
            return now;
        }
        if (*a->name != '/')
            os_save("last", a->name, strlen(a->name) + 1);
        play(a, now);
    }
    if (a->screen == PLAY) {
        if (a->border) {
            border(s, m->cart.color ? 0xffff : m->colour[0]);
            a->border = false;
        }
        if (!a->muted && !m->sound && now >= a->retry_sound) {
            machine_sound(m, true);
            a->no_audio = !m->sound;
            a->retry_sound = now + 1000000;
        }
        /* Display refresh is slightly slower than the console. Catch up by
         * at most one frame, never replay a long stall or sleep. */
        for (int i = 0; i < 2 && now >= a->next; i++) {
            if (!machine_frame(m, s, a->held | a->tapped)) {
                machine_sound(m, false);
                a->error = T(READ_FAILED);
                a->option = 0;
                a->screen = *m->save ? SAVE_FAILED : ERROR_SCREEN;
                return now;
            }
            a->tapped = 0;
            a->next += FRAME_US;
        }
        if (now >= a->next)
            a->next = now + FRAME_US;
        return a->next;
    }
    if (a->screen == ERROR_SCREEN)
        cart_refused(s, game_leaf(a->name), file, a->error, NULL, GREEN);
    else
        menu(a, s);
    return OS_NEVER;
}

const os_app_t app_gameboy = {SUMIOS_API, OS_LARGE(sizeof(app_t), OS_BLOCK_MAX),
                              open_app, close_app, key, draw};
