/* Shared browser, cartridge cache, scaling and pause menu for SMS/GG and PC Engine.
 * Included once by each app after its machine-specific bindings. */
#pragma once
#include "game_file.h"

enum { PAGE = 8192, SLOTS = 24, MAX_MISSES = 24, LCD_W = 180, KEPT = 352 };
typedef struct {
    console_t *core;
    os_file_t *rom;
    char save[OS_PATH_MAX + 1];
    unsigned offset, slots, misses, clock;
    uint16_t bank[SLOTS];
    unsigned age[SLOTS];
    uint8_t *cache;
    gfx_surface_t *surface;
    unsigned width, row;
    uint16_t index[LCD_W], previous[LCD_W]; /* previous: the line in kept, scaled */
    uint8_t weight[LCD_W], first[KEPT / 8 + 1];
    uint32_t kept[KEPT / 2];
    bool known; /* previous was made from kept */
    int16_t pcm[256];
    bool sound;
} machine_t;
_Static_assert(sizeof(console_t) + 8 * PAGE <= OS_BLOCK_MAX,
               "core leaves room for cartridge pages");
/* A bit in the number of a page that TURN() has to go over once it is read. */
#ifndef TURNED
#define TURNED 0
#define TURN(data) (void)(data)
#endif

static const uint8_t *page(void *user, unsigned bank)
{
    machine_t *m = user;
    if (!m->rom)
        return bank < sizeof(builtin_rom) / PAGE ? builtin_rom + bank * PAGE : NULL;
    unsigned slot = 0;
    for (unsigned i = 0; i < m->slots; i++) {
        if (m->age[i] && m->bank[i] == bank) {
            slot = i;
            break;
        }
        if (m->age[i] < m->age[slot])
            slot = i;
    }
    uint8_t *data = m->cache + slot * PAGE;
    if (!m->age[slot] || m->bank[slot] != bank) {
        if (++m->misses > MAX_MISSES || !os_seek(m->rom, (bank & ~TURNED) * PAGE + m->offset) ||
            os_read(m->rom, data, PAGE) != PAGE)
            return NULL;
        if (bank & TURNED)
            TURN(data);
        m->bank[slot] = bank;
    }
    m->age[slot] = ++m->clock;
    return data;
}
static const char *load_game(machine_t *m, const char *name)
{
    memset(m, 0, sizeof *m);
    size_t bytes;
    m->core = os_memory(&bytes);
    if (bytes < sizeof(console_t) + PAGE)
        return T(NO_RAM);
    m->cache = (uint8_t *)(m->core + 1);
    m->slots = (bytes - sizeof(console_t)) / PAGE;
    if (m->slots > SLOTS)
        m->slots = SLOTS;
    char path[OS_PATH_MAX + 1];
    unsigned size = sizeof builtin_rom;
    if (strcmp(name, DEMO)) {
        game_path(path, FOLDER, name);
        os_entry_t e;
        if (!os_look(path, &e) || e.folder)
            return T(READ_FAILED);
        if (e.size > MAX_ROM + 512)
            return T(TOO_LARGE);
        m->offset = e.size % PAGE;
        if (m->offset && m->offset != 512)
            return T(BAD_ROM);
        size = e.size - m->offset;
        m->rom = os_open(path, OS_READ);
        if (!m->rom)
            return T(READ_FAILED);
    }
    console_t *s = m->core;
    if (!boot_game(s, m, page, size, game_leaf(name)))
        return s->error ? T(READ_FAILED) : T(BAD_ROM);
    if (!m->rom || !has_save(s))
        return NULL;
    if (!game_save_path(m->save, path, false, ".sav"))
        return T(BAD_SAVE);
    os_entry_t e;
    if (!os_look(m->save, &e))
        return os_error() == OS_NOT_FOUND ? NULL : T(READ_FAILED);
    if (e.folder || e.size != sizeof s->save)
        return T(BAD_SAVE);
    os_file_t *file = os_open(m->save, OS_READ);
    if (!file)
        return T(BAD_SAVE);
    size_t n = os_read(file, s->save, sizeof s->save);
    return os_close(file) && n == sizeof s->save ? NULL : T(BAD_SAVE);
}
static bool save_game(machine_t *m)
{
    if (!m->rom || !*m->save || !m->core->dirty)
        return true;
    if (!os_seek(m->rom, 0))
        return false;
    os_file_t *f = os_open(m->save, OS_WRITE);
    if (!f)
        return false;
    bool ok = os_write(f, m->core->save, sizeof m->core->save);
    if (!os_close(f) || !ok)
        return false;
    m->core->dirty = false;
    return true;
}
static void sound_off(machine_t *m)
{
    if (m->sound)
        os_voice(OS_VOICE_OFF);
    m->sound = false;
}
static void close_game(machine_t *m)
{
    sound_off(m);
    if (m->rom)
        os_close(m->rom);
    m->rom = NULL;
}
/* Interpolate RGB565 channels in parallel with five spare bits between them. */
static uint32_t expand(unsigned c)
{
    return (c & 0xf81f) | ((c & 0x7e0) << 16);
}
static uint32_t mix(uint32_t a, uint32_t b, unsigned w)
{
    return (((a << 5) + (b - a) * w) >> 5) & 0x07e0f81fu;
}
/* Most neighbours in a game have the same colour. */
static uint16_t blend(unsigned a, unsigned b, unsigned w)
{
    if (a == b)
        return a;
    uint32_t c = mix(expand(a), expand(b), w);
    return c | (c >> 16);
}
/* Where a row of the screen lies between two lines, in 32nds. */
static unsigned place(unsigned row, unsigned h)
{
    unsigned a = (row * 32 + 16) * h / 135;
    return a > 16 ? a - 16 : 0;
}
static void columns(machine_t *m, unsigned w)
{
    unsigned width = lcd_width(m->core);
    m->width = w;
    m->known = false;
    for (unsigned x = 0; x < width; x++) {
        unsigned a = (x * 32 + 16) * w / width;
        a = a > 16 ? a - 16 : 0;
        /* The last dot has no neighbour: take all of it as the right one of a pair. */
        bool edge = (a >> 5) + 1 >= w;
        m->index[x] = edge ? w - 2 : a >> 5;
        m->weight[x] = edge ? 32 : a & 31;
        if (w <= KEPT) /* every eight dots give at least one column then */
            m->first[m->index[x] / 8 + 1] = x + 1;
    }
}
static void dots(machine_t *m, const uint16_t *pixels, unsigned x, unsigned end, uint16_t *out,
                 unsigned by, bool keep)
{
    for (; x < end; x++) {
        const uint16_t *at = pixels + m->index[x];
        unsigned c = blend(at[0], at[1], m->weight[x]);
        if (out)
            out[x] = blend(m->previous[x], c, by);
        if (keep)
            m->previous[x] = c;
    }
}
/* One line into a row of the screen, into previous, or both. Eight dots that equal the
 * kept line need no scaling. */
static void line_to_row(machine_t *m, const uint16_t *pixels, uint16_t *out, unsigned by, bool keep)
{
    if (m->width > KEPT || ((uintptr_t)pixels & 3)) {
        dots(m, pixels, 0, lcd_width(m->core), out, by, keep);
        m->known = m->known && !keep;
        return;
    }
    typedef uint32_t __attribute__((may_alias)) pair_t;
    const pair_t *in = (const pair_t *)pixels;
    uint32_t *kept = m->kept, all = !m->known, next = in[0] ^ kept[0];
    unsigned blocks = m->width / 8;
    for (unsigned b = 0; b < blocks; b++, in += 4, kept += 4) {
        unsigned x = m->first[b], end = m->first[b + 1];
        uint32_t changed = all | next | (in[1] ^ kept[1]) | (in[2] ^ kept[2]) | (in[3] ^ kept[3]);
        /* The last dot is mixed with the first one of the next block. */
        next = b + 1 < blocks ? in[4] ^ kept[4] : 0;
        if (changed | next) {
            dots(m, pixels, x, end, out, by, keep);
            if (keep)
                for (unsigned i = 0; i < 4; i++)
                    kept[i] = in[i];
        } else if (out) {
            for (; x < end; x++)
                out[x] = m->previous[x];
        }
    }
    m->known |= keep;
}
static void scanline(void *user, unsigned y, unsigned w, unsigned h, const uint16_t *pixels)
{
    machine_t *m = user;
    if (m->width != w)
        columns(m, w);
    bool last = y + 1 == h, keep = false;
    while (m->row < 135 && !keep) {
        unsigned a = place(m->row, h), top = a >> 5;
        if (y < top)
            return;
        uint16_t *out = NULL;
        if (y > top || last) {
            out = (uint16_t *)((uint8_t *)m->surface->pixels + m->row * m->surface->stride) +
                  (240 - lcd_width(m->core)) / 2;
            m->row++;
        }
        /* The next row may begin with the line that ends this one. */
        keep = !last && place(m->row, h) >> 5 == y;
        line_to_row(m, pixels, out, y == top ? 32 : a & 31, keep);
    }
}
static const char *play_frame(machine_t *m, gfx_surface_t *screen, uint16_t buttons)
{
    m->misses = 0;
    m->row = 0;
    m->surface = screen;
    FRAME(m->core, buttons, screen ? scanline : NULL, m->pcm);
    m->surface = NULL;
    if (m->core->error)
        return m->misses > MAX_MISSES ? T(CACHE) : T(READ_FAILED);
    if (m->sound && !os_replay(m->pcm, m->core->samples))
        m->sound = os_voice(OS_SPEAKER);
    if (screen) {
        unsigned x = (240 - lcd_width(m->core)) / 2;
        gfx_surface_dirty(screen, x, 240 - x);
    }
    return NULL;
}

enum { CARD = 0x222222, DIM = 0xbbbbbb, MUTED = 0x555555 };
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
    bool clipped, started, border, all_frames;
    uint16_t held, tapped;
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

static const char *read_error(os_error_t e)
{
    return e == OS_NO_CARD ? T(NO_CARD) : e == OS_NOT_FOUND || e == OS_OK ? NULL : T(READ_FAILED);
}

static void browse(app_t *a)
{
    close_game(&a->machine);
    a->screen = LIST;
    a->selected = 0;
    a->count = 1;
    strcpy(a->games[0].name, DEMO);
    a->games[0].size = 0;
    a->started = a->clipped = false;
    a->folder = os_folder_open(FOLDER);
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
        save_game(m);
    close_game(m);
}

static void play(app_t *a, int64_t now)
{
    a->held = a->tapped = 0;
    a->border = true;
    a->machine.sound = os_voice(OS_SPEAKER);
    a->screen = PLAY;
    a->next = now;
}

static void save_and_leave(app_t *a)
{
    if (!a->machine.save[0] || !a->machine.core->dirty) {
        browse(a);
        return;
    }
    a->screen = SAVING;
    a->started = false;
    a->option = 0;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    app_t *a = app;
    unsigned c = k->code;
    bool press = k->kind == OS_PRESS;
    int by = arrow(c);
    if (a->screen == PLAY) {
        if (press && c == OS_KEY_ESC) {
            sound_off(&a->machine);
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
    if (strcmp(name, DEMO))
        *strrchr(text, '.') = 0;
    fit(x, y, text, RowB, col, space);
}

static void games(app_t *a, gfx_surface_t *s)
{
    clear(s, 0);
    L(12, 21, APP_NAME, Title, WHITE);
    char info[32];
    int count = a->folder ? 1 : a->count;
    if (count == 1)
        R(228, 20, FOLDER, SmallB, ACCENT);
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
        cartridge(s, 16, y + 6, focus ? HIGHLIGHT : ACCENT, focus ? WHITE : CARD);
        if (i == 0) {
            L(40, y + 20, DEMO, RowB, focus ? 0 : WHITE);
            R(222, y + 19, T(BUILTIN), CaptionB, focus ? HIGHLIGHT : ACCENT);
        } else {
            snprintf(info, sizeof info, "%s %u %s", format_name(g->name),
                     (unsigned)(g->size / 1024), T(KB));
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
    if (failed)
        C(120, 32, a->error ? a->error : T(SAVE_FAILED), RowB, WHITE);
    else {
        title(s, game_leaf(a->name), 12, 21, 148, WHITE);
        R(228, 20, T(PAUSED), CaptionB, ACCENT);
    }
    const char *options[] = {T(RESUME), T(SKIP),
                             *a->machine.save && a->machine.core->dirty ? T(SAVE_LEAVE) : T(LEAVE)};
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

/* Keep the key legends outside the picture. */
static void border(gfx_surface_t *s, const console_t *core)
{
    clear(s, 0);
    static const char *const keys[] = {"Z", "X", "Ent", "Tab"};
    for (unsigned i = 0; i < 4; i++) {
        const char *pad = pad_name(core, i);
        int x = i < 2 ? 15 : 225, y = 40 + (i % 2) * 48;
        box(s, x - 12, y - 10, 24, 18, 6, CARD);
        bool menu = !strcmp(pad, "Esc");
        C(x, y + 3, menu ? "Esc" : keys[i], CaptionB, WHITE);
        C(x, y + 19, menu ? "|||" : pad, CaptionB, ACCENT);
    }
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    app_t *a = app;
    machine_t *m = &a->machine;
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
            if (save_game(m))
                browse(a);
            else
                a->screen = SAVE_FAILED;
            return now;
        }
        a->error = load_game(m, a->name);
        if (a->error) {
            close_game(m);
            a->screen = ERROR_SCREEN;
            return now;
        }
        if (*a->name != '/')
            os_save("last", a->name, strlen(a->name) + 1);
        play(a, now);
    }
    if (a->screen == PLAY) {
        if (a->border) {
            border(s, m->core);
            a->border = false;
        }
        int period = m->core->pal ? 20120 : 16688;
        /* Catch up at most one frame. Only the displayed frame needs pixels. */
        for (int i = 0; i < 2 && now >= a->next; i++) {
            bool skip = !i && !a->all_frames && now >= a->next + period;
            a->error = play_frame(m, skip ? NULL : s, a->held | a->tapped);
            if (a->error) {
                sound_off(m);
                if (*m->save && m->core->dirty) {
                    a->screen = SAVE_FAILED;
                    a->option = 0;
                } else {
                    close_game(m);
                    a->screen = ERROR_SCREEN;
                }
                return now;
            }
            a->tapped = 0;
            a->next += period;
        }
        if (now >= a->next)
            a->next = now + period;
        return a->next;
    }
    if (a->screen == ERROR_SCREEN)
        message(s, 0, WHITE, a->error, T(BACK));
    else
        menu(a, s);
    return OS_NEVER;
}
