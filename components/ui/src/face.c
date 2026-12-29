#include "ui/face.h"

#include "draw.h"
#include "gfx/number.h"
#include "parts.h"
#include "wordmark.h"

enum { RIGHT = 228, GAP = 8 };

static void status(gfx_surface_t *s, const ui_home_t *home, const char *left)
{
    ui_status_t status = home->status;
    status.left = left;
    ui_status(s, &status);
}

/* Over the date in the status bar, for looks that have no room below. */
static void status_notice(gfx_surface_t *s, const ui_home_t *home, const char *left)
{
    gfx_style_t notice = ui_style(UI_FONT_STATUS, UI_FOCUS, GFX_LEFT);
    status(s, home, home->notice ? NULL : left);
    label(s, 12, 17, home->notice, ui_status_room(&home->status), &notice);
}

void home_notice(gfx_surface_t *s, int x, int y, int width, const char *text, gfx_align_t align)
{
    if (!text)
        return;
    gfx_style_t style = ui_style(UI_FONT_VALUE_STRONG, UI_FOCUS, align);
    size_t n = strlen(text), cut = gfx_text_fit(style.font, text, n, 0, width);
    while (cut < n && cut && text[cut] != ' ')
        cut--;
    if (cut == n || !cut) {
        gfx_text_ellipsis(s, x, y, text, n, width, &style);
        return;
    }
    /* A last word too wide for a narrow column is smaller, when that saves it from being cut. */
    const char *rest = text + cut + 1;
    if (gfx_text_width(style.font, rest, n - cut - 1, 0) > width &&
        gfx_text_width(UI_FONT_STATUS, rest, n - cut - 1, 0) <= width)
        style.font = UI_FONT_STATUS;
    gfx_text(s, x, y - 18, text, cut, &style);
    gfx_text_ellipsis(s, x, y, rest, n - cut - 1, width, &style);
}

static void classic(gfx_surface_t *s, const ui_home_t *home)
{
    status(s, home, NULL);
    int y = home->notice ? -8 : 0;
    gfx_style_t date = ui_style(UI_FONT_VALUE_STRONG, UI_STATUS, GFX_CENTER);
    gfx_style_t clock = ui_style(UI_FONT_CLOCK, UI_FOCUS, GFX_CENTER);
    gfx_style_t notice = ui_style(UI_FONT_VALUE_STRONG, UI_FOCUS, GFX_CENTER);
    clock.track = UI_TRACK_CLOCK;
    label(s, 120, 44 + y, home->date, 216, &date);
    if (home->time)
        label(s, 120, 97 + y, home->time, 240, &clock);
    else
        wordmark(s);
    label(s, 120, 116, home->notice, 216, &notice);
}

/* The digits of the Big look one by one, whole pixels apart, as the design places them. Returns
 * the right edge. */
static int digits(gfx_surface_t *s, int x, int y, unsigned value, bool two, unsigned v)
{
    char text[3] = {(char)('0' + value / 10), (char)('0' + value % 10), 0};
    gfx_number_style_t style = {GFX_FX(84), GFX_LEFT, false, level(v)};
    for (const char *d = text + (!two && value < 10); *d; d++) {
        char one[2] = {*d, 0};
        x += ((gfx_number(s, GFX_FX(x), GFX_FX(y), one, &style) + 128) >> 8) - 3;
    }
    return x + 3;
}

static void big(gfx_surface_t *s, const ui_home_t *home, const ui_face_t *f)
{
    status(s, home, NULL);
    int edge = max(digits(s, 11, 65, ui_hour(f->hour, f->twelve), false, UI_FOCUS),
                   digits(s, 11, 131, f->minute, true, UI_SECONDARY));
    int width = RIGHT - edge - GAP;
    bool small = gfx_text_width(UI_FONT_APP, f->day, strlen(f->day), 0) > width;
    gfx_style_t day = ui_style(small ? UI_FONT_ROW_FOCUS : UI_FONT_APP, UI_FOCUS, GFX_RIGHT);
    gfx_style_t date = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_RIGHT);
    label(s, RIGHT, 110, f->day, width, &day);
    label(s, RIGHT, 129, f->day_month, width, &date);
    home_notice(s, RIGHT, 88, width, home->notice, GFX_RIGHT);
}

static void day(gfx_surface_t *s, const ui_home_t *home, const ui_face_t *f)
{
    status(s, home, home->date);
    gfx_style_t clock = ui_style(UI_FONT_CLOCK, UI_FOCUS, GFX_LEFT);
    clock.track = UI_TRACK_CLOCK;
    label(s, 11, 78, home->time, 218, &clock);
    for (int i = 0; i < 24; i++) {
        int x = 12 + i * 9, h = i < 6 || i > 21 ? 7 : 18, now = i == f->hour;
        unsigned v = now ? UI_FOCUS : i < f->hour ? UI_BAR_EMPTY : UI_STATUS;
        box(s, GFX_FX(x), GFX_FX(113 - h - now * 4), GFX_FX(6), GFX_FX(h + now * 4), GFX_FX(2), v);
    }
    if (home->notice) {
        gfx_style_t notice = ui_style(UI_FONT_VALUE_STRONG, UI_FOCUS, GFX_LEFT);
        label(s, 12, 129, home->notice, 216, &notice);
        return;
    }
    gfx_style_t hours = ui_style(UI_FONT_STATUS, UI_SECONDARY, GFX_CENTER);
    for (int i = 6; i < 24; i += 6) {
        char text[3] = {(char)('0' + i / 10), (char)('0' + i % 10), 0};
        label(s, 15 + i * 9, 129, text + (i < 10), 20, &hours);
    }
}

static void week(gfx_surface_t *s, const ui_home_t *home, const ui_face_t *f)
{
    status_notice(s, home, f->day_month);
    gfx_style_t clock = ui_style(UI_FONT_CLOCK, UI_FOCUS, GFX_LEFT);
    clock.track = UI_TRACK_CLOCK;
    label(s, 11, 76, home->time, 218, &clock);
    for (int i = 0; i < 7; i++) {
        int x = 27 + i * 31;
        bool today = i == f->today, rest = f->rest >> i & 1;
        if (today)
            box(s, GFX_FX(x - 14), GFX_FX(87), GFX_FX(28), GFX_FX(41), GFX_FX(9), UI_FOCUS);
        gfx_style_t letter =
            ui_style(UI_FONT_STATUS, today ? UI_ON_FOCUS_SECONDARY : UI_SECONDARY, GFX_CENTER);
        gfx_style_t date = ui_style(today ? UI_FONT_ROW_FOCUS : UI_FONT_ROW,
                                    today  ? UI_BACKGROUND
                                    : rest ? UI_SECONDARY
                                           : UI_FOCUS,
                                    GFX_CENTER);
        char number[3] = {(char)('0' + f->dates[i] / 10), (char)('0' + f->dates[i] % 10), 0};
        label(s, x, 102, f->letters[i], 28, &letter);
        label(s, x, 121, number + (f->dates[i] < 10), 28, &date);
    }
}

static void cities(gfx_surface_t *s, const ui_home_t *home, const ui_face_t *f)
{
    static const struct {
        int16_t x;
        gfx_align_t align;
    } column[3] = {{12, GFX_LEFT}, {120, GFX_CENTER}, {RIGHT, GFX_RIGHT}};
    status_notice(s, home, home->status.left);
    gfx_style_t here = ui_style(UI_FONT_VALUE_STRONG, UI_STATUS, GFX_CENTER);
    gfx_style_t clock = ui_style(UI_FONT_CLOCK, UI_FOCUS, GFX_CENTER);
    clock.track = UI_TRACK_CLOCK;
    label(s, 120, 35, f->here, 216, &here);
    label(s, 120, 86, home->time, 240, &clock);
    for (int i = 0; f->cities && i < 3; i++) {
        const ui_city_t *c = &f->cities[i];
        char time[6];
        gfx_style_t name = ui_style(UI_FONT_STATUS, UI_SECONDARY, column[i].align);
        gfx_style_t at = ui_style(UI_FONT_ROW_FOCUS, UI_FOCUS, column[i].align);
        label(s, column[i].x, 109, c->name, 68, &name);
        label(s, column[i].x, 126,
              ui_clock(time, ui_hour(c->hour, f->twelve), c->minute, !f->twelve), 68, &at);
    }
}

static void words(gfx_surface_t *s, const ui_home_t *home, const ui_face_t *f)
{
    int n = 0;
    while (n < 3 && f->words[n])
        n++;
    if (n == 3)
        status_notice(s, home, home->time);
    else
        status(s, home, home->time);
    gfx_style_t line = ui_style(&gfx_font_words_29, UI_FOCUS, GFX_LEFT);
    int y = n == 3 ? 52 : 129 - n * 33;
    for (int i = 0; i < n; i++)
        label(s, 10, y + i * 33, f->words[i], 220, &line);
    if (n == 3)
        return;
    gfx_style_t date = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
    gfx_style_t notice = ui_style(UI_FONT_VALUE_STRONG, UI_FOCUS, GFX_LEFT);
    label(s, 12, 126, home->notice ? home->notice : home->date, 216,
          home->notice ? &notice : &date);
}

void home_quiet(gfx_surface_t *s, const ui_home_t *home)
{
    const ui_face_t *f = home->face;
    if (!f || !home->time) {
        classic(s, home);
        return;
    }
    switch (f->look) {
    case UI_BIG:
        big(s, home, f);
        break;
    case UI_DAY:
        day(s, home, f);
        break;
    case UI_WEEK:
        week(s, home, f);
        break;
    case UI_CITIES:
        cities(s, home, f);
        break;
    case UI_HANDS:
        home_hands(s, home, f);
        break;
    case UI_WORDS:
        words(s, home, f);
        break;
    default:
        classic(s, home);
        break;
    }
}
