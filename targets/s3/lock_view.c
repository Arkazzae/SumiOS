/* What a locked device shows: the owner's quiet home with the sign of a lock,
 * and the PIN. It says nothing of what lies behind, but for the name of an app
 * whose card has just ended. */
#include "lock_view.h"
#include "app.h"
#include "civil.h"
#include "gfx/assets.h"
#include "gfx/shape.h"
#include "gfx/text.h"
#include "home.h"
#include "lock.h"
#include "preferences.h"
#include "store.h"
#include "ui/dialog.h"
#include "ui/setup.h"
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

static void pin(gfx_surface_t *s, const s3_lock_view_t *v, const desktop_t *d)
{
    static const text_t titles[] = {
        [S3_LOCK_TYPE] = TEXT_LOCK_PIN, [S3_LOCK_PRESENT] = TEXT_LOCK_PIN_PRESENT,
        [S3_LOCK_FIRST] = TEXT_LOCK_PIN_NEW, [S3_LOCK_AGAIN] = TEXT_LOCK_PIN_AGAIN,
    };
    static const text_t says[] = {
        [S3_LOCK_SAYS_KEYS] = TEXT_LOCK_DIGITS, [S3_LOCK_SAYS_WRONG] = TEXT_LOCK_WRONG,
        [S3_LOCK_SAYS_DIFFER] = TEXT_LOCK_DIFFER, [S3_LOCK_SAYS_UNSAVED] = TEXT_LOCK_UNSAVED,
        [S3_LOCK_SAYS_FAILED] = TEXT_LOCK_FAILED, [S3_LOCK_SAYS_UNERASED] = TEXT_LOCK_UNERASED,
    };
    char dots[S3_PIN_MOST * 3 + 1], note[64];
    size_t size = 3u * v->typed;
    for (unsigned i = 0; i < v->typed; ++i)
        memcpy(dots + 3 * i, "\xe2\x80\xa2", 3); /* U+2022 */
    dots[size] = 0;
    text_t line = v->says == S3_LOCK_SAYS_UNERASED ? TEXT_LOCK_UNERASED : v->broken ? TEXT_LOCK_BROKEN :
                  v->working ? TEXT_LOCK_CHECKING : v->wait ? TEXT_LOCK_WRONG : says[v->says];
    ui_field_t field = {
        .status = {.battery = d->battery < 0 ? UINT8_MAX : (uint8_t)d->battery, .locked = s3_locked()},
        .title = s3_text(titles[v->wants]),
        .icon = v->broken ? NULL : &gfx_icon_lock,
        .text = dots, .cursor = size, .hint = "",
        .line = s3_text(line),
        .alert = v->says != S3_LOCK_SAYS_KEYS || v->broken || v->wait,
    };
#ifdef S3_WIFI
    field.status.wifi = s3_home_bars();
#endif
    if (v->wait)
        field.note = counted(note, TEXT_LOCK_WAIT, v->wait, true);
    else if (v->says == S3_LOCK_SAYS_WRONG)
        field.note = counted(note, TEXT_LOCK_LEFT, v->left, false);
    ui_field(s, &field);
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
