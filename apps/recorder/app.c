/* 11,025 Hz, mono, signed PCM. Only a completely closed WAV is listed. */
#include "../common/scene.h"
enum { LIST, READY, RECORD, PLAY, CONFIRM };
enum { RED = 0xc32014, BG = 0x270e0f, LIGHT = 0xffc7ba, TAPE = 0xe2503c };
/* A write that fails takes the whole file with it. So a recording ends with SPARE KiB left: two of the
 * largest clusters, for what waits then and for a longer folder. */
enum { MAX = 64, HEADER = 44, WAITING = 4096, SPARE = 128 };
typedef struct {
    int screen, total, row, number;
    unsigned ids[MAX], seconds[MAX], data, position;
    uint8_t wave[34];
    bool paused, shown, broken;
    char path[44], partial[44];
    os_file_t *file;
    int16_t block[512];
    const char *error;
} recorder_t;
static void integer(uint8_t *b, uint32_t x)
{
    for (int i = 0; i < 4; i++)
        b[i] = (uint8_t)(x >> (8 * i));
}
static void header(uint8_t h[HEADER], unsigned bytes)
{
    memcpy(h, "RIFF\0\0\0\0WAVEfmt \020\0\0\0\1\0\1\0\0\0\0\0\0\0\0\0\2\0\020\0data\0\0\0\0",
           HEADER);
    integer(h + 4, bytes + 36);
    integer(h + 24, OS_VOICE_RATE);
    integer(h + 28, 2 * OS_VOICE_RATE);
    integer(h + 40, bytes);
}
static const char *card_error(void)
{
    os_error_t e = os_error();
    return e == OS_NO_CARD ? T(NO_CARD) : e == OS_FULL ? T(FULL) : T(ERROR);
}
static void listing(recorder_t *a)
{
    a->screen = LIST;
    a->row = 0;
    a->total = 0;
    a->number = 0;
    os_make_folder("/recordings");
    os_folder_t *folder = os_folder_open("/recordings");
    if (!folder) {
        a->error = card_error();
        return;
    }
    os_entry_t e;
    while (os_folder_next(folder, &e)) {
        if (e.folder || strlen(e.name) != 9 || e.name[0] != 'S' ||
            strspn(e.name + 1, "0123456789") != 4)
            continue;
        int id = (int)strtol(e.name + 1, NULL, 10);
        for (int k = 6; k < 9; k++)
            e.name[k] = (char)lower(e.name[k]);
        if (!strcmp(e.name + 5, ".tmp") || !strcmp(e.name + 5, ".wav")) {
            if (id > a->number)
                a->number = id;
        }
        if (strcmp(e.name + 5, ".wav") || e.size < HEADER)
            continue;
        int i = a->total;
        while (i && a->ids[i - 1] < (unsigned)id) {
            if (i < MAX) {
                a->ids[i] = a->ids[i - 1];
                a->seconds[i] = a->seconds[i - 1];
            }
            i--;
        }
        if (i < MAX) {
            a->ids[i] = id;
            a->seconds[i] = (e.size - HEADER) / (OS_VOICE_RATE * 2);
            if (a->total < MAX)
                a->total++;
        }
    }
    os_folder_close(folder);
}
static void open_app(void *app, int64_t now)
{
    (void)now;
    listing(app);
}
/* A part that is written or about to be heard: the tape and the time move on. */
static void moved(recorder_t *a, size_t n)
{
    int peak = 0;
    for (size_t i = 0; i < n; i++)
        if (abs(a->block[i]) > peak)
            peak = abs(a->block[i]);
    memmove(a->wave, a->wave + 1, sizeof a->wave - 1);
    a->wave[33] = (uint8_t)(peak > 2880 ? 30 : peak / 96);
    a->position += (unsigned)n * 2;
}
/* On a card that does not say how much is free this counts all of it once. After that the system
 * keeps the number. */
static void look_at_space(recorder_t *a)
{
    uint32_t free_kb, total_kb;
    if (!os_space(&free_kb, &total_kb))
        a->error = card_error();
    else if (free_kb < SPARE)
        a->error = T(FULL);
}
/* The samples written of what the microphone has heard, less than 512 at the end. The error can also
 * come with samples that are written: then they are among the last. */
static size_t keep(recorder_t *a)
{
    if (a->position >= 0xfff00000u) {
        a->error = T(FULL);
        return 0;
    }
    size_t n = os_record(a->block, 512);
    if (!n)
        return 0;
    if (!os_write(a->file, a->block, n * 2)) {
        a->error = card_error();
        a->broken = true;
        return 0;
    }
    moved(a, n);
    look_at_space(a); /* Each time: the Portal may write too. */
    return n;
}
/* What still waits as the microphone goes off, at most a full queue: more comes while the card writes. */
static void keep_rest(recorder_t *a)
{
    if (a->screen == RECORD && !a->paused && !a->broken)
        for (int left = WAITING; left > 0 && keep(a) == 512; left -= 512) {}
}
static void stop(recorder_t *a)
{
    if (!a->file)
        return;
    keep_rest(a);
    os_voice(OS_VOICE_OFF);
    bool write = a->screen == RECORD;
    bool ok = true;
    if (write) {
        uint8_t h[HEADER];
        header(h, a->position);
        ok = os_seek(a->file, 0) && os_write(a->file, h, sizeof h);
    }
    ok = os_close(a->file) && ok;
    a->file = NULL;
    if (write) {
        if (!a->position)
            os_remove(a->partial);
        else if (!ok) {
            a->error = card_error();
            os_remove(a->partial); /* The name is there from the start, with nothing in it. */
        } else if (!os_rename(a->partial, a->path))
            a->error = card_error();
    }
    a->screen = LIST;
}
static void close_app(void *app)
{
    stop(app);
    erase(app, sizeof(recorder_t));
}
static void path(recorder_t *a, unsigned id)
{
    snprintf(a->path, sizeof a->path, "/recordings/S%04u.wav", id);
    snprintf(a->partial, sizeof a->partial, "/recordings/S%04u.tmp", id);
}
static void start(recorder_t *a)
{
    uint8_t h[HEADER];
    if (!a->row) {
        if (a->number >= 9999) {
            a->error = T(LIMIT);
            return;
        }
        path(a, a->number + 1);
        os_entry_t existing;
        if (os_look(a->partial, &existing) || os_error() != OS_NOT_FOUND ||
            os_look(a->path, &existing) || os_error() != OS_NOT_FOUND) {
            a->error = card_error();
            return;
        }
        /* The card may take its time, so the microphone comes last. */
        a->file = os_open(a->partial, OS_WRITE);
        header(h, 0);
        if (!a->file || !os_write(a->file, h, sizeof h))
            a->error = card_error();
        else
            look_at_space(a);
        if (!a->error && !os_voice(OS_MICROPHONE))
            a->error = T(BUSY);
        if (a->error) {
            if (a->file) {
                os_close(a->file);
                a->file = NULL;
                os_remove(a->partial);
            }
            return;
        }
        a->screen = RECORD;
    } else {
        path(a, a->ids[a->row - 1]);
        os_entry_t e;
        if (!os_look(a->path, &e) || e.size <= HEADER || e.size % 2) {
            a->error = T(CORRUPT);
            return;
        }
        a->data = e.size - HEADER;
        header(h, a->data);
        uint8_t read[HEADER];
        a->file = os_open(a->path, OS_READ);
        if (!a->file || os_read(a->file, read, sizeof read) != HEADER || memcmp(read, h, HEADER))
            a->error = T(CORRUPT);
        else if (!os_voice(OS_SPEAKER))
            a->error = T(BUSY);
        if (a->error) {
            if (a->file)
                os_close(a->file);
            a->file = NULL;
            return;
        }
        a->screen = PLAY;
    }
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    recorder_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    int c = lower(k->code);
    if (k->kind == OS_REPEAT && !arrow(c))
        return true;
    a->error = NULL;
    if (a->screen == LIST) {
        if (c == OS_KEY_ESC)
            return false;
        if (c == 'r')
            listing(a);
        if (arrow(c))
            a->row = step(a->row, arrow(c), a->total + 1);
        if (c == OS_KEY_ENTER || c == ' ') {
            a->shown = a->paused = a->broken = false;
            a->data = a->position = 0;
            memset(a->wave, 0, sizeof a->wave);
            if (a->row)
                start(a);
            else
                a->screen = READY;
        }
        if (c == OS_KEY_DELETE && a->row)
            a->screen = CONFIRM;
    } else if (a->screen == READY) {
        if (c == OS_KEY_ESC)
            a->screen = LIST;
    } else if (a->screen == CONFIRM) {
        if (c == OS_KEY_ENTER) {
            path(a, a->ids[a->row - 1]);
            if (!os_remove(a->path))
                a->error = card_error();
            listing(a);
        } else if (c == OS_KEY_ESC)
            a->screen = LIST;
    } else if (c == ' ') {
        keep_rest(a);
        if (a->error) {
            stop(a);
            listing(a);
        } else if (os_voice(a->paused ? (a->screen == RECORD ? OS_MICROPHONE : OS_SPEAKER) : OS_VOICE_OFF))
            a->paused = !a->paused;
        else
            a->error = T(BUSY);
    } else if (c == OS_KEY_ENTER || c == OS_KEY_ESC) {
        stop(a);
        listing(a);
    }
    return true;
}
static void pump(recorder_t *a)
{
    for (int tries = 0; tries < 3; tries++) {
        size_t n;
        if (a->screen == RECORD) {
            n = keep(a);
            if (a->error)
                break;
        } else {
            uint32_t left = a->data - a->position;
            if (!left)
                break;
            n = left > 1024 ? 512 : left / 2;
            if (os_read(a->file, a->block, n * 2) != n * 2 || !os_replay(a->block, n)) {
                a->error = card_error();
                break;
            }
            moved(a, n);
        }
        if (a->screen == PLAY || n < 512)
            return;
    }
    if (a->error || a->screen == PLAY) {
        stop(a);
        listing(a);
    }
}
/* The tape of the recording screen with nothing on it. */
static void flat_tape(gfx_surface_t *s, unsigned wave, int top)
{
    for (int i = 0; i < 34; i++)
        box(s, 2 + i * 5, 99, 3, 3, 1, wave);
    fill(s, 170, top, 2, 131 - top, LIGHT);
}
static void failed(gfx_surface_t *s, const char *error)
{
    const char *hint = error == T(NO_CARD)                     ? T(PUT_CARD)
                       : error == T(BUSY)                      ? T(STOP)
                       : error == T(CORRUPT)                   ? T(TO_LIST)
                       : error == T(LIMIT) || error == T(FULL) ? T(DELETE_OLD)
                                                               : T(RETRY);
    clear(s, BG);
    L(12, 17, T(TITLE), CaptionB, LIGHT);
    L(12, 41, error, Medium, WHITE);
    L(12, 60, hint, Small, LIGHT);
    flat_tape(s, TAPE, 70);
    if (error == T(NO_CARD))
        sd_card(s, 184, 74, 53, TAPE, BG);
    else
        fill(s, 172, 100, 68, 1, TAPE);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    recorder_t *a = app;
    /* To look at the card can take seconds, so its picture comes first. */
    if (a->screen == READY && a->shown) {
        a->screen = LIST;
        start(a);
    }
    a->shown = a->screen == READY;
    if (a->file && !a->paused)
        pump(a);
    char b[64];
    if (a->screen == CONFIRM)
        message(s, RED, WHITE, T(CONFIRM), T(YES));
    else if (a->file || a->shown) {
        clear(s, a->screen == PLAY ? BG : RED);
        snprintf(b, sizeof b, "%s %u",
                 a->paused           ? T(PAUSE)
                 : a->screen == PLAY ? T(PLAYING)
                                     : T(RECORDING),
                 a->screen == PLAY ? a->ids[a->row - 1] : (unsigned)a->number + 1);
        L(12, 17, a->shown ? T(READY) : b, CaptionB, WHITE);
        unsigned sec = a->position / (2 * OS_VOICE_RATE);
        snprintf(b, sizeof b, "%u:%02u", sec / 60, sec % 60);
        gfx_number(s, FX(10), FX(64), b,
                   &(gfx_number_style_t){FX(52), GFX_LEFT, false, ink(WHITE)});
        for (int i = 0; i < 34; i++) {
            int h = a->wave[i];
            box(s, 2 + i * 5, 99 - h, 3, 3 + 2 * h, 1, WHITE);
        }
        fill(s, 171, 100, 69, 1, LIGHT);
        fill(s, 170, 70, 2, 61, WHITE);
        if (a->paused)
            R(226, 50, "II", Title, WHITE);
    } else {
        clear(s, BG);
        L(12, 24, T(TITLE), Title, LIGHT);
        R(228, 24, "WAV", CaptionB, LIGHT);
        int start = first_row(a->row, a->total + 1, 4);
        for (int i = start; i <= a->total && i < start + 4; i++) {
            int y = 33 + (i - start) * 25;
            bool on = a->row == i;
            if (on)
                box(s, 5, y, 230, 24, 8, LIGHT);
            if (!i) {
                circle(s, 19, y + 12, 6, RED);
                L(32, y + 17, T(START), RowB, on ? BG : LIGHT);
            } else {
                snprintf(b, sizeof b, "%s %u", T(RECORDING), a->ids[i - 1]);
                L(13, y + 17, b, RowB, on ? BG : WHITE);
                unsigned sec = a->seconds[i - 1];
                snprintf(b, sizeof b, "%u:%02u", sec / 60, sec % 60);
                R(225, y + 17, b, Row, on ? BG : LIGHT);
            }
        }
        if (!a->total) {
            L(12, 76, T(EMPTY), Small, LIGHT);
            flat_tape(s, TAPE, 84);
            fill(s, 172, 100, 68, 1, TAPE);
        }
    }
    if (a->error)
        failed(s, a->error);
    return a->shown ? now : a->file && !a->paused ? now + 12000 : OS_NEVER;
}
const os_app_t app_recorder = {SUMIOS_API, sizeof(recorder_t), open_app, close_app, key, draw};
