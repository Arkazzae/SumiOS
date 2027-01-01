/* The owner's word on the hosts of an app, asked for on the device, and the
 * list of all such apps for Settings. See consent.h. The account file and
 * the copy of the section last agreed to are read into the app page, which
 * is free until an app starts, and the account is cleared from it before
 * the page shows. */
#include "account.h"
#include "consent.h"
#include "app.h"
#include "card/blocks.h"
#include "card/files.h"
#include "gfx/assets.h"
#include "gfx/text.h"
#include "home.h"
#include "keys.h"
#include "preferences.h"
#include "svc/access.h"
#include "svc/toolkit.h"
#include "system/catalog.h"
#include "ui/list.h"
#include "vault.h"
#ifdef S3_WIFI
#include "wifi/system.h"
#endif
#include <string.h>

#define SMALL (&gfx_font_inter_12_600)
#define BODY (&gfx_font_inter_15_600)
enum { WHITE = 0xffff, DIM = 0xbdf7, GREEN = 0x67d5, RED = 0xfaca };
enum { LEFT = 10, RIGHT = 230, ROWS = 3 };
enum { STEP = 12 };       /* Letters that Left moves a long name by. */
enum { HOLD = 500000 };   /* An Enter in the first half second was for the launcher. */
enum { NEW_HOST = 1, NEW_ACCOUNT = 2 };
static const char dots[] = "\xe2\x80\xa6"; /* U+2026 */

/* The page before an app, one app of the list, and the list. */
enum { ASKS, ONE, LIST };

typedef struct {
    uint8_t shows;
    const os_app_t *app; /* NULL for one of the list. */
    const os_package_t *package;
    const char *section; /* In the package, like the hosts. */
    size_t size;
    int64_t since;
    const char *host[RULES_HOSTS]; /* What is new comes first. */
    uint8_t mark[RULES_HOSTS];
    uint8_t hosts, top, shift;
    enum { AGREED, FIRST, CHANGED, NO_CARD, BROKEN } state;
    access_word_t word;
    bool official; /* The gate's verdict. */
    bool account;  /* A needed field is empty. */
    bool failed;   /* The word was not saved, */
    bool device;   /* and that on the device, not on the card. */
    char file[RULES_ACCOUNT], before[RULES_SECTION + 1];
} page_t;

/* The list and its own picture, in the same memory. The page comes first. */
enum { LISTED = S3_LIBRARY_PAGES, SHOWN = 4 };
typedef struct {
    page_t page;
    uint8_t count, selected, top;
    bool allowed[LISTED], official[LISTED];
    const os_package_t *package[LISTED];
    gfx_scene_t scene;
    _Alignas(16) uint8_t white[GFX_W * GFX_ROWS / 2];
} list_t;

static list_t *list(void)
{
    return (list_t *)(void *)s3_app_staging(sizeof(list_t));
}

static page_t *page(void)
{
    list_t *l = list();
    return l ? &l->page : NULL;
}

/* The app's section, if it declares one that os_http takes. */
static size_t declared(const os_package_t *package, const char **section)
{
    size_t room;
    *section = s3_apps_network(package, &room);
    return *section ? rules_section(*section, room) : 0;
}

/* The auth header of a section, or its end. */
static const char *auth(const char *section)
{
    while (*section && *section != 'a')
        section += strlen(section) + 1;
    return section;
}

/* What is new about a host since the section agreed to before. */
static uint8_t news(const page_t *c, const char *host)
{
    bool same = !strcmp(auth(c->section), auth(c->before));
    for (const char *p = c->before; *p; p += strlen(p) + 1)
        if ((*p == 'h' || *p == 'H') && !strcmp(p + 1, host + 1))
            return *host == 'H' && !(*p == 'H' && same) ? NEW_ACCOUNT : 0;
    return *host == 'H' ? NEW_HOST | NEW_ACCOUNT : NEW_HOST;
}

static void look(page_t *c)
{
    char digest[RULES_DIGEST + 1];
    access_digest(c->section, c->size, digest);
    c->word = access_word(c->package->id, c->section, c->official);
    /* What the owner took back is asked for as if there was no file. */
    int n = c->word == ACCESS_ORDINARY ? access_load(c->package->id, c->file, sizeof c->file) : -1;
    if (n < 0)
        c->file[0] = 0;
    c->state = c->word == ACCESS_ALLOWED ? AGREED
             : n == ACCESS_NO_CARD ? NO_CARD : n == ACCESS_BROKEN ? BROKEN
             : rules_agreed(c->file, digest) ? AGREED
             : !strncmp(c->file, "agreed ", 7) ? CHANGED : FIRST;
    if (c->state != CHANGED || !access_before(c->package->id, c->file, c->before))
        c->before[0] = 0;
    c->account = false;
    for (const char *p = c->section; *p == 'f'; p += strlen(p) + 1) {
        size_t length = strcspn(p + 1, "?!*"), size;
        bool secret;
        if (!(rules_field(c->section, p + 1, length) & (RULES_OPTIONAL | RULES_SWITCH)) &&
            !rules_value(c->file, p + 1, length, &size, &secret))
            c->account = true;
    }
    vault_wipe(c->file, sizeof c->file);
    s3_files_release();
    c->hosts = c->top = c->shift = 0;
    for (int fresh = 1; fresh >= 0; --fresh)
        for (const char *p = c->section; *p; p += strlen(p) + 1) {
            if (*p != 'h' && *p != 'H')
                continue;
            uint8_t mark = c->before[0] ? news(c, p) : 0;
            if ((mark != 0) != fresh)
                continue;
            c->host[c->hosts] = p;
            c->mark[c->hosts++] = mark;
        }
}

static void fill(page_t *c, int shows, const os_package_t *package, const char *section, size_t size,
                 bool official, int64_t now)
{
    c->shows = (uint8_t)shows;
    c->app = NULL;
    c->package = package;
    c->section = section;
    c->size = size;
    c->official = official;
    c->since = now;
    c->failed = c->device = false;
    look(c);
}

bool s3_consent_due(const os_app_t *app, const os_package_t *package, bool *official, int64_t now)
{
    const char *section;
    size_t size = declared(package, &section);
    /* The gate reads the whole package, so it is asked only where its
     * verdict counts. Toolkit, Sushi and Torch (app.h) want it
     * too, and they have no section. */
    *official = ((size && rules_fixed(section)) || !strcmp(package->id, SVC_TOOLKIT) ||
                 !strcmp(package->id, S3_SUSHI) || !strcmp(package->id, S3_TORCH)) &&
                s3_apps_genuine(package);
    if (!size || access_word(package->id, section, *official) == ACCESS_ALLOWED)
        return false;
    page_t *c = page();
    if (!c)
        return false;
    fill(c, ASKS, package, section, size, *official, now);
    c->app = app;
    return c->state != AGREED;
}

/* ---- The list ---- */

#ifdef HOST /* The tour has to be the emulator's, which has no list. */
bool s3_consent_shown;
bool s3_consent_listed(void)
{
    return s3_consent_shown;
}
#else
bool s3_consent_listed(void)
{
    return true;
}
#endif

static const char *app_name(const os_package_t *package)
{
    return catalog_name(package, s3_preferences()->language);
}

/* What may start is official or allowed by the owner. Other packages are left
 * out, as in the Portal. The gate is asked first, so that an official one is
 * read once. */
bool s3_consent_list(desktop_t *d)
{
    list_t *l = blocks_lent() ? NULL : list();
    if (!l)
        return false;
    l->count = l->selected = l->top = 0;
    const os_package_t *p;
    for (unsigned at = 0; l->count < LISTED && (p = s3_apps_next(&at));) {
        const char *section;
        size_t size = declared(p, &section);
        if (!size)
            continue;
        bool official = s3_apps_genuine(p);
        if (!official && !s3_apps_may(p))
            continue;
        fill(&l->page, LIST, p, section, size, official, d->now);
        unsigned i = l->count++;
        for (; i && strcmp(app_name(l->package[i - 1]), app_name(p)) > 0; --i) {
            l->package[i] = l->package[i - 1];
            l->allowed[i] = l->allowed[i - 1];
            l->official[i] = l->official[i - 1];
        }
        l->package[i] = p;
        l->allowed[i] = l->page.state == AGREED;
        l->official[i] = official;
    }
    l->page.shows = LIST;
    d->view = ASKING;
    return true;
}

bool s3_consent_render(const desktop_t *d)
{
    list_t *l = list();
    if (!l || l->page.shows != LIST)
        return false;
    gfx_surface_t s;
    memset(l->white, 0, sizeof l->white);
    gfx_surface_init(&s, l->white, GFX_W, GFX_H, GFX_WHITE4);
    ui_row_t rows[SHOWN];
    int n = 0;
    for (unsigned i = l->top; i < l->count && n < SHOWN; ++i)
        rows[n++] = (ui_row_t){.label = app_name(l->package[i]),
                               .value = s3_text(l->allowed[i] ? TEXT_CARD_NET_ON : TEXT_CARD_NET_OFF)};
    ui_status_t status = {.battery = d->battery < 0 ? UINT8_MAX : (uint8_t)d->battery};
#ifdef S3_WIFI
    status.wifi = s3_home_bars();
#endif
    ui_list(&s, &(ui_list_t){.status = status, .title = s3_text(TEXT_CARD_NET), .rows = rows,
                             .count = n, .selected = l->selected - l->top});
    if (!n) {
        const char *none = s3_text(TEXT_CARD_NET_NONE);
        gfx_style_t style = ui_style(UI_FONT_VALUE, UI_SECONDARY, GFX_CENTER);
        gfx_text(&s, GFX_W / 2, 76, none, strlen(none), &style);
    }
    l->scene = (gfx_scene_t){.white = l->white};
    s3_prepare_scene(&l->scene);
    return true;
}

/* ---- The picture ---- */

static int width(const char *text, size_t n)
{
    return gfx_text_width(SMALL, text, n, 0);
}

static void label(gfx_surface_t *s, int x, int y, const char *text, gfx_align_t align, unsigned color)
{
    gfx_text(s, x, y, text, strlen(text), &(gfx_style_t){SMALL, align, 0, {(uint16_t)color, 255}});
}

static const char *name(const char *host)
{
    if (host[1] == '*')
        return s3_text(TEXT_CARD_ASK_WEB);
    if (host[1] == '+')
        return s3_text(TEXT_CARD_ASK_SEND);
    return host[1] == '{' ? s3_text(TEXT_CARD_ASK_SERVER) : host + 1;
}

static const char *tag(uint8_t mark)
{
    return !mark ? "" : s3_text(mark == NEW_HOST ? TEXT_CARD_ASK_NEW : mark == NEW_ACCOUNT ?
                                TEXT_CARD_ASK_LOGIN : TEXT_CARD_ASK_BOTH);
}

static int room(uint8_t mark)
{
    return RIGHT - LEFT - (mark ? width(tag(mark), strlen(tag(mark))) + 8 : 0);
}

/* Where the shown part of a name begins. The end says whose server it is,
 * so it is the start that a long name loses, until Left asks for it. */
static size_t begin(const page_t *c, unsigned i)
{
    const char *text = name(c->host[i]);
    size_t at = strlen(text);
    int left = room(c->mark[i]);
    if (width(text, at) <= left)
        return 0;
    left -= width(dots, 3);
    while (at && (left -= width(text + at - 1, 1)) >= 0)
        --at;
    return at > (size_t)c->shift * STEP ? at - (size_t)c->shift * STEP : 0;
}

static void row(gfx_surface_t *s, const page_t *c, unsigned i, int y)
{
    const char *text = name(c->host[i]);
    size_t at = begin(c, i);
    int x = LEFT, left = room(c->mark[i]);
    if (at) {
        label(s, x, y, dots, GFX_LEFT, DIM);
        x += width(dots, 3);
        left -= width(dots, 3);
    }
    gfx_text_ellipsis(s, x, y, text + at, strlen(text + at), left,
                      &(gfx_style_t){SMALL, GFX_LEFT, 0, {WHITE, 255}});
    label(s, RIGHT, y, tag(c->mark[i]), GFX_RIGHT, GREEN);
}

void s3_consent_draw(gfx_surface_t *s)
{
    gfx_clear(s, 0);
    const page_t *c = page();
    if (!c)
        return;
    bool ask = c->state == FIRST || c->state == CHANGED, one = c->shows == ONE, login = false;
    int title = RIGHT - LEFT;
    if (c->hosts > ROWS) {
        char count[] = "1-3 / 8";
        count[0] = (char)('1' + c->top);
        count[2] = (char)('0' + c->top + ROWS);
        count[6] = (char)('0' + c->hosts);
        label(s, RIGHT, 18, count, GFX_RIGHT, DIM);
        title -= width(count, sizeof count - 1) + 8;
    }
    const char *app = app_name(c->package);
    gfx_text_ellipsis(s, LEFT, 19, app, strlen(app), title,
                      &(gfx_style_t){BODY, GFX_LEFT, 0, {WHITE, 255}});
    label(s, LEFT, 35, s3_text(c->state == CHANGED ? TEXT_CARD_ASK_AGAIN :
                                one ? TEXT_CARD_NET_SERVERS : TEXT_CARD_ASK), GFX_LEFT, DIM);
    for (unsigned i = 0; i < c->hosts; ++i) {
        login |= (c->mark[i] & NEW_ACCOUNT) != 0;
        if (i >= c->top && i < c->top + (unsigned)ROWS)
            row(s, c, i, 51 + 14 * (int)(i - c->top));
    }
    text_t line = c->state == BROKEN ? TEXT_CARD_ASK_BROKEN
                : c->state == NO_CARD ? s3_card_foreign() ? TEXT_CARD_APP_FORMAT : TEXT_CARD_ASK_NO_CARD
                : c->failed ? c->device ? TEXT_CARD_NET_UNSAVED : TEXT_CARD_ASK_UNSAVED
                : !one ? TEXT_CARD_ASK_ALLOW : ask ? TEXT_CARD_NET_DENIED
                : c->word == ACCESS_ALLOWED ? TEXT_CARD_NET_OFFICIAL : TEXT_CARD_NET_AGREED;
    bool fine = (ask || c->state == AGREED) && !c->failed;
    label(s, LEFT, 99, s3_text(line), GFX_LEFT, fine ? WHITE : RED);
    if (ask && (c->account || login))
        label(s, LEFT, 113, s3_text(c->account ? TEXT_CARD_ASK_ACCOUNT : TEXT_CARD_ASK_SENT), GFX_LEFT, DIM);
    label(s, LEFT, 130, s3_text(one ? TEXT_BACK : TEXT_CARD_ASK_NO), GFX_LEFT, DIM);
    label(s, RIGHT, 130, s3_text(ask ? TEXT_CARD_ASK_YES : c->state == AGREED ? TEXT_CARD_NET_TAKE :
                                 TEXT_AGAIN), GFX_RIGHT, WHITE);
}

/* ---- The keys ---- */

static bool scroll(page_t *c, int key)
{
    if (key == S3_KEY_UP || key == S3_KEY_DOWN) {
        int top = c->top + (key == S3_KEY_DOWN ? 1 : -1);
        if (top < 0 || top + ROWS > c->hosts)
            return false;
        c->top = (uint8_t)top;
        c->shift = 0; /* The ends first. */
        return true;
    }
    if (key == S3_KEY_RIGHT) {
        if (!c->shift)
            return false;
        --c->shift;
        return true;
    }
    for (unsigned i = c->top; i < c->hosts && i < c->top + (unsigned)ROWS; ++i)
        if (begin(c, i)) {
            ++c->shift;
            return true;
        }
    return false;
}

/* `c` is the app's or the arena's after this. */
static void start(desktop_t *d, const page_t *c)
{
    s3_launched(d, s3_app_run(c->app, c->package, c->official, d->now));
}

static bool list_key(desktop_t *d, list_t *l, const os_key_t *event)
{
    int key = event->code, to = l->selected + (key == S3_KEY_DOWN) - (key == S3_KEY_UP);
    if (to != l->selected) {
        if (to < 0 || to >= l->count)
            return false;
        l->selected = (uint8_t)to;
        /* As in Settings: the next row shows too, if there is one. */
        int last = l->count > SHOWN ? l->count - SHOWN : 0;
        int top = l->top > to ? to : l->top < to + 2 - SHOWN ? to + 2 - SHOWN : l->top;
        l->top = (uint8_t)(top > last ? last : top);
        return true;
    }
    if (event->kind != OS_PRESS || (key != S3_KEY_ESC && (key != S3_KEY_ENTER || !l->count)))
        return false;
    if (key == S3_KEY_ESC) {
        d->view = HOME;
        return true;
    }
    const char *section;
    size_t size = declared(l->package[l->selected], &section);
    fill(&l->page, ONE, l->package[l->selected], section, size, l->official[l->selected], d->now);
    return true;
}

bool s3_consent_key(desktop_t *d, const os_key_t *event)
{
    page_t *c = page();
    int key = event->code;
    if (event->kind == OS_RELEASE)
        return false;
    if (key == GO_HOME || !c) {
        d->view = HOME;
        s3_home_leave();
        return true;
    }
    list_t *l = c->shows == ASKS ? NULL : list();
    if (c->shows == LIST)
        return list_key(d, l, event);
    if (key == S3_KEY_UP || key == S3_KEY_DOWN || key == S3_KEY_LEFT || key == S3_KEY_RIGHT)
        return scroll(c, key);
    if (event->kind != OS_PRESS)
        return false;
    if (key == S3_KEY_ESC) {
        if (l) {
            l->allowed[l->selected] = c->state == AGREED;
            c->shows = LIST;
        } else {
            start(d, c);
        }
        return true;
    }
    if (key != S3_KEY_ENTER || d->now - c->since < HOLD)
        return false;
    /* After the write the file or the list has to say it. Without a card or
     * with a broken file Enter looks again and changes nothing. */
    bool ask = c->state == FIRST || c->state == CHANGED, take = c->state == AGREED;
    c->device = c->word != ACCESS_ORDINARY;
    if (take)
        access_withdraw(c->package->id, c->word, c->file);
    else if (ask && c->word == ACCESS_TAKEN)
        access_allow(c->package->id);
    else if (ask)
        access_agree(c->package->id, c->section, c->size, c->file);
    look(c);
    c->failed = take ? c->state == AGREED : ask && (c->state == FIRST || c->state == CHANGED);
    c->since = d->now;
    if (c->state == AGREED && !l && c->account)
        s3_account_first(d, c->package); /* It could do nothing yet. */
    else if (c->state == AGREED && !l)
        start(d, c);
    return true;
}
