/* The owner's word on an app from outside SumiOS, asked for on the device,
 * and the list of the allowed builds for Settings. See sideload.h. All of it
 * is in the app page, which is free until an app starts. */
#include "sideload.h"
#include "app.h"
#include "card/apps.h"
#include "card/blocks.h"
#include "card/files.h"
#include "card/permit.h"
#include "consent.h"
#include "gfx/assets.h"
#include "gfx/text.h"
#include "home.h"
#include "keys.h"
#include "notify.h"
#include "preferences.h"
#include "system/catalog.h"
#include "ui/dialog.h"
#include "ui/list.h"
#ifdef S3_CARD
#include "net/portal.h"
#endif
#include <string.h>

#define SMALL (&gfx_font_inter_12_600)
#define BODY (&gfx_font_inter_15_600)
enum { WHITE = 0xffff, DIM = 0xbdf7, RED = 0xfaca };
enum { LEFT = 10, RIGHT = 230 };
enum { HOLD = 500000 }; /* An Enter in the first half second was for the launcher. */
enum { SHA = 32, DIGITS = 8, NAME = 64, SHOWN = 4 };

/* The page before an app, one build of the list, and the list. */
enum { ASKS, ONE, LIST };
enum { NOTHING, TURNS_ON, STOPS, UNSAVED }; /* The dialog over the list. */

typedef struct {
    uint8_t shows;
    uint8_t seen; /* Pictures of the question so far, up to 2, see waits. */
    bool failed;  /* The last answer was not saved. */
    bool replaces, flash, titled;
    int64_t since;
    char name[NAME], id[16], version[16], old[16];
    uint8_t sha256[SHA], installed[SHA];
} page_t;

/* The list and its own picture, in the same memory. The page comes first. */
typedef struct {
    page_t page;
    uint8_t builds, rows, selected, top, dialog, choice;
    bool on, asks;
    uint8_t build[PERMIT_MAX];                 /* Of each row below the switches. */
    const os_package_t *package[PERMIT_MAX];   /* In flash, or NULL. */
    uint8_t sha256[PERMIT_MAX][SHA];           /* The owner's list, the newest first. */
    gfx_scene_t scene;
    _Alignas(16) uint8_t white[GFX_W * GFX_ROWS / 2];
} list_t;
_Static_assert(sizeof(list_t) <= OS_APP_PAGE - S3_APPS_STATE, "the list in the app page");

static list_t *list(void)
{
    return (list_t *)(void *)s3_app_staging(sizeof(list_t));
}

static page_t *page(void)
{
    list_t *l = list();
    return l ? &l->page : NULL;
}

/* As much of a name as fits, without a character cut in two. */
static void take_name(page_t *c, const char *name)
{
    size_t n = strlen(name);
    if (n >= sizeof c->name)
        for (n = sizeof c->name - 1; n && ((uint8_t)name[n] & 0xc0) == 0x80; --n) {
        }
    memcpy(c->name, name, n);
    c->name[n] = 0;
}

static const os_package_t *in_flash(const char *id)
{
    const os_package_t *p;
    for (unsigned at = 0; (p = s3_apps_next(&at));)
        if (!strcmp(p->id, id))
            return p;
    return NULL;
}

/* ---- The question ---- */

bool s3_sideload_asks(const s3_apps_question_t *question, int64_t now)
{
    const s3_apps_question_t copy = *question, *q = &copy; /* It lies where the page goes. */
    page_t *c = page();
    if (!c)
        return false;
    memset(c, 0, sizeof *c);
    c->shows = ASKS;
    c->since = now;
    memcpy(c->id, q->id, sizeof c->id);
    memcpy(c->version, q->version, sizeof c->version);
    memcpy(c->sha256, q->sha256, SHA);
    c->replaces = q->replaces;
    c->flash = q->flash;
    c->titled = q->titled;
    if (q->replaces)
        memcpy(c->installed, q->installed, SHA);
    int k = s3_apps_find(c->id);
    const char *name = k < 0 ? NULL : s3_apps_app(k, s3_preferences()->language).name;
    take_name(c, name ? name : c->id);
    const os_package_t *p = c->replaces ? in_flash(c->id) : NULL;
    if (p)
        memcpy(c->old, p->version, sizeof c->old);
    return true;
}

/* Whether an Enter comes too early to be an answer. The card's file was read
 * before the page came, for up to a second, and a key pressed meanwhile is
 * handled after that, with a later time. So the half second begins with the
 * second picture, which is in a pass of its own, when the first is on the
 * glass. */
static bool waits(const page_t *c, int64_t now)
{
    return (c->shows == ASKS && c->seen < 2) || now - c->since < HOLD;
}

/* Whether flash has these bytes under this id. */
static bool arrived(const char *id, const uint8_t *sha256)
{
    const os_package_t *p = in_flash(id);
    uint8_t sha[SHA];
    if (p)
        s3_apps_digest(p, sha);
    return p && !memcmp(sha, sha256, SHA);
}

/* The app again by its id, as the library may have moved it. The page is the
 * library's meanwhile. The word stays only if the build got to flash. If it
 * did not fit, `older` opens the one in flash that may start. */
static bool allow(desktop_t *d, page_t *c, bool older)
{
    if (blocks_lent()) /* It would not open, and the list stays as it is. */
        return s3_launched(d, S3_APPS_NO_CARD);
    permit_try_t how;
    uint8_t installed[SHA];
    char id[sizeof c->id];
    bool replaces = c->replaces;
    older = older && c->flash;
    memcpy(id, c->id, sizeof id);
    memcpy(installed, c->installed, SHA);
    if (!permit_try(c->sha256, replaces ? installed : NULL, &how)) {
        c->failed = true;
        c->since = d->now;
        return true;
    }
    int k = s3_apps_find(id), answer = k < 0 ? S3_APPS_GONE : s3_app_open_only(k, how.added, d->now);
    if (answer != S3_APPS_READY && answer != S3_APPS_WAIT && answer != S3_APP_ASKS && !arrived(id, how.added)) {
        permit_undo(&how);
        /* The library is back at the build before. Any other question is about
         * a file that has changed. */
        const page_t *q = answer == S3_APP_ALLOWS ? page() : NULL;
        if (answer == S3_APPS_FULL || (q && replaces && !memcmp(q->sha256, installed, SHA))) {
            answer = s3_card_here() ? S3_APPS_FULL : S3_APPS_NO_CARD;
            s3_files_release();
            k = older ? s3_apps_find(id) : -1;
            if (k >= 0)
                answer = s3_app_open_flash(k, d->now);
        }
    }
    return s3_launched(d, answer);
}

/* An official app is in flash, and this build would get its place and all that
 * it saved. That is no new app. */
static bool ousts(const page_t *c)
{
    const os_package_t *p = c->replaces ? in_flash(c->id) : NULL;
    return p && s3_apps_official(p->id, p->size, c->installed);
}

/* Only once for a start: a file that changes meanwhile gets the page. */
bool s3_sideload_answers(desktop_t *d)
{
    page_t *c = page();
    return !c || permit_asks() || ousts(c) || allow(d, c, true);
}

/* ---- The list ---- */

bool s3_sideload_listed(void)
{
    return true;
}

static const char *app_name(const os_package_t *package)
{
    return catalog_name(package, s3_preferences()->language);
}

static void add(list_t *l, unsigned at, unsigned build, const os_package_t *package)
{
    l->build[at] = (uint8_t)build;
    l->package[at] = package;
}

static void read_switches(list_t *l)
{
    l->on = permit_on();
    l->asks = permit_asks();
}

/* The rows above the builds: the switch, and the one for the question while
 * apps from outside may start. */
static int heads(const list_t *l)
{
    return l->on ? 2 : 1;
}

/* The allowed builds in flash by name, then the others, the newest first. A
 * build that has become official is no longer one of them. */
static void read_list(list_t *l)
{
    uint32_t seen = 0;
    _Static_assert(PERMIT_MAX <= 32, "a bit for each build");
    read_switches(l);
    l->rows = l->builds = 0;
    while (l->builds < PERMIT_MAX && permit_at(l->builds, l->sha256[l->builds]))
        ++l->builds;
    const os_package_t *p;
    for (unsigned at = 0; l->builds && (p = s3_apps_next(&at));) {
        uint8_t sha[SHA];
        unsigned b = 0;
        s3_apps_digest(p, sha);
        while (b < l->builds && memcmp(l->sha256[b], sha, SHA))
            ++b;
        if (b == l->builds || seen & 1u << b)
            continue;
        seen |= 1u << b;
        if (s3_apps_official(p->id, p->size, sha))
            continue;
        unsigned i = l->rows++;
        for (; i && strcmp(app_name(l->package[i - 1]), app_name(p)) > 0; --i)
            add(l, i, l->build[i - 1], l->package[i - 1]);
        add(l, i, b, p);
    }
    for (unsigned b = 0; b < l->builds; ++b)
        if (!(seen & 1u << b))
            add(l, l->rows++, b, NULL);
}

/* As in Settings: the next row shows too, if there is one. */
static void show(list_t *l, int to)
{
    int count = heads(l) + l->rows, last = count > SHOWN ? count - SHOWN : 0;
    int top = l->top > to ? to : l->top < to + 2 - SHOWN ? to + 2 - SHOWN : l->top;
    l->selected = (uint8_t)to;
    l->top = (uint8_t)(top > last ? last : top);
}

/* The same row after a build went, or the last one. */
static void stay(list_t *l)
{
    int last = heads(l) + l->rows - 1;
    show(l, l->selected > last ? last : l->selected);
}

bool s3_sideload_list(desktop_t *d)
{
    list_t *l = blocks_lent() ? NULL : list();
    if (!l)
        return false;
    memset(&l->page, 0, sizeof l->page);
    l->page.shows = LIST;
    l->selected = l->top = l->dialog = l->choice = 0;
    read_list(l);
    d->view = ALLOWING;
    return true;
}

static void digits(char out[DIGITS + 1], const uint8_t *sha)
{
    for (unsigned i = 0; i < DIGITS; ++i)
        out[i] = "0123456789abcdef"[sha[i / 2] >> (i % 2 ? 0 : 4) & 15];
    out[DIGITS] = 0;
}

bool s3_sideload_render(desktop_t *d)
{
    list_t *l = list();
    if (l && l->page.shows == ASKS && l->page.seen < 2) {
        l->page.since = d->now;
        if (++l->page.seen < 2)
            d->next_draw = d->now;
    }
    if (!l || l->page.shows != LIST)
        return false;
    gfx_surface_t s;
    memset(l->white, 0, sizeof l->white);
    gfx_surface_init(&s, l->white, GFX_W, GFX_H, GFX_WHITE4);
    char text[SHOWN][DIGITS + 1];
    ui_row_t rows[SHOWN];
    int n = 0, first = heads(l);
    for (int i = l->top; i < first + l->rows && n < SHOWN; ++i, ++n) {
        const os_package_t *p = i < first ? NULL : l->package[i - first];
        rows[n] = (ui_row_t){0};
        if (i < first) {
            rows[n].label = s3_text(i ? TEXT_CARD_OUT_ASK : TEXT_CARD_OUT_SWITCH);
            rows[n].toggle = (i ? l->asks : l->on) ? UI_SWITCH_ON : UI_SWITCH_OFF;
        } else if (p) {
            rows[n].label = app_name(p);
            rows[n].value = p->version;
        } else {
            digits(text[n], l->sha256[l->build[i - first]]);
            rows[n].label = s3_text(TEXT_CARD_OUT_GONE);
            rows[n].value = text[n];
        }
    }
    ui_status_t status = {.battery = d->battery < 0 ? UINT8_MAX : (uint8_t)d->battery};
#ifdef S3_WIFI
    status.wifi = s3_home_bars();
#endif
    ui_list(&s, &(ui_list_t){.status = status, .title = s3_text(TEXT_CARD_OUT), .rows = rows,
                             .count = n, .selected = l->selected - l->top});
    if (l->dialog) {
        bool on = l->dialog == TURNS_ON, asks = l->dialog != UNSAVED;
        gfx_rect(&s, 0, 0, GFX_W, GFX_H, (gfx_ink_t){UI_BACKGROUND, UI_DIM_ALPHA});
        ui_dialog(&s, &(ui_dialog_t){
            .title = s3_text(on ? TEXT_CARD_OUT_SWITCH_ASK : asks ? TEXT_CARD_OUT_QUIET :
                             l->selected ? TEXT_CARD_OUT : TEXT_CARD_OUT_SWITCH),
            .body = s3_text(on ? TEXT_CARD_OUT_WARNING : asks ? TEXT_CARD_OUT_QUIET_WARNING : TEXT_CARD_NET_UNSAVED),
            .choices = {asks ? s3_text(TEXT_CARD_OUT_NOT_NOW) : "OK",
                        asks ? s3_text(on ? TEXT_CARD_OUT_TURN_ON : TEXT_CARD_OUT_TURN_OFF) : NULL},
            .selected = l->choice,
        });
    }
    l->scene = (gfx_scene_t){.white = l->white};
    s3_prepare_scene(&l->scene);
    return true;
}

/* ---- The picture of a page ---- */

static int width(const char *text)
{
    return gfx_text_width(SMALL, text, strlen(text), 0);
}

static void label(gfx_surface_t *s, int x, int y, const char *text, gfx_align_t align, unsigned color)
{
    gfx_text(s, x, y, text, strlen(text), &(gfx_style_t){SMALL, align, 0, {(uint16_t)color, 255}});
}

static void line(gfx_surface_t *s, int y, text_t text, unsigned color)
{
    label(s, LEFT, y, s3_text(text), GFX_LEFT, color);
}

void s3_sideload_draw(gfx_surface_t *s)
{
    gfx_clear(s, 0);
    const page_t *c = page();
    if (!c || c->shows == LIST)
        return;
    label(s, RIGHT, 19, c->version, GFX_RIGHT, DIM);
    gfx_text_ellipsis(s, LEFT, 19, c->name, strlen(c->name),
                      RIGHT - LEFT - (*c->version ? width(c->version) + 8 : 0),
                      &(gfx_style_t){BODY, GFX_LEFT, 0, {WHITE, 255}});
    if (c->shows == ONE) {
        char sha[DIGITS + 1];
        digits(sha, c->sha256);
        line(s, 35, TEXT_CARD_OUT_ALLOWED, DIM);
        label(s, LEFT, 57, sha, GFX_LEFT, WHITE);
        line(s, 71, TEXT_CARD_OUT_REMOVE_1, DIM);
        line(s, 85, TEXT_CARD_OUT_REMOVE_2, DIM);
    } else {
        /* Under the id of an official app it may be an old version of that. */
        line(s, 35, c->titled ? TEXT_CARD_OUT_VERSION : TEXT_CARD_OUT_FROM, DIM);
        if (c->titled)
            line(s, 49, TEXT_CARD_OUT_UPDATE, DIM);
        line(s, c->titled ? 68 : 57, TEXT_CARD_OUT_ACCESS, WHITE);
        line(s, c->titled ? 82 : 71, TEXT_CARD_OUT_TRUST, DIM);
        line(s, 113, TEXT_CARD_OUT_BUILD, DIM);
        if (c->replaces && !c->failed) {
            line(s, 99, TEXT_CARD_OUT_REPLACES, DIM);
            label(s, LEFT + width(s3_text(TEXT_CARD_OUT_REPLACES)) + width(" "), 99, c->old, GFX_LEFT, DIM);
        }
    }
    if (c->failed)
        line(s, 99, TEXT_CARD_NET_UNSAVED, RED);
    line(s, 130, c->shows == ONE ? TEXT_BACK : c->flash ? TEXT_CARD_OUT_OLD : TEXT_CARD_OUT_NO, DIM);
    label(s, RIGHT, 130, s3_text(c->shows == ONE ? TEXT_CARD_OUT_REMOVE : TEXT_CARD_ASK_YES), GFX_RIGHT, WHITE);
}

/* ---- The keys ---- */

static bool dialog_key(list_t *l, int key)
{
    if (l->dialog != UNSAVED && (key == S3_KEY_LEFT || key == S3_KEY_RIGHT)) {
        uint8_t to = key == S3_KEY_RIGHT;
        bool moved = to != l->choice;
        l->choice = to;
        return moved;
    }
    if (key != S3_KEY_ESC && key != S3_KEY_ENTER)
        return false;
    bool yes = l->dialog != UNSAVED && key == S3_KEY_ENTER && l->choice;
    bool saved = !yes || (l->dialog == TURNS_ON ? permit_switch(true) : permit_ask(false));
    l->dialog = saved ? NOTHING : UNSAVED;
    l->choice = 0;
    read_switches(l);
    return true;
}

static bool list_key(desktop_t *d, list_t *l, const os_key_t *event)
{
    int key = event->code, to = l->selected + (key == S3_KEY_DOWN) - (key == S3_KEY_UP);
    if (l->dialog)
        return event->kind == OS_PRESS && dialog_key(l, key);
    if (to != l->selected) {
        if (to < 0 || to >= heads(l) + l->rows)
            return false;
        show(l, to);
        return true;
    }
    if (event->kind != OS_PRESS || (key != S3_KEY_ESC && key != S3_KEY_ENTER))
        return false;
    if (key == S3_KEY_ESC) {
        d->view = HOME;
        return true;
    }
    int i = l->selected - heads(l);
    if (i < 0) {
        /* Less care needs a word first, more care does not. */
        l->choice = 0;
        if (!l->selected)
            l->dialog = !l->on ? TURNS_ON : permit_switch(false) ? NOTHING : UNSAVED;
        else
            l->dialog = l->asks ? STOPS : permit_ask(true) ? NOTHING : UNSAVED;
        read_switches(l);
        return true;
    }
    const os_package_t *p = l->package[i];
    page_t *c = &l->page;
    memset(c, 0, sizeof *c);
    c->shows = ONE;
    c->since = d->now;
    memcpy(c->sha256, l->sha256[l->build[i]], SHA);
    take_name(c, p ? app_name(p) : s3_text(TEXT_CARD_OUT_GONE));
    if (p) {
        memcpy(c->id, p->id, sizeof c->id);
        memcpy(c->version, p->version, sizeof c->version);
    }
    return true;
}

/* Out of flash first: a build that is off the list and still there would only
 * be asked about again. */
static void take_away(desktop_t *d, list_t *l)
{
    page_t *c = &l->page;
    const os_package_t *p = *c->id ? in_flash(c->id) : NULL;
    uint8_t sha[SHA];
    bool gone = true;
#ifdef S3_CARD
    s3_portal_yield(); /* It writes where an install does. */
#endif
    if (p) {
        s3_apps_digest(p, sha);
        if (!memcmp(sha, c->sha256, SHA)) {
            gone = s3_apps_remove(c->id);
            if (gone)
                s3_notify_gone(c->id); /* Nor do its reminders come any more. */
        }
        s3_reselect(d);
    }
    if (!gone || !permit_drop(c->sha256)) {
        c->failed = true;
        c->since = d->now;
        return;
    }
    c->shows = LIST;
    read_list(l);
    stay(l);
}

bool s3_sideload_key(desktop_t *d, const os_key_t *event)
{
    list_t *l = list();
    int key = event->code;
    if (event->kind == OS_RELEASE)
        return false;
    if (key == GO_HOME || !l) {
        d->view = HOME;
        s3_home_leave();
        return true;
    }
    page_t *c = &l->page;
    if (c->shows == LIST)
        return list_key(d, l, event);
    if (event->kind != OS_PRESS)
        return false;
    if (key == S3_KEY_ESC && c->shows == ONE) {
        c->shows = LIST;
        read_list(l); /* A removal that failed halfway changed it. */
        stay(l);
        return true;
    }
    if (key == S3_KEY_ESC) {
        int k = c->flash ? s3_apps_find(c->id) : -1;
        if (k < 0)
            d->view = HOME;
        else
            s3_launched(d, s3_app_open_flash(k, d->now));
        return true;
    }
    if (key != S3_KEY_ENTER || waits(c, d->now))
        return false;
    if (c->shows == ONE)
        take_away(d, l);
    else
        allow(d, c, false);
    return true;
}
