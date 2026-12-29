/* What a locked device shows: the owner's quiet home with the sign of a lock,
 * and the PIN. It says nothing of what lies behind, but for the name of an app
 * whose card has just ended. */
#include "lock_view.h"
#include "app.h"
#include "civil.h"
#include "gfx/assets.h"
#include "gfx/path.h"
#include "gfx/shape.h"
#include "gfx/text.h"
#include "home.h"
#include "lock.h"
#include "preferences.h"
#include "store.h"
#include "ui/dialog.h"
#include "ui/status.h"
#include <string.h>

/* The names of the apps that have a card, as nothing can look them up while an
 * app is open. */
static char names[S3_NOTICES][32];

void s3_lock_names(void)
{
    for (unsigned i = 0; i < S3_NOTICES; ++i) {
        memset(names[i], 0, sizeof names[i]);
        if (!s3_notice_at(i)->active && !s3_notice_at(i)->expired)
            continue;
        const char *name = s3_home_name(s3_notice_owner(i));
        size_t n = strnlen(name, sizeof names[i]);
        if (n == sizeof names[i]) /* Whole letters only. */
            while (--n && ((uint8_t)name[n] & 0xc0) == 0x80) {}
        memcpy(names[i], name, n);
    }
}

int64_t s3_lock_prepare(const desktop_t *d)
{
    if (d->view == HOME)
        s3_lock_names();
    int64_t next = s3_lock_view(d->now).next, utc = s3_wall_utc();
    if (utc != INT64_MIN) {
        int64_t minute = d->now + 60000000 - utc % 60000000;
        next = minute < next ? minute : next;
    }
    return next;
}

static gfx_style_t style(const gfx_font_t *font, int align, unsigned level)
{
    return (gfx_style_t){font, align, 0, {(uint16_t)level, 255}};
}

/* "Tries left: 4" or "Next try in 0:30" into `out`. */
static const char *counted(char out[64], text_t what, unsigned n, bool time)
{
    const char *words = s3_text(what);
    size_t size = strlen(words);
    size = size < 48 ? size : 48;
    memcpy(out, words, size);
    char *p = out + size;
    *p++ = ' ';
    if (time) {
        unsigned minutes = n / 60;
        if (minutes >= 10)
            *p++ = (char)('0' + minutes / 10);
        *p++ = (char)('0' + minutes % 10);
        *p++ = ':';
        *p++ = (char)('0' + n % 60 / 10);
    }
    *p++ = (char)('0' + n % (time ? 60 : 10) % 10);
    *p = 0;
    return out;
}

static void rings(gfx_surface_t *s)
{
    unsigned i = 0;
    while (i < S3_NOTICES && !s3_notice_at(i)->expired)
        ++i;
    if (i == S3_NOTICES)
        return;
    const char *id = s3_notice_owner(i), *keys = s3_text(TEXT_LOCK_RINGS);
    const char *name = *id && !strcmp(id, s3_app_id()) ? s3_app_name() : *names[i] ? names[i] : id;
    gfx_style_t left = style(UI_FONT_VALUE_STRONG, GFX_LEFT, UI_FOCUS);
    gfx_style_t right = style(UI_FONT_VALUE, GFX_RIGHT, UI_STATUS);
    int width = gfx_text_width(UI_FONT_VALUE, keys, strlen(keys), 0);
    gfx_round(s, &(gfx_round_t){GFX_FX(8), GFX_FX(104), GFX_FX(224), GFX_FX(27), GFX_FX(10)},
              (gfx_ink_t){UI_SHEET, 255});
    gfx_text_ellipsis(s, 18, 122, name, strlen(name), 194 - width, &left);
    gfx_text(s, 222, 122, keys, strlen(keys), &right);
}

static void centred(gfx_surface_t *s, int y, text_t what, const gfx_font_t *font, unsigned level)
{
    const char *words = s3_text(what);
    gfx_style_t look = style(font, GFX_CENTER, level);
    gfx_text(s, GFX_W / 2, y, words, strlen(words), &look);
}

/* A place for each digit, and thin ones for those that a PIN has at least. */
static void places(gfx_surface_t *s, unsigned typed)
{
    enum { ACROSS = 12, STEP = 24, Y = 66 };
    unsigned n = typed > S3_PIN_LEAST ? typed : S3_PIN_LEAST;
    int x = GFX_W / 2 - (int)(n - 1) * STEP / 2;
    for (unsigned i = 0; i < n; ++i, x += STEP) {
        if (i < typed)
            gfx_circle(s, GFX_FX(x), GFX_FX(Y), GFX_FX(ACROSS / 2), (gfx_ink_t){UI_FOCUS, 255});
        else
            gfx_arc(s, GFX_FX(x), GFX_FX(Y), GFX_FX(ACROSS / 2 - 0.75), GFX_FX(1.5), 0, 65536,
                    (gfx_ink_t){UI_BUTTON, 255});
    }
}

static void pin(gfx_surface_t *s, const s3_lock_view_t *v, const desktop_t *d)
{
    static const text_t titles[] = {
        [S3_LOCK_TYPE] = TEXT_LOCK_PIN, [S3_LOCK_PRESENT] = TEXT_LOCK_PIN_PRESENT,
        [S3_LOCK_FIRST] = TEXT_LOCK_PIN_NEW, [S3_LOCK_AGAIN] = TEXT_LOCK_PIN_AGAIN,
    };
    static const text_t says[] = {
        [S3_LOCK_SAYS_WRONG] = TEXT_LOCK_WRONG, [S3_LOCK_SAYS_DIFFER] = TEXT_LOCK_DIFFER,
        [S3_LOCK_SAYS_UNSAVED] = TEXT_LOCK_UNSAVED, [S3_LOCK_SAYS_FAILED] = TEXT_LOCK_FAILED,
        [S3_LOCK_SAYS_UNERASED] = TEXT_LOCK_UNERASED,
    };
    char clock[9], note[64];
    ui_status_t status = {.left = s3_home_hour(clock, d->now), .locked = s3_locked(),
                          .battery = d->battery < 0 ? UINT8_MAX : (uint8_t)d->battery};
#ifdef S3_WIFI
    status.wifi = s3_home_bars();
#endif
    ui_status(s, &status);
    bool unerased = v->says == S3_LOCK_SAYS_UNERASED;
    if (v->broken) {
        centred(s, 74, unerased ? TEXT_LOCK_UNERASED : TEXT_LOCK_BROKEN, UI_FONT_VALUE, UI_FOCUS);
    } else {
        centred(s, 45, titles[v->wants], UI_FONT_APP, UI_FOCUS);
        places(s, v->typed);
        bool wrong = !unerased && (v->wait || v->says == S3_LOCK_SAYS_WRONG);
        if (v->working)
            centred(s, 94, TEXT_LOCK_CHECKING, UI_FONT_VALUE, UI_SECONDARY);
        else if (wrong || v->says)
            centred(s, 94, wrong ? TEXT_LOCK_WRONG : says[v->says], UI_FONT_VALUE, UI_FOCUS);
        else
            centred(s, 94, v->typed < S3_PIN_LEAST ? TEXT_LOCK_DIGITS :
                           s3_locked() ? TEXT_LOCK_UNLOCKS : TEXT_LOCK_NEXT, UI_FONT_VALUE, UI_SECONDARY);
        if (wrong) {
            gfx_style_t grey = style(UI_FONT_VALUE, GFX_CENTER, UI_SECONDARY);
            const char *line = v->wait ? counted(note, TEXT_LOCK_WAIT, v->wait, true) :
                                         counted(note, TEXT_LOCK_LEFT, v->left, false);
            gfx_text(s, GFX_W / 2, 109, line, strlen(line), &grey);
        }
    }
    if (!v->offers)
        return;
    gfx_style_t key = style(UI_FONT_STATUS, GFX_LEFT, UI_FOCUS);
    gfx_style_t words = style(&gfx_font_inter_12_500, GFX_LEFT, UI_STATUS);
    const char *forgot = s3_text(TEXT_LOCK_FORGOT);
    gfx_text(s, 8, 129, "Tab", 3, &key);
    gfx_text_ellipsis(s, 33, 129, forgot, strlen(forgot), 205, &words);
}

void s3_lock_draw(gfx_surface_t *s, const desktop_t *d)
{
    s3_lock_view_t v = s3_lock_view(d->now);
    if (v.shows != S3_LOCK_PIN) {
        s3_home_quiet(s, d->now);
        rings(s);
        return;
    }
    gfx_clear(s, UI_BACKGROUND);
    pin(s, &v, d);
    if (!v.asks)
        return;
    ui_dialog_t dialog = {
        .title = s3_text(TEXT_LOCK_ERASE_TITLE), .body = s3_text(TEXT_LOCK_ERASE_BODY),
        .choices = {s3_text(TEXT_LOCK_ERASE_KEEP),
                    s3_text(v.again ? TEXT_LOCK_ERASE_AGAIN : TEXT_LOCK_ERASE_YES)},
        .selected = v.choice, .twice = true,
    };
    gfx_rect(s, 0, 0, GFX_W, GFX_H, (gfx_ink_t){UI_BACKGROUND, UI_DIM_ALPHA});
    ui_dialog(s, &dialog);
}
