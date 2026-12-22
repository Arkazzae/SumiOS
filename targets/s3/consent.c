/* The owner's word on the hosts of an app, asked for on the device. See
 * consent.h. The account file and the copy of the section last agreed to
 * are read into the app page, which is free until the app starts, and the
 * account is cleared from it before the page shows. */
#include "consent.h"
#include "app.h"
#include "card/files.h"
#include "gfx/assets.h"
#include "gfx/text.h"
#include "keys.h"
#include "preferences.h"
#include "svc/access.h"
#include "system/catalog.h"
#include "vault.h"
#include <string.h>

#define SMALL (&gfx_font_inter_12_600)
#define BODY (&gfx_font_inter_15_600)
enum { WHITE = 0xffff, DIM = 0xbdf7, GREEN = 0x67d5, RED = 0xfaca };
enum { LEFT = 10, RIGHT = 230, ROWS = 3 };
enum { STEP = 12 };       /* Letters that Left moves a long name by. */
enum { HOLD = 500000 };   /* An Enter in the first half second was for the launcher. */
enum { NEW_HOST = 1, NEW_ACCOUNT = 2 };
static const char dots[] = "\xe2\x80\xa6"; /* U+2026 */

typedef struct {
    const os_app_t *app;
    const os_package_t *package;
    const char *section; /* In the package, like the hosts. */
    size_t size;
    int64_t since;
    const char *host[RULES_HOSTS]; /* What is new comes first. */
    uint8_t mark[RULES_HOSTS];
    uint8_t hosts, top, shift;
    enum { AGREED, FIRST, CHANGED, NO_CARD, BROKEN } state;
    bool account; /* A needed field is empty. */
    bool failed;  /* The word did not get to the card. */
    char file[RULES_ACCOUNT], before[RULES_SECTION + 1];
} page_t;

static page_t *page(void)
{
    return (page_t *)(void *)s3_app_staging(sizeof(page_t));
}

/* Every app is asked about, also an official one. An exception goes here,
 * with access_agree, as os_http looks for the word in the account file. */
static bool agreed_already(const os_package_t *package)
{
    (void)package;
    return false;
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
    int n = access_load(c->package->id, c->file, sizeof c->file);
    if (n < 0)
        c->file[0] = 0;
    c->state = n == ACCESS_NO_CARD ? NO_CARD : n == ACCESS_BROKEN ? BROKEN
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

bool s3_consent_due(const os_app_t *app, const os_package_t *package, int64_t now)
{
    size_t room, size;
    const char *section = s3_apps_network(package, &room);
    size = section ? rules_section(section, room) : 0;
    page_t *c = size && !agreed_already(package) ? page() : NULL;
    if (!c)
        return false;
    c->app = app;
    c->package = package;
    c->section = section;
    c->size = size;
    c->since = now;
    c->failed = false;
    look(c);
    return c->state != AGREED;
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
    bool ask = c->state == FIRST || c->state == CHANGED, login = false;
    int title = RIGHT - LEFT;
    if (c->hosts > ROWS) {
        char count[] = "1-3 / 8";
        count[0] = (char)('1' + c->top);
        count[2] = (char)('0' + c->top + ROWS);
        count[6] = (char)('0' + c->hosts);
        label(s, RIGHT, 18, count, GFX_RIGHT, DIM);
        title -= width(count, sizeof count - 1) + 8;
    }
    const char *app = catalog_name(c->package, s3_preferences()->language);
    gfx_text_ellipsis(s, LEFT, 19, app, strlen(app), title,
                      &(gfx_style_t){BODY, GFX_LEFT, 0, {WHITE, 255}});
    label(s, LEFT, 35, s3_text(c->state == CHANGED ? TEXT_CARD_ASK_AGAIN : TEXT_CARD_ASK), GFX_LEFT, DIM);
    for (unsigned i = 0; i < c->hosts; ++i) {
        login |= (c->mark[i] & NEW_ACCOUNT) != 0;
        if (i >= c->top && i < c->top + (unsigned)ROWS)
            row(s, c, i, 51 + 14 * (int)(i - c->top));
    }
    text_t line = c->state == BROKEN ? TEXT_CARD_ASK_BROKEN
                : c->state == NO_CARD ? s3_card_foreign() ? TEXT_CARD_APP_FORMAT : TEXT_CARD_ASK_NO_CARD
                : c->failed ? TEXT_CARD_ASK_UNSAVED : TEXT_CARD_ASK_ALLOW;
    label(s, LEFT, 99, s3_text(line), GFX_LEFT, ask && !c->failed ? WHITE : RED);
    if (ask && (c->account || login))
        label(s, LEFT, 113, s3_text(c->account ? TEXT_CARD_ASK_ACCOUNT : TEXT_CARD_ASK_SENT), GFX_LEFT, DIM);
    label(s, LEFT, 130, s3_text(TEXT_CARD_ASK_NO), GFX_LEFT, DIM);
    label(s, RIGHT, 130, s3_text(ask ? TEXT_CARD_ASK_YES : TEXT_AGAIN), GFX_RIGHT, WHITE);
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
    s3_launched(d, s3_app_run(c->app, c->package, d->now));
}

bool s3_consent_key(desktop_t *d, const os_key_t *event)
{
    page_t *c = page();
    int key = event->code;
    if (event->kind == OS_RELEASE)
        return false;
    if (key == GO_HOME || !c) {
        d->view = HOME;
        return true;
    }
    if (key == S3_KEY_UP || key == S3_KEY_DOWN || key == S3_KEY_LEFT || key == S3_KEY_RIGHT)
        return scroll(c, key);
    if (event->kind != OS_PRESS)
        return false;
    if (key == S3_KEY_ESC) {
        start(d, c);
        return true;
    }
    if (key != S3_KEY_ENTER || d->now - c->since < HOLD)
        return false;
    /* After the write the file has to say it. Without a card or with a
     * broken file Enter looks again and agrees to nothing. */
    bool ask = c->state == FIRST || c->state == CHANGED;
    if (ask)
        access_agree(c->package->id, c->section, c->size, c->file);
    look(c);
    c->failed = ask && (c->state == FIRST || c->state == CHANGED);
    c->since = d->now;
    if (c->state == AGREED)
        start(d, c);
    return true;
}
