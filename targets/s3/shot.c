#include "shot.h"

#include <stddef.h>
#include <string.h>

#include "app.h"
#include "banner.h"
#include "card/blocks.h"
#include "card/files.h"
#include "display.h"
#include "drive.h"
#include "gfx/assets.h"
#include "lock.h"
#include "pcm.h"
#include "preferences.h"
#include "shot/png.h"
#include "show.h"
#include "sumios/system.h"
#include "voice.h"

#define FOLDER "/screenshots"
#define NUMBERED "screenshot-"

enum {
    PIECE = 8,       /* Columns composed in a call. */
    TRIES = 5,       /* Pictures begun, as one that changes meanwhile is dropped. */
    ENTRIES = 16,    /* Names of the folder read in a turn. */
    LAST_NAME = 99,  /* Of one second. */
    LAST_NUMBER = 9999,
};
/* All of it lies in the strips of the display. */
typedef struct {
    _Alignas(16) uint16_t strip[PIECE * GFX_ROWS];
    _Alignas(8) uint8_t file_room[S3_FILES_OWN];
    shot_png_t png;
    desktop_t desktop; /* As it was: the clock and the sensors go on. */
    os_file_t *file;
    os_folder_t *folder;
    uint32_t sum; /* Of the whole picture, once `summed`. */
    enum { FIND, MAKE, COUNT, NAME, OPEN, COMPOSE, WRITE, END, FINISH } phase;
    uint8_t tries, copy;       /* Pictures begun, and names tried. */
    uint8_t row, base, end;    /* The next one for the file, and those that `rows` has. */
    uint8_t band, stem;        /* Rows in `rows`, and bytes of the path before "-2". */
    bool summed, wrote;
    char path[sizeof FOLDER "/2026-12-29-140533-99.png"];
    _Alignas(4) uint16_t rows[][GFX_W]; /* Or a bit for each number that is taken. */
} work_t;
_Static_assert(offsetof(work_t, rows) + LAST_NUMBER / 8 + 1 <= 2 * S3_DISPLAY_STRIP, "the strips have room");
static work_t *work;

static bool put(void *context, const void *data, size_t size)
{
    work_t *w = context;
    w->wrote = true;
    return os_write(w->file, data, size);
}

static char *digits(char *out, unsigned value, unsigned count)
{
    for (unsigned i = count; i--; value /= 10)
        out[i] = (char)('0' + value % 10);
    return out + count;
}

static char *words(char *out, const char *text)
{
    size_t n = strlen(text);
    memcpy(out, text, n + 1);
    return out + n;
}

static text_t reason(void)
{
    os_error_t error = os_error();
    return error == OS_NO_CARD ? TEXT_CARD_ACC_NO_CARD : s3_card_foreign() ? TEXT_CARD_SHOT_FORMAT :
           error == OS_FULL ? TEXT_CARD_SHOT_FULL : TEXT_CARD_SHOT_FAILED;
}

/* The name is that of the moment, or with no clock the first number that is free. */
static void begin_name(work_t *w)
{
    os_time_t t;
    char *p = words(w->path, FOLDER "/");
    w->phase = COUNT;
    if (!os_time(&t))
        return;
    const unsigned parts[] = {(unsigned)t.month, (unsigned)t.day, (unsigned)t.hour, (unsigned)t.minute,
                              (unsigned)t.second};
    p = digits(p, (unsigned)t.year, 4);
    for (unsigned i = 0; i < 5; ++i) {
        if (i < 3)
            *p++ = '-';
        p = digits(p, parts[i], 2);
    }
    w->stem = (uint8_t)(p - w->path);
    words(p, ".png");
    w->phase = NAME;
}

/* The number of a file that has one, else 0. A card has no capitals of its own. */
static unsigned numbered(const char *name)
{
    static const char start[] = NUMBERED;
    unsigned n = 0, value = 0;
    for (; start[n]; ++n)
        if ((name[n] | 32) != (start[n] | 32))
            return 0;
    for (; name[n] >= '0' && name[n] <= '9' && value <= LAST_NUMBER; ++n)
        value = value * 10 + (unsigned)(name[n] - '0');
    return value <= LAST_NUMBER ? value : 0;
}

/* True once the first free number is in the path. */
static bool count(work_t *w, bool *ok)
{
    uint8_t *taken = (uint8_t *)w->rows;
    *ok = true;
    if (!w->folder) {
        memset(taken, 0, LAST_NUMBER / 8 + 1);
        *ok = (w->folder = os_folder_open(FOLDER)) != NULL;
        return false;
    }
    os_entry_t entry;
    for (unsigned i = 0; i < ENTRIES; ++i) {
        if (os_folder_next(w->folder, &entry)) {
            unsigned n = numbered(entry.name);
            taken[n / 8] |= (uint8_t)(1u << n % 8);
            continue;
        }
        *ok = os_error() == OS_OK;
        if (!*ok)
            return false;
        os_folder_close(w->folder);
        w->folder = NULL;
        unsigned n = 1;
        while (n < LAST_NUMBER && taken[n / 8] >> n % 8 & 1)
            ++n;
        words(digits(words(w->path, FOLDER "/" NUMBERED), n, n > 999 ? 4 : 3), ".png");
        return true;
    }
    return false;
}

/* The whole picture once, of which `rows` keeps a band. False when it is
 * another one than the first time. */
static bool compose(work_t *w)
{
    uint32_t sum = 0;
    w->base = w->row;
    w->end = (uint8_t)(GFX_H - w->row > w->band ? w->row + w->band : GFX_H);
    for (unsigned x = 0; x < GFX_W; x += PIECE) {
        s3_bare_strip(&w->desktop, x, PIECE, w->strip);
        for (unsigned i = 0; i < PIECE; ++i) {
            const uint16_t *column = w->strip + i * GFX_ROWS;
            for (unsigned y = 0; y < GFX_H; ++y)
                sum = (sum ^ column[y]) * 16777619u;
            for (unsigned y = w->base; y < w->end; ++y)
                w->rows[y - w->base][x + i] = column[y];
        }
    }
    if (!w->summed)
        w->sum = sum;
    w->summed = true;
    return sum == w->sum;
}

enum { GOING = -1, SAVED = -2 };
/* Else the text that says why there is no file. */
static int turn(work_t *w, const desktop_t *d)
{
    os_entry_t entry;
    bool ok = true;
    switch (w->phase) {
    case FIND:
        if (blocks_lent() || s3_drive_pending())
            return TEXT_CARD_SHOT_LENT;
        if (blocks_reserved())
            return TEXT_CARD_SHOT_BUSY;
        if (os_look(FOLDER, &entry)) {
            if (!entry.folder)
                return TEXT_CARD_SHOT_FAILED;
            begin_name(w);
        } else if (os_error() == OS_NOT_FOUND) {
            w->phase = MAKE;
        } else {
            return reason();
        }
        break;
    case MAKE:
        if (!os_make_folder(FOLDER))
            return reason();
        begin_name(w);
        break;
    case COUNT:
        if (count(w, &ok))
            w->phase = OPEN;
        if (!ok)
            return reason();
        break;
    case NAME:
        if (os_look(w->path, &entry)) {
            if (w->copy == LAST_NAME)
                return TEXT_CARD_SHOT_FAILED;
            w->copy = w->copy ? w->copy + 1 : 2;
            char *p = words(w->path + w->stem, "-");
            words(digits(p, w->copy, w->copy > 9 ? 2 : 1), ".png");
        } else if (os_error() == OS_NOT_FOUND) {
            w->phase = OPEN;
        } else {
            return reason();
        }
        break;
    case OPEN:
        w->file = s3_temp_open();
        if (!w->file || !shot_png_begin(&w->png, GFX_W, GFX_H, put, w))
            return reason();
        w->row = w->base = 0;
        w->end = GFX_H;
        w->phase = s3_shows_frame() ? WRITE : COMPOSE;
        break;
    case COMPOSE:
        /* A code can come up without a key. It then is in no band of the first
         * picture, and the next one, which the sum asks for, stops here. */
        if (!w->summed && s3_private(d))
            return TEXT_CARD_SHOT_PRIVATE;
        w->phase = WRITE;
        if (compose(w))
            break;
        if (++w->tries == TRIES)
            return TEXT_CARD_SHOT_MOVING;
        s3_temp_finish(w->file, NULL);
        w->desktop = *d;
        w->summed = false;
        w->phase = OPEN;
        break;
    case WRITE:
        for (w->wrote = false; !w->wrote && w->row < w->end; ++w->row)
            if (!shot_png_row(&w->png, s3_shows_frame() ? pixels + w->row * GFX_W : w->rows[w->row - w->base]))
                return reason();
        if (w->row == w->end)
            w->phase = w->row == GFX_H ? END : COMPOSE;
        break;
    case END:
        if (!shot_png_end(&w->png))
            return reason();
        w->phase = FINISH;
        break;
    case FINISH:
        if (s3_temp_finish(w->file, w->path))
            return SAVED;
        return reason();
    }
    return GOING;
}

static void answer(desktop_t *d, text_t title, const char *line)
{
    s3_banner(d, gfx_icon_camera.data, s3_text(title), line);
}

bool s3_shot_busy(void)
{
    return work;
}

bool s3_shot_start(desktop_t *d)
{
    size_t size;
    if (s3_locked())
        return false; /* It came just before the lock, over which nothing lies. */
    if (s3_private(d)) {
        answer(d, TEXT_CARD_SHOT_NONE, s3_text(TEXT_CARD_SHOT_PRIVATE));
        return false;
    }
    /* The recorder takes its sound in its pictures, which would wait too long. */
    if (s3_voice_capture() || (s3_pcm_input() && !strcmp(s3_app_id(), "recorder"))) {
        answer(d, TEXT_CARD_SHOT_NONE, s3_text(TEXT_CARD_SHOT_RECORDING));
        return false;
    }
    work = s3_show_lend(&size);
    memset(work, 0, offsetof(work_t, rows));
    size = (size - offsetof(work_t, rows)) / sizeof *work->rows;
    work->band = (uint8_t)(size < GFX_H ? size : GFX_H);
    work->desktop = *d;
    s3_files_own(work->file_room);
    return true;
}

void s3_shot_step(desktop_t *d)
{
    work_t *w = work;
    if (!w)
        return;
    bool gone = d->view != w->desktop.view;
    os_error_t before = s3_files_turn(true, OS_OK);
    int result = gone ? GOING : turn(w, d);
    if (gone || result != GOING) {
        s3_files_release(); /* Drops what is not finished. */
        s3_files_own(NULL);
        work = NULL;
    }
    s3_files_turn(false, before);
    if (gone)
        d->shoot = true;
    else if (result == SAVED)
        answer(d, TEXT_CARD_SHOT_SAVED, w->path + sizeof FOLDER);
    else if (result != GOING)
        answer(d, TEXT_CARD_SHOT_NONE, s3_text((text_t)result));
}
