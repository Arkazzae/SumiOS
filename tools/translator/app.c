#include "engine.h"
#include "layout.h"
#include "text.h"
#include <stdio.h>
#include <string.h>

#define T(id) text_in(os_language(), TEXT_##id)

typedef struct {
    mt_job_t job;
    char input[MT_INPUT + 1];
    bool english, no_manager;
    unsigned scroll, lines, elapsed;
    int64_t start;
} translator_t;

_Static_assert(sizeof(translator_t) <= OS_STATE_MAX, "state exceeds SDK limit");

static void start(void *app, int64_t now)
{
    translator_t *a = app;
    a->english = mt_active(true) && !mt_active(false);
    (void)now;
    os_typing(true);
}

static void finish(void *app)
{
    translator_t *a = app;
    mt_cancel(&a->job);
    os_typing(false);
}

static void edit(translator_t *a)
{
    mt_cancel(&a->job);
    a->scroll = a->lines = 0;
    os_typing(true);
}

/* Opening another app releases the large block so Wi-Fi can start. Only an
 * empty direction marker is handed over, never the text being translated. */
static bool open_models(bool english)
{
    os_entry_t entry;
    if (!os_look("/translator", &entry) && !os_make_folder("/translator"))
        return false;
    const char *path = mt_request(english);
    if (!os_look(path, &entry)) {
        os_file_t *f = os_open(path, OS_WRITE);
        if (!f || !os_close(f))
            return false;
    }
    return os_open_with(path, MT_MANAGER);
}

static bool offer_models(const translator_t *a)
{
    return (a->job.status == MT_IDLE && !a->input[0]) || a->job.status == MT_NO_MODEL ||
           a->job.status == MT_READ_ERROR;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    translator_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    bool press = k->kind == OS_PRESS;
    a->no_manager = false;
    if (k->code == OS_KEY_DOWN && press && offer_models(a)) {
        a->no_manager = !open_models(a->english);
        return true;
    }
    if (k->code == OS_KEY_ESC) {
        if (press) {
            if (a->job.status != MT_IDLE)
                edit(a);
            else if (a->input[0])
                a->input[0] = 0;
            else
                return false;
        }
        return true;
    }
    if (mt_running(&a->job))
        return true;
    if (k->code == OS_KEY_TAB && press) {
        if (a->job.status == MT_DONE && strlen(a->job.result) <= MT_INPUT)
            strcpy(a->input, a->job.result);
        edit(a);
        a->english = !a->english;
    } else if (k->code == OS_KEY_ENTER && press && a->input[0]) {
        a->start = now;
        a->scroll = a->lines = a->elapsed = 0;
        mt_begin(&a->job, a->input, a->english);
        os_typing(a->job.status == MT_IDLE);
    } else if (k->code == OS_KEY_BACKSPACE) {
        edit(a);
        size_t n = strlen(a->input);
        if (n) {
            do {
                n--;
            } while (n && (a->input[n] & 0xC0) == 0x80);
            a->input[n] = 0;
        }
    } else if (k->code == OS_KEY_UP && a->scroll)
        a->scroll--;
    else if (k->code == OS_KEY_DOWN && a->scroll + 3 < a->lines)
        a->scroll++;
    else {
        char bytes[3];
        size_t n = os_key_text(k, bytes);
        if (!n)
            return true;
        if (a->job.status == MT_DONE || a->job.status == MT_LIMIT)
            a->input[0] = 0;
        edit(a);
        size_t at = strlen(a->input);
        if (at + n <= MT_INPUT) {
            memcpy(a->input + at, bytes, n);
            a->input[at + n] = 0;
        } else {
            a->job.status = MT_TOO_LONG;
        }
    }
    return true;
}

static void label(gfx_surface_t *s, int y, const char *text, os_font_t font, uint16_t color,
                  bool right)
{
    gfx_style_t style = {os_font(font), right ? GFX_RIGHT : GFX_LEFT, 0, {color, 255}};
    gfx_text_ellipsis(s, right ? 228 : 12, y, text, strlen(text), 216, &style);
}

static void paragraph(gfx_surface_t *s, translator_t *a, bool typing, uint16_t color)
{
    const char *text = typing ? a->input : a->job.result;
    gfx_style_t style = {os_font(OS_FONT_17_BOLD), GFX_LEFT, 0, {color, 255}};
    uint16_t offsets[MT_OUTPUT + 1] = {0};
    unsigned lines = 0;
    size_t left = strlen(text);
    while (left) {
        const char *p = text + offsets[lines];
        size_t n = gfx_text_fit(style.font, p, left, 0, 211), cut = n;
        while (cut && n < left && p[cut] != ' ')
            cut--;
        n = cut ? cut : n ? n : 1;
        while (n < left && p[n] == ' ')
            ++n;
        offsets[lines + 1] = offsets[lines] + n;
        ++lines;
        left -= n;
    }
    unsigned count = typing ? 4 : 3;
    unsigned first =
        typing || mt_running(&a->job) ? (lines > count ? lines - count : 0) : a->scroll;
    a->lines = lines;
    for (unsigned i = first; i < lines && i < first + count; ++i) {
        int y = (typing ? 46 : 66) + 20 * (i - first);
        int width = gfx_text(s, 12, y, text + offsets[i], offsets[i + 1] - offsets[i], &style);
        if (typing && i + 1 == lines)
            gfx_rect(s, 14 + width, y - 13, 2, 16, (gfx_ink_t){color, 255});
    }
}

static const char *message(mt_status_t status)
{
    switch (status) {
    case MT_NO_MODEL:
        return T(MISSING);
    case MT_READ_ERROR:
        return T(FAILURE);
    case MT_TOO_LONG:
        return T(SHORTER);
    case MT_UNKNOWN:
        return T(UNKNOWN);
    case MT_NO_RESULT:
        return T(EMPTY);
    case MT_DECODING:
        return T(GENERATING);
    default:
        return T(READING);
    }
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    translator_t *a = app;
    mt_job_t *j = &a->job;
    if (mt_running(j)) {
        for (int i = 0; i < 4 && mt_running(j); i++)
            mt_step(j);
        a->elapsed = (unsigned)((now - a->start) / 1000000);
    }
    bool busy = mt_running(j), typing = j->status == MT_IDLE;
    uint16_t accent = gfx_rgb(121, 238, 193), dim = gfx_rgb(166, 189, 191);
    uint16_t warning = gfx_rgb(255, 195, 115);
    gfx_clear(s, gfx_rgb(12, 31, 37));
    label(s, 20, a->english ? "English → Polski" : "Polski → English", OS_FONT_15_BOLD, accent,
          false);
    if (typing)
        label(s, 20, T(SWAP), OS_FONT_12_BOLD, dim, true);
    else if (busy || j->status == MT_DONE || j->status == MT_LIMIT) {
        char stats[32];
        snprintf(stats, sizeof stats, "%u MB  %u s", (unsigned)(j->bytes / 1000000), a->elapsed);
        label(s, 20, stats, OS_FONT_12, dim, true);
    }
    if (typing) {
        if (a->input[0])
            paragraph(s, a, true, 0xffff);
        else {
            gfx_rect(s, 12, 34, 2, 16, (gfx_ink_t){accent, 255});
            gfx_style_t style = {os_font(OS_FONT_15), GFX_LEFT, 0, {dim, 255}};
            gfx_text(s, 18, 46, T(PROMPT), strlen(T(PROMPT)), &style);
            if (a->no_manager)
                label(s, 81, T(NO_MANAGER), OS_FONT_14, warning, false);
        }
    } else {
        label(s, 41, a->input, OS_FONT_14, dim, false);
        if (j->result[0] && (busy || j->status == MT_DONE || j->status == MT_LIMIT))
            paragraph(s, a, false, 0xffff);
        else
            label(s, 76, a->no_manager ? T(NO_MANAGER) : message(j->status), OS_FONT_17_BOLD,
                  busy ? accent : warning, false);
    }
    gfx_rect(s, 12, 112, 216, 1, (gfx_ink_t){dim, 65});
    if (busy) {
        int pos = (int)((now - a->start) / 8000 % 360);
        gfx_rect(s, 12 + (pos < 180 ? pos : 360 - pos), 112, 36, 1, (gfx_ink_t){accent, 255});
    }
    const char *left = typing ? (a->input[0] ? T(CLEAR) : T(EXIT)) : busy ? T(STOP) : T(EDIT);
    label(s, 128, left, OS_FONT_12_BOLD, dim, false);
    if (offer_models(a))
        label(s, 128, T(MODELS), OS_FONT_12_BOLD, accent, true);
    else if (typing)
        label(s, 128, T(GO), OS_FONT_12_BOLD, accent, true);
    else if (busy && j->result[0])
        label(s, 128, message(j->status), OS_FONT_12_BOLD, accent, true);
    else if (j->status == MT_LIMIT)
        label(s, 128, T(LIMIT), OS_FONT_12_BOLD, warning, true);
    else if (j->status == MT_DONE)
        label(s, 128, a->lines > 3 ? T(SCROLL) : T(SWAP), OS_FONT_12_BOLD, accent, true);
    return busy ? now : OS_NEVER;
}

const os_app_t app_translator = {
    SUMIOS_API, OS_LARGE(sizeof(translator_t), MT_BLOCK), start, finish, key, draw};
