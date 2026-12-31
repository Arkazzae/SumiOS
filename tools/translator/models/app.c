#include "download.h"
#include "text.h"
#include <stdio.h>

#define T(id) text_in(os_language(), TEXT_##id)

typedef struct {
    download_t task;
    unsigned missing[2], choice, active;
} manager_t;

_Static_assert(sizeof(manager_t) + 16384 + 512 <= 55000, "leave room for HTTP stream");

static void refresh(manager_t *m)
{
    unsigned first = m->choice & ~1u;
    m->active = mt_active(first / 2);
    m->missing[0] = dl_missing(first);
    m->missing[1] = dl_missing(first + 1);
}

static void start(void *app, int64_t now)
{
    (void)now;
    manager_t *m = app;
    char path[OS_PATH_MAX + 1];
    if (os_opened(path, sizeof path) && !strcmp(path, mt_request(true)))
        m->choice = 2;
    refresh(m);
    if (m->active == MT_INT8)
        m->choice++;
}

static void finish(void *app)
{
    manager_t *m = app;
    dl_stop(&m->task);
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    manager_t *m = app;
    if (k->kind != OS_PRESS)
        return true;
    if (k->code == OS_KEY_ESC) {
        if (m->task.state == DL_IDLE || m->task.state == DL_READY)
            return false;
        dl_stop(&m->task);
        refresh(m);
    } else if (!downloading(&m->task)) {
        if (k->code == OS_KEY_ENTER) {
            dl_start(&m->task, m->choice);
        } else if (k->code == OS_KEY_TAB || k->code == OS_KEY_LEFT || k->code == OS_KEY_RIGHT) {
            m->choice ^= 2;
            m->task.state = DL_IDLE;
            refresh(m);
        } else if (k->code == OS_KEY_UP || k->code == OS_KEY_DOWN) {
            m->choice ^= 1;
            m->task.state = DL_IDLE;
        }
    }
    return true;
}

static void label(gfx_surface_t *s, int x, int y, const char *text, os_font_t font, uint16_t color,
                  bool right)
{
    gfx_style_t style = {os_font(font), right ? GFX_RIGHT : GFX_LEFT, 0, {color, 255}};
    gfx_text_ellipsis(s, x, y, text, strlen(text), 216, &style);
}

static const char *notice(dl_state_t state)
{
    switch (state) {
    case DL_READY:
        return T(READY);
    case DL_OFFLINE:
        return T(OFFLINE);
    case DL_DENIED:
        return T(DENIED);
    case DL_INVALID:
        return T(INVALID);
    case DL_CARD:
        return T(CARD);
    case DL_SPACE:
        return T(SPACE);
    default:
        return T(NETWORK);
    }
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    manager_t *m = app;
    download_t *d = &m->task;
    if (downloading(d)) {
        dl_step(d);
        if (!downloading(d))
            refresh(m);
    }
    uint16_t bg = gfx_rgb(12, 31, 37), accent = gfx_rgb(121, 238, 193);
    uint16_t dim = gfx_rgb(166, 189, 191), warning = gfx_rgb(255, 195, 115);
    gfx_clear(s, bg);
    label(s, 12, 20, T(MODELS), OS_FONT_15_BOLD, accent, false);
    label(s, 228, 20, m->choice < 2 ? "Polski → English" : "English → Polski", OS_FONT_14, dim,
          true);
    const char *left = T(BACK), *right = NULL;
    unsigned selected = m->choice % 2;
    char text[64];
    if (d->state == DL_IDLE) {
        for (unsigned i = 0; i < 2; ++i) {
            bool focus = i == selected;
            int y = 31 + 32 * i;
            if (focus)
                gfx_rect(s, 10, y, 220, 29, (gfx_ink_t){accent, 255});
            label(s, 18, y + 20, i ? "INT8" : "Q4", OS_FONT_17_BOLD, focus ? bg : 0xffff, false);
            unsigned mb = (m->missing[i] + 50000) / 100000;
            snprintf(text, sizeof text, "%u.%u MB", mb / 10, mb % 10);
            const char *status = mb ? text : m->active == i + 1 ? T(ACTIVE) : T(STORED);
            label(s, 221, y + 19, status, OS_FONT_14, focus ? bg : dim, true);
        }
        label(s, 12, 106, "Firefox Translations  ·  MPL 2.0", OS_FONT_12, dim, false);
        left = T(SWITCH);
        right = m->missing[selected] ? T(DOWNLOAD) : m->active == selected + 1 ? T(CHECK) : T(USE);
    } else if (downloading(d)) {
        snprintf(text, sizeof text, "%s  %u/3", d->state == DL_CHECK ? T(CHECKING) : T(FETCHING),
                 d->file + 1);
        label(s, 12, 48, text, OS_FONT_15_BOLD, 0xffff, false);
        label(s, 12, 69, dl_name(d), OS_FONT_14, dim, false);
        unsigned size = dl_size(d);
        snprintf(text, sizeof text, "%u%%", d->pos * 100 / size);
        label(s, 228, 69, text, OS_FONT_14, accent, true);
        gfx_rect(s, 12, 82, 216, 5, (gfx_ink_t){dim, 62});
        gfx_rect(s, 12, 82, (uint64_t)d->pos * 216 / size, 5, (gfx_ink_t){accent, 255});
        left = T(STOP);
    } else {
        bool ready = d->state == DL_READY;
        label(s, 12, 58, notice(d->state), OS_FONT_17_BOLD, ready ? accent : warning, false);
        label(s, 12, 81, selected ? "INT8" : "Q4", OS_FONT_14, dim, false);
        if (!ready)
            right = T(RETRY);
    }
    gfx_rect(s, 12, 112, 216, 1, (gfx_ink_t){dim, 65});
    label(s, 12, 128, left, OS_FONT_12_BOLD, dim, false);
    if (right)
        label(s, 228, 128, right, OS_FONT_12_BOLD, accent, true);
    return downloading(d) ? now : OS_NEVER;
}

const os_app_t app_mtmodels = {SUMIOS_API, sizeof(manager_t), start, finish, key, draw};
