/* The form for the account of an app. See account.h. All it keeps is in the
 * app page, which is free while no app is open, and is cleared when the
 * form is left. */
#include "account.h"
#include "app.h"
#include "card/apps.h"
#include "card/blocks.h"
#include "card/files.h"
#include "consent.h"
#include "direct.h"
#include "gfx/assets.h"
#include "gfx/text.h"
#include "home.h"
#include "keys.h"
#include "preferences.h"
#include "svc/rules.h"
#include "svc/settings.h"
#include "sumios/connect.h"
#include "system/catalog.h"
#include "ui/dialog.h"
#include "ui/list.h"
#include "ui/setup.h"
#include "vault.h"
#ifdef S3_WIFI
#include "wifi/system.h"
#endif
#include "account_fields.h"
#include <string.h>

/* A service has up to eight fields and a name, an app up to RULES_FIELDS. */
enum { ACCOUNT_FIELDS = 9, ACCOUNT_VALUE = 320 };
enum { LISTED = S3_LIBRARY_PAGES, SHOWN = 4, TITLE = 49 };
enum { ANSWER = 64 }; /* Where the text of settings_call begins. */
_Static_assert((int)ACCOUNT_VALUE >= (int)RULES_VALUE && (int)ACCOUNT_FIELDS > (int)RULES_FIELDS, "a field of an app");

/* The apps, the accounts of one service, one account, one of its fields, and
 * the public half of a key. */
enum { LIST, SEVERAL, FORM, EDIT, PUBLIC };
enum { NOTHING, DROP, GONE, TELL };
enum { SERVER = 8, ADDRESS = 16, LOGIN = 32 }; /* Beside the marks of rules.h. */

#define DOT "\xe2\x80\xa2" /* U+2022 */
#define DOTS DOT DOT DOT DOT DOT DOT

typedef struct {
    char name[RULES_FIELD + 1];
    uint8_t marks;
    bool kept; /* The card has a secret here, and nothing was typed over it. */
    char value[ACCOUNT_VALUE + 1];
} field_t;

typedef struct {
    uint8_t shows, dialog, choice, selected, top;
    bool over;   /* It opened from an app, which starts again. */
    bool fresh;  /* A new account. */
    bool dirty, plain;
    bool broken; /* The file is there and nobody can read it. */
    bool ends;   /* The dialog is the last word. */
    bool quiet;  /* Without a card nobody can tell which apps have one. */
    uint8_t apps, app, first; /* The list, and where it stood. */
    uint8_t accounts, account, fields;
    uint16_t cursor;
    text_t title, body; /* Of the dialog TELL. */
    text_t fault;       /* Under a field, 0 for none: that is a language's name. */
    const os_package_t *package;
    const char *section; /* NULL for a service. */
    const char *hints;
    const os_package_t *listed[LISTED];
    bool has[LISTED];
    char names[PROFILES][TITLE];
    char digest[RULES_DIGEST + 1];
    field_t field[ACCOUNT_FIELDS];
    char text[CONFIG_BYTES]; /* A service's accounts, without the secrets. */
    _Alignas(16) uint8_t call[SETTINGS_ROOM]; /* Between two calls also the text to draw. */
    gfx_scene_t scene;
    _Alignas(16) uint8_t white[GFX_W * GFX_ROWS / 2];
} account_t;

static account_t *state(void)
{
    return (account_t *)(void *)s3_app_staging(sizeof(account_t));
}

bool s3_account_listed(void)
{
    return true;
}

/* ---- The fields ---- */

static bool named(const field_t *f, const char *name)
{
    return !strcmp(f->name, name);
}

static bool needed(const field_t *f)
{
    return !(f->marks & (RULES_OPTIONAL | RULES_SWITCH));
}

/* The value of a line name=value in a text, or NULL. */
static const char *line_of(const char *text, const char *name, size_t *size)
{
    size_t n = strlen(name);
    for (const char *p = text; *p; p += strcspn(p, "\n"), p += *p == '\n')
        if (!strncmp(p, name, n) && p[n] == '=') {
            *size = strcspn(p + n + 1, "\n");
            return p + n + 1;
        }
    return NULL;
}

static void set(field_t *f, const char *value, size_t size)
{
    if (size > ACCOUNT_VALUE)
        size = 0; /* Neither side saves one like this. */
    memcpy(f->value, value, size);
    f->value[size] = 0;
}

static void declare(account_t *a, const char *name, size_t size, uint8_t marks)
{
    if (a->fields == ACCOUNT_FIELDS || size > RULES_FIELD)
        return;
    field_t *f = &a->field[a->fields++];
    vault_wipe(f, sizeof *f);
    memcpy(f->name, name, size);
    if (named(f, "password") || (!a->section && named(f, "token")))
        marks |= RULES_SECRET;
    if (!a->section && named(f, "url"))
        marks |= ADDRESS;
    if (!a->section && (named(f, "host") || named(f, "smtp")))
        marks |= SERVER;
    if (!a->section && named(f, "key"))
        marks |= LOGIN; /* The device makes it, nobody types it. */
    f->marks = marks;
}

/* The fields of an account in the order of app.json. The name of a
 * service's account comes last, as it has a usual one. */
static void declare_all(account_t *a)
{
    a->fields = 0;
    a->hints = "";
    if (a->section) {
        for (const char *p = a->section; *p == 'f'; p += strlen(p) + 1) {
            size_t n = strcspn(p + 1, "?!*");
            uint8_t marks = (uint8_t)rules_field(a->section, p + 1, n);
            for (const char *h = p; *h; h += strlen(h) + 1)
                if ((*h == 'h' || *h == 'H') && h[1] == '{' && strlen(h) == n + 3 && !memcmp(h + 2, p + 1, n))
                    marks |= SERVER;
            declare(a, p + 1, n, marks);
        }
        return;
    }
    const char *p = "";
    for (size_t i = 0; i < sizeof account_services / sizeof *account_services; ++i)
        if (!strcmp(account_services[i].id, a->package->id)) {
            p = account_services[i].fields;
            a->hints = account_services[i].hints;
        }
    while (*p) {
        size_t n = strcspn(p, " ?!");
        declare(a, p, n, p[n] == '?' ? RULES_OPTIONAL : p[n] == '!' ? RULES_SWITCH : 0);
        p += strcspn(p, " ");
        p += *p == ' ';
    }
    declare(a, "name", 4, RULES_OPTIONAL);
}

static bool single(const account_t *a)
{
    return a->section || !strcmp(a->package->id, "mail"); /* As parse() in direct.c has it. */
}

static const char head[] = "[profile]\n";

/* Account k of a service's text and its bytes. */
static char *block(char *text, unsigned k, size_t *size)
{
    char *at = text, *next;
    for (;; at = next) {
        next = strstr(at + 1, head);
        if (!next)
            next = at + strlen(at);
        if (!k--)
            break;
    }
    *size = (size_t)(next - at);
    return at;
}

static void open_form(account_t *a, unsigned k)
{
    a->fresh = !a->section && k >= a->accounts;
    a->account = (uint8_t)k;
    a->dirty = a->plain = false;
    a->fault = 0;
    a->selected = a->top = 0;
    declare_all(a);
    char *text = a->text, *end = NULL, was = 0;
    size_t size;
    if (a->fresh) {
        text = a->text + strlen(a->text);
    } else if (!a->section) {
        text = block(a->text, k, &size);
        end = text + size;
        was = *end;
        *end = 0;
    }
    for (unsigned i = 0; i < a->fields; ++i) {
        field_t *f = &a->field[i];
        const char *value = line_of(text, f->name, &size);
        if (value)
            set(f, value, size);
        if (f->marks & RULES_SECRET)
            f->kept = !a->section && line_of(text, "stored", &size);
        if (!a->section)
            continue;
        /* "name*": the card has it, saved as a secret. */
        size_t n = strlen(f->name);
        for (const char *p = text; *p; p += strcspn(p, "\n"), p += *p == '\n')
            if (!strncmp(p, f->name, n) && p[n] == '*') {
                f->marks |= RULES_SECRET;
                f->kept = true;
            }
    }
    if (end)
        *end = was;
    if (a->section)
        a->fresh = !*a->text;
    /* An empty form asks for its first field at once. */
    a->shows = a->fresh && !(a->field[0].marks & RULES_SWITCH) ? EDIT : FORM;
    a->cursor = 0;
}

/* ---- The Portal's calls ---- */

/* "id\naction\n" at the start of `call`. */
static size_t request(account_t *a, const char *action)
{
    return (size_t)snprintf((char *)a->call, SETTINGS_BODY, "%s\n%s\n", a->package->id, action);
}

/* The answer of a call without more, moved to `text`. */
static int fetch(account_t *a, const char *action, char *out, size_t cap)
{
    bool json;
    int n = settings_call(a->call, sizeof a->call, request(a, action), ANSWER, &json);
    if (n >= (int)cap)
        n = OS_TOO_LARGE;
    if (n >= 0) {
        memcpy(out, a->call + ANSWER, (size_t)n);
        out[n] = 0;
    }
    vault_wipe(a->call, sizeof a->call);
    s3_files_release();
    return n;
}

static void tell(account_t *a, text_t title, text_t body, bool ends)
{
    a->dialog = TELL;
    a->choice = 0;
    a->title = title;
    a->body = body;
    a->ends = ends;
}

static void no_card(account_t *a, bool ends)
{
    tell(a, TEXT_CARD_ACC_NO_CARD, s3_card_foreign() ? TEXT_CARD_APP_FORMAT : TEXT_CARD_ACC_NO_CARD_BODY, ends);
}

static bool add(account_t *a, size_t *at, const char *text, size_t size);

/* Whether the form has another server than the text: by other_server() of
 * direct.c, both the pin and the address are new. */
static bool moved(const account_t *a, const char *text)
{
    bool pin = false, address = false;
    for (unsigned i = 0; i < a->fields; ++i) {
        const field_t *f = &a->field[i];
        bool port = named(f, "port"), host = named(f, "host");
        if (!port && !host && !named(f, "pin"))
            continue;
        size_t size;
        const char *was = line_of(text, f->name, &size), *is = f->value;
        if (port && (!was || !size))
            was = "22", size = 2;
        if (port && !*is)
            is = "22";
        bool same = was && strlen(is) == size && !memcmp(was, is, size);
        *(port || host ? &address : &pin) |= !same;
    }
    return pin && address;
}

static field_t *login_of(account_t *a)
{
    for (unsigned i = 0; i < a->fields; ++i)
        if (a->field[i].marks & LOGIN)
            return &a->field[i];
    return NULL;
}

/* A key is for the server it was made for. One that the card has for this
 * account goes when the account gets another server. */
static bool outdated(account_t *a)
{
    field_t *f = login_of(a);
    size_t size, n;
    if (!f || !f->value[0] || a->fresh)
        return false;
    char *text = block(a->text, a->account, &size), was = text[size];
    text[size] = 0;
    const char *old = line_of(text, f->name, &n);
    bool same = old && strlen(f->value) == n && !memcmp(old, f->value, n), gone = same && moved(a, text);
    text[size] = was;
    if (gone)
        f->value[0] = 0;
    return gone;
}

/* A new key, which counts once the account is saved. */
static void make_key(account_t *a, field_t *f)
{
    bool json;
    size_t at = request(a, "key"), size;
    add(a, &at, "new", 3);
    int n = settings_call(a->call, sizeof a->call, at, ANSWER, &json);
    a->call[ANSWER + (n < 0 ? 0 : n)] = 0;
    const char *key = n > 0 ? line_of((char *)a->call + ANSWER, "key", &size) : NULL;
    s3_files_release();
    if (key) {
        set(f, key, size);
        a->dirty = true;
        a->shows = PUBLIC;
    } else if (n == SETTINGS_NO_CARD) {
        no_card(a, false);
    } else {
        tell(a, TEXT_CARD_ACC_UNSAVED, TEXT_CARD_ACC_UNSAVED_BODY, false);
    }
    vault_wipe(a->call, sizeof a->call);
}

/* What the card has for the app. False when there is nothing to show. */
static bool load(account_t *a)
{
    a->accounts = 0;
    a->broken = false;
    int n = fetch(a, a->section ? "fields" : "settings", a->text, sizeof a->text);
    if (n == SETTINGS_NO_CARD) {
        no_card(a, true);
        return false;
    }
    if (a->section && n >= 0) {
        /* The digest and the state go, and the values stay. */
        size_t size = strcspn(a->text, "\n");
        if (size != RULES_DIGEST || a->text[size] != '\n') {
            tell(a, TEXT_CARD_ACC_UNSAVED, TEXT_CARD_ACC_MOVED_BODY, true);
            return false;
        }
        memcpy(a->digest, a->text, size);
        a->digest[size] = 0;
        char *rest = a->text + size + 1;
        a->broken = !strncmp(rest, "broken", 6);
        rest += strcspn(rest, "\n");
        rest += *rest == '\n';
        memmove(a->text, rest, strlen(rest) + 1);
    } else if (n < 0) {
        a->broken = true; /* The accounts of a service, which it refuses. */
        a->text[0] = 0;
    }
    if (a->broken)
        tell(a, TEXT_CARD_ACC_BROKEN, TEXT_CARD_ACC_BROKEN_BODY, false);
    if (!a->section)
        for (const char *p = a->text; a->accounts < PROFILES && (p = strstr(p, head)); p += sizeof head - 1)
            ++a->accounts;
    for (unsigned i = 0; i < a->accounts; ++i) {
        size_t size, length;
        char *at = block(a->text, i, &size), was = at[size];
        at[size] = 0;
        const char *name = line_of(at, "name", &length);
        if (name)
            snprintf(a->names[i], sizeof a->names[i], "%.*s", (int)length, name);
        else
            a->names[i][0] = 0;
        at[size] = was;
    }
    return true;
}

/* The app's section, NULL for a service. False for an app without an account. */
static bool has_account(const os_package_t *p, const char **section)
{
    size_t room;
    *section = NULL;
    if (direct_app(p->id))
        return true;
    *section = s3_apps_network(p, &room);
    return *section && rules_section(*section, room) && **section == 'f';
}

/* Whether it may start: official, or from outside and allowed. The gate is
 * asked first, so that an official one is read once. */
static bool may_start(const os_package_t *p)
{
    return s3_apps_genuine(p) || s3_apps_may(p);
}

static bool begin(account_t *a, const os_package_t *package, const char *section)
{
    a->package = package;
    a->section = section;
    a->dialog = NOTHING;
    a->shows = FORM;
    a->fields = a->selected = a->top = 0;
    if (!section && !strcmp(package->id, "ssh"))
        fetch(a, "tidy", a->text, sizeof a->text); /* Keys of forms that nobody saved. */
    return load(a);
}

static void several(account_t *a, unsigned selected)
{
    a->shows = SEVERAL;
    a->selected = (uint8_t)selected;
    a->top = 0;
}

/* ---- The ways in ---- */

static void list_apps(account_t *a)
{
    a->shows = LIST;
    a->apps = 0;
    const os_package_t *p;
    for (unsigned at = 0; a->apps < LISTED && (p = s3_apps_next(&at));) {
        const char *section;
        if (!has_account(p, &section) || !may_start(p))
            continue;
        const char *language = s3_preferences()->language, *name = catalog_name(p, language);
        unsigned i = a->apps++;
        for (; i && strcmp(catalog_name(a->listed[i - 1], language), name) > 0; --i)
            a->listed[i] = a->listed[i - 1];
        a->listed[i] = p;
    }
    for (unsigned i = 0; i < a->apps; ++i)
        a->has[i] = settings_account(a->listed[i]->id, a->call);
    a->quiet = !s3_card_here();
    s3_files_release();
    a->selected = a->app < a->apps ? a->app : 0;
    a->top = a->first;
}

bool s3_account_list(desktop_t *d)
{
    account_t *a = blocks_lent() ? NULL : state();
    if (!a)
        return false;
    vault_wipe(a, sizeof *a);
    list_apps(a);
    if (a->quiet && a->apps)
        no_card(a, false);
    d->view = FILLING;
    return true;
}

enum { CHANGE = S3_APP_ACCOUNT_ASKED + 1 };

/* The account of the app that has just closed. */
static void open_for(desktop_t *d, const os_package_t *package, int why)
{
    account_t *a = blocks_lent() ? NULL : state();
    const char *section;
    d->view = HOME;
    if (!a || !has_account(package, &section))
        return;
    vault_wipe(a, sizeof *a);
    a->over = true;
    d->view = FILLING;
    if (!begin(a, package, section))
        return;
    bool add = why == S3_APP_ACCOUNT_ASKED && !single(a) && a->accounts < PROFILES;
    if (a->section || !a->accounts || add)
        open_form(a, a->accounts);
    else if (single(a) || (a->accounts == 1 && why == S3_APP_ACCOUNT_REFUSED))
        open_form(a, 0);
    else
        several(a, 0);
}

void s3_account_first(desktop_t *d, const os_package_t *package)
{
    open_for(d, package, S3_APP_ACCOUNT_MISSING);
}

/* The open app goes first: nothing of the form is for it. */
static bool replace_app(desktop_t *d, int why)
{
    char id[sizeof ((os_package_t *)0)->id];
    memcpy(id, s3_app_id(), strnlen(s3_app_id(), sizeof id - 1) + 1);
    id[sizeof id - 1] = 0;
    s3_app_close();
    d->lost = s3_app_lost();
    if (d->motion != MOTION_OFF)
        d->motion = MOTION_IDLE;
    s3_reselect(d);
    const os_package_t *p;
    for (unsigned at = 0; (p = s3_apps_next(&at));)
        if (!strcmp(p->id, id) && may_start(p)) {
            open_for(d, p, why);
            return true;
        }
    d->view = HOME;
    return true;
}

int s3_account_over(desktop_t *d, const os_key_t *event)
{
    int says = s3_app_account_says();
    bool press = event->kind == OS_PRESS;
    if (press && (event->code == 'a' || event->code == 'A') && event->held & OS_FN && s3_app_account_has()) {
        replace_app(d, CHANGE);
        return S3_ACCOUNT_DID;
    }
    if (!says)
        return S3_ACCOUNT_PASS;
    if (press && event->code == S3_KEY_ENTER)
        replace_app(d, says);
    else if (press && event->code == S3_KEY_ESC)
        s3_app_account(S3_APP_ACCOUNT_FINE);
    else
        return S3_ACCOUNT_KEPT;
    return S3_ACCOUNT_DID;
}

bool s3_account_asked(desktop_t *d)
{
    return s3_app_account_says() == S3_APP_ACCOUNT_ASKED && replace_app(d, S3_APP_ACCOUNT_ASKED);
}

/* ---- The ways out ---- */

static void leave(desktop_t *d, account_t *a, bool home)
{
    bool over = a->over && !home;
    vault_wipe(a, sizeof *a); /* The picture has the typed text too. */
    s3_files_release();
    if (over && d->selection >= APPS) {
        s3_launch(d); /* Still in this view, so the key held is not the app's. */
        return;
    }
    d->view = HOME;
    if (home)
        s3_home_leave();
}

/* The form is done: the app again, or the list it came from. */
static void finish(desktop_t *d, account_t *a)
{
    if (a->over) {
        leave(d, a, false);
        return;
    }
    vault_wipe(a->field, sizeof a->field);
    vault_wipe(a->white, sizeof a->white);
    list_apps(a);
    a->dialog = NOTHING;
}

/* One step back without a change. */
static void back(desktop_t *d, account_t *a)
{
    vault_wipe(a->field, sizeof a->field);
    if (a->accounts && !single(a) && a->shows != SEVERAL)
        several(a, a->account < a->accounts ? a->account : a->accounts);
    else
        finish(d, a);
}

/* ---- Saving ---- */

/* What a service calls an account that has no name: its server. */
static const char *usual(const account_t *a, size_t *size)
{
    *size = 0;
    for (unsigned i = 0; i < a->fields; ++i) {
        const field_t *f = &a->field[i];
        const char *at = f->value;
        if (!(f->marks & (ADDRESS | SERVER)) && !named(f, "repo"))
            continue;
        if (!strncmp(at, "https://", 8))
            at += 8;
        *size = f->marks & ADDRESS ? strcspn(at, "/?") : strlen(at);
        *size = *size < TITLE ? *size : TITLE - 1;
        return at;
    }
    return "";
}

static void trim(char *text)
{
    size_t n = strlen(text), from = strspn(text, " ");
    while (n > from && text[n - 1] == ' ')
        --n;
    memmove(text, text + from, n - from);
    text[n - from] = 0;
}

/* What somebody means is what the service takes. */
static void tidy(account_t *a, field_t *f)
{
    char *v = f->value;
    if (f->marks & (RULES_SECRET | RULES_SWITCH))
        return;
    trim(v);
    size_t n = strlen(v);
    const char *start = f->marks & ADDRESS && n && !strstr(v, "://") ? "https://"
                      : !a->section && named(f, "pin") && n == 43 && !strchr(v, ':') ? "SHA256:" : "";
    if (*start && n + strlen(start) <= ACCOUNT_VALUE) {
        memmove(v + strlen(start), v, n + 1);
        memcpy(v, start, strlen(start));
    }
    if (f->marks & SERVER) {
        if (!strncmp(v, "https://", 8))
            memmove(v, v + 8, strlen(v + 8) + 1);
        n = strlen(v);
        if (n && v[n - 1] == '/')
            v[n - 1] = 0;
    }
}

static void edit(account_t *a, unsigned i, text_t fault)
{
    a->selected = (uint8_t)i;
    a->cursor = (uint16_t)strlen(a->field[i].value);
    a->fault = fault;
    a->plain = false;
    a->shows = a->field[i].marks & (RULES_SWITCH | LOGIN) ? FORM : EDIT;
}

static text_t reason(account_t *a, const field_t *f)
{
    return !f->value[0] ? named(f, "password") && login_of(a) ? TEXT_CARD_ACC_EITHER : TEXT_CARD_ACC_NEED : f->marks & ADDRESS ? TEXT_CARD_ACC_BAD_URL
         : f->marks & SERVER ? TEXT_CARD_ACC_BAD_HOST : named(f, "port") ? TEXT_CARD_ACC_BAD_PORT
         : named(f, "repo") ? TEXT_CARD_ACC_BAD_REPO : named(f, "pin") ? TEXT_CARD_ACC_BAD_PIN : TEXT_CARD_ACC_BAD;
}

/* The first field that has to change, by the service's own rules, or -1. */
static int wrong(const account_t *a)
{
    const char *names[ACCOUNT_FIELDS], *values[ACCOUNT_FIELDS];
    for (unsigned i = 0; i < a->fields; ++i) {
        const field_t *f = &a->field[i];
        size_t size;
        uint16_t port;
        if (needed(f) && !f->value[0] && !f->kept)
            return (int)i;
        if (a->section && f->marks & SERVER && f->value[0] && !rules_host(f->value, strlen(f->value), &size, &port))
            return (int)i;
        names[i] = f->name;
        /* The card has one that was fine, and a name comes by itself. */
        bool given = f->kept || (!a->section && named(f, "name"));
        values[i] = given && !f->value[0] ? "-" : f->value;
    }
    const char *name = settings_fault(a->package->id, names, values, a->fields);
    for (unsigned i = 0; name && i < a->fields; ++i)
        if (named(&a->field[i], name))
            return (int)i;
    return -1;
}

static bool add(account_t *a, size_t *at, const char *text, size_t size)
{
    if (*at + size >= SETTINGS_BODY - 1)
        return false;
    memcpy(a->call + *at, text, size);
    *at += size;
    return true;
}

static bool add_line(account_t *a, size_t *at, const char *name, const char *value)
{
    return add(a, at, name, strlen(name)) && add(a, at, "=", 1) && add(a, at, value, strlen(value)) &&
           add(a, at, "\n", 1);
}

static bool add_keep(account_t *a, size_t *at, unsigned i)
{
    char digit[2] = {(char)('0' + i), 0};
    return add_line(a, at, "keep", digit);
}

/* Another account of the service, with its secret left where it is. */
static bool add_other(account_t *a, size_t *at, unsigned i)
{
    static const char stored[] = "stored=1\n";
    size_t size;
    const char *text = block(a->text, i, &size), *mark = strstr(text, stored);
    if (!mark || mark >= text + size)
        return add(a, at, text, size);
    size_t before = (size_t)(mark - text), after = before + sizeof stored - 1;
    const char *secret = !strcmp(a->package->id, "github") ? "token" : "password";
    return add(a, at, text, before) && add(a, at, text + after, size - after) && add_line(a, at, secret, "") &&
           add_keep(a, at, i);
}

static bool add_this(account_t *a, size_t *at)
{
    bool keep = false;
    if (!a->section && !add(a, at, head, sizeof head - 1))
        return false;
    for (unsigned i = 0; i < a->fields; ++i) {
        const field_t *f = &a->field[i];
        const char *value = f->value;
        bool kept = f->kept && !*value;
        char name[TITLE];
        if (a->section && kept)
            continue; /* Without a line it stays. */
        if (!a->section && named(f, "name") && !*value) {
            size_t size;
            const char *from = usual(a, &size);
            snprintf(name, sizeof name, "%.*s", (int)size, from);
            value = name;
        }
        if (f->marks & RULES_SWITCH && !*value)
            value = "0";
        keep |= kept;
        if (!add_line(a, at, f->name, value))
            return false;
    }
    return !keep || add_keep(a, at, a->account);
}

/* The whole text of the app's accounts with this one as typed, or without
 * it. 0 or an error of settings_call. */
static int store(account_t *a, bool with)
{
    bool json;
    size_t at;
    if (a->section) {
        if ((!with || a->broken) && fetch(a, "forget", (char *)a->white, 1))
            return s3_card_here() ? OS_FAILED_REQUEST : SETTINGS_NO_CARD;
        if (!with)
            return 0;
        at = request(a, "fill");
        if (!add(a, &at, a->digest, RULES_DIGEST) || !add(a, &at, "\n", 1) || !add_this(a, &at))
            return OS_TOO_LARGE;
    } else {
        /* The others are named by their places, so nobody may have moved them. */
        int n = a->broken ? 0 : fetch(a, "settings", (char *)a->white, CONFIG_BYTES);
        if (n < 0)
            return n == SETTINGS_NO_CARD ? n : OS_IN_USE;
        if (!a->broken && strcmp((char *)a->white, a->text))
            return OS_IN_USE;
        /* Docker's files go with their places in the list. */
        if (!with && !a->broken && !strcmp(a->package->id, "docker")) {
            const char place = (char)('1' + a->account);
            at = request(a, "drop");
            add(a, &at, &place, 1);
            n = settings_call(a->call, sizeof a->call, at, SETTINGS_BODY, &json);
            s3_files_release();
            return n;
        }
        at = request(a, "save");
        unsigned count = a->fresh ? a->accounts + 1u : a->accounts;
        for (unsigned i = 0; i < count; ++i)
            if (i != a->account ? !add_other(a, &at, i) : with && !add_this(a, &at))
                return OS_TOO_LARGE;
    }
    int n = settings_call(a->call, sizeof a->call, at, SETTINGS_BODY, &json);
    s3_files_release();
    return n;
}

static unsigned rows_of(const account_t *a)
{
    return a->shows == LIST ? a->apps
         : a->shows == SEVERAL ? a->accounts + (a->accounts < PROFILES ? 1u : 0u)
         : !a->fields ? 0 /* Only the reason why shows. */
         : a->fields + (a->fresh && !a->broken ? 1u : 2u);
}

static void show(account_t *a)
{
    /* As in Settings: the next row shows too, if there is one. */
    int to = a->selected, count = (int)rows_of(a), last = count > SHOWN ? count - SHOWN : 0;
    int top = a->top > to ? to : a->top < to + 2 - SHOWN ? to + 2 - SHOWN : a->top;
    a->top = (uint8_t)(top > last ? last : top);
}

static void save(desktop_t *d, account_t *a, bool with)
{
    a->dialog = NOTHING;
    a->fault = 0;
    int at = with ? wrong(a) : -1;
    if (at >= 0) {
        edit(a, (unsigned)at, reason(a, &a->field[at]));
        return;
    }
    if (with && outdated(a)) {
        a->selected = (uint8_t)(login_of(a) - a->field);
        a->shows = FORM;
        show(a);
        tell(a, TEXT_CARD_ACC_AGAIN_KEY, TEXT_CARD_ACC_AGAIN_KEY_BODY, false);
        return;
    }
    int n = store(a, with);
    vault_wipe(a->call, sizeof a->call);
    if (!n) {
        finish(d, a);
    } else if (n == SETTINGS_NO_CARD) {
        no_card(a, false);
    } else if (n == OS_CHANGED) {
        /* A stored secret goes only where it went before. */
        int secret = -1;
        for (int i = a->fields; i--;)
            if (a->field[i].kept && !a->field[i].value[0]) {
                a->field[i].kept = false;
                secret = i;
            }
        if (secret >= 0)
            edit(a, (unsigned)secret, TEXT_CARD_ACC_AGAIN);
        else
            tell(a, TEXT_CARD_ACC_UNSAVED, TEXT_CARD_ACC_MOVED_BODY, true);
    } else {
        tell(a, TEXT_CARD_ACC_UNSAVED, n == OS_TOO_LARGE ? TEXT_CARD_ACC_LONG_BODY : n == OS_DENIED ? TEXT_CARD_ACC_BAD
             : n == OS_IN_USE ? TEXT_CARD_ACC_MOVED_BODY : TEXT_CARD_ACC_UNSAVED_BODY, n == OS_IN_USE);
    }
}

/* ---- The picture ---- */

static text_t label_of(const account_t *a, const field_t *f, bool *known)
{
    static const struct {
        const char *name;
        uint16_t text;
    } labels[] = {
        {"name", TEXT_CARD_ACC_NAME}, {"host", TEXT_CARD_ACC_HOST}, {"server", TEXT_CARD_ACC_HOST},
        {"port", TEXT_CARD_ACC_PORT}, {"user", TEXT_CARD_ACC_USER}, {"password", TEXT_CARD_ACC_PASSWORD},
        {"token", TEXT_CARD_ACC_TOKEN}, {"url", TEXT_CARD_ACC_URL}, {"repo", TEXT_CARD_ACC_REPO},
        {"smtp", TEXT_CARD_ACC_SMTP}, {"send", TEXT_CARD_ACC_SEND}, {"from", TEXT_CARD_ACC_FROM},
        {"actions", TEXT_CARD_ACC_ACTIONS}, {"control", TEXT_CARD_ACC_CONTROL}, {"root", TEXT_CARD_ACC_ROOT},
        {"upload", TEXT_CARD_ACC_UPLOAD}, {"implicit", TEXT_CARD_ACC_IMPLICIT}, {"pin", TEXT_CARD_ACC_PIN},
        {"key", TEXT_CARD_ACC_KEY},
    };
    *known = true;
    if (f->marks & LOGIN)
        return TEXT_CARD_ACC_SSH_KEY;
    if (!strcmp(a->package->id, "mail") && named(f, "host"))
        return TEXT_CARD_ACC_IMAP;
    for (size_t i = 0; i < sizeof labels / sizeof *labels; ++i)
        if (named(f, labels[i].name))
            return (text_t)labels[i].text;
    *known = false;
    return TEXT_CARD_ACC_NAME;
}

/* A field that only an app knows goes by its own name. */
static const char *label(const account_t *a, const field_t *f)
{
    bool known;
    text_t text = label_of(a, f, &known);
    return known ? s3_text(text) : f->name;
}

/* What an empty field would be, or how one looks. The text goes to `out`. */
static const char *hint(const account_t *a, const field_t *f, char *out, size_t cap)
{
    size_t size;
    const char *text;
    if (!a->section && named(f, "name")) {
        text = usual(a, &size);
    } else if ((text = line_of(a->hints, f->name, &size))) {
        if (size > 8 && !strncmp(text, "https://", 8)) {
            text += 8; /* It comes by itself. */
            size -= 8;
        }
    } else if (f->marks & SERVER) {
        text = "server.example.com";
        size = strlen(text);
    } else {
        text = "";
    }
    snprintf(out, cap, "%.*s", *text ? (int)size : 0, text);
    return *out || !(f->marks & RULES_OPTIONAL) ? out : s3_text(TEXT_CARD_ACC_OPTIONAL);
}

/* The value in a row of the form. */
static const char *shown(const account_t *a, const field_t *f, char *out, size_t cap)
{
    if (f->marks & LOGIN)
        return s3_text(f->value[0] ? TEXT_CARD_ACC_SEE : TEXT_CARD_ACC_MAKE);
    if (f->marks & RULES_SECRET && f->value[0])
        return DOTS;
    if (f->value[0])
        return f->marks & ADDRESS && !strncmp(f->value, "https://", 8) ? f->value + 8 : f->value;
    if (f->kept)
        return s3_text(TEXT_CARD_ACC_STORED);
    if (needed(f))
        return s3_text(TEXT_CARD_ACC_UNSET);
    /* A usual value is what an empty field means, an example is not. */
    return named(f, "name") || named(f, "port") || named(f, "root") ? hint(a, f, out, cap)
                                                                   : s3_text(TEXT_CARD_ACC_OPTIONAL);
}

static const char *app_name(const account_t *a)
{
    return catalog_name(a->package, s3_preferences()->language);
}

static void draw_list(gfx_surface_t *s, const account_t *a, const ui_status_t *status)
{
    char text[SHOWN][72];
    ui_row_t rows[SHOWN];
    unsigned n = 0, count = rows_of(a);
    for (unsigned i = a->top; i < count && n < SHOWN; ++i, ++n) {
        rows[n] = (ui_row_t){0};
        if (a->shows == LIST) {
            rows[n].label = catalog_name(a->listed[i], s3_preferences()->language);
            rows[n].value = a->quiet ? NULL : s3_text(a->has[i] ? TEXT_CARD_ACC_SET : TEXT_CARD_ACC_UNSET);
        } else if (a->shows == SEVERAL) {
            rows[n].label = i < a->accounts ? a->names[i] : s3_text(TEXT_CARD_ACC_ADD);
        } else if (i < a->fields) {
            const field_t *f = &a->field[i];
            rows[n].label = label(a, f);
            if (f->marks & RULES_SWITCH)
                rows[n].toggle = f->value[0] == '1' ? UI_SWITCH_ON : UI_SWITCH_OFF;
            else
                rows[n].value = shown(a, f, text[n], sizeof text[n]);
        } else {
            rows[n].label = s3_text(i == a->fields ? TEXT_CARD_ACC_SAVE : TEXT_CARD_ACC_REMOVE);
        }
    }
    ui_list(s, &(ui_list_t){.status = *status, .title = a->shows == LIST ? s3_text(TEXT_CARD_ACC_TITLE) : app_name(a),
                            .rows = rows, .count = (int)n, .selected = a->selected - a->top});
    if (!n && a->shows == LIST) {
        const char *none = s3_text(TEXT_CARD_ACC_EMPTY);
        gfx_style_t style = ui_style(UI_FONT_VALUE, UI_SECONDARY, GFX_CENTER);
        gfx_text(s, GFX_W / 2, 76, none, strlen(none), &style);
    }
}

static void draw_field(gfx_surface_t *s, account_t *a, const ui_status_t *status)
{
    const field_t *f = &a->field[a->selected];
    char example[72], *masked = (char *)a->call;
    bool secret = f->marks & RULES_SECRET;
    ui_field_t view = {
        .status = *status, .title = label(a, f), .icon = secret ? &gfx_icon_lock : &gfx_icon_text,
        .text = f->value, .cursor = a->cursor,
        .hint = f->kept ? DOTS : hint(a, f, example, sizeof example),
    };
    if (secret && !a->plain) {
        size_t n = 0;
        view.cursor = 0;
        for (size_t i = 0; f->value[i]; ++i) {
            if ((f->value[i] & 0xc0) == 0x80)
                continue;
            if (i < a->cursor)
                view.cursor += 3;
            memcpy(masked + n, DOT, 3);
            n += 3;
        }
        masked[n] = 0;
        view.text = masked;
    }
    text_t line = f->kept && !f->value[0] ? TEXT_CARD_ACC_KEPT : secret ? TEXT_CARD_ACC_PLAIN
                : named(f, "pin") ? TEXT_CARD_ACC_ABOUT_PIN
                : named(f, "smtp") ? TEXT_CARD_ACC_ABOUT_SMTP : named(f, "name") ? TEXT_CARD_ACC_ABOUT_NAME
                : !named(f, "host") ? 0 : !strcmp(a->package->id, "mail") ? TEXT_CARD_ACC_ABOUT_IMAP
                : !strcmp(a->package->id, "docker") ? TEXT_CARD_ACC_ABOUT_DOCKER : 0;
    if (a->section && !secret)
        line = 0;
    if (a->fault)
        line = a->fault;
    view.line = line ? s3_text(line) : NULL;
    view.alert = a->fault != 0;
    view.note = s3_text(!secret ? TEXT_CARD_ACC_NEXT : a->plain ? TEXT_CARD_ACC_HIDE : TEXT_CARD_ACC_SHOW);
    ui_field(s, &view);
}

/* The line for the server, whole. The rows are short enough for the space in
 * front of its last word to stay inside one. */
static void draw_public(gfx_surface_t *s, account_t *a, const ui_status_t *status)
{
    enum { ROW = 26, TOP = 44, STEP = 15 };
    char line[sizeof SSH_KEY_LINE SSH_KEY_COMMENT + SSH_KEY_TAIL];
    const char *tail = strchr(a->field[a->selected].value, ' ');
    snprintf(line, sizeof line, "%s%s%s", SSH_KEY_LINE, tail ? tail + 1 : "", SSH_KEY_COMMENT);
    ui_field(s, &(ui_field_t){.status = *status, .title = s3_text(TEXT_CARD_ACC_PUBLIC), .line = "", .note = ""});
    gfx_style_t mono = ui_style(&gfx_font_mono_13, UI_FOCUS, GFX_LEFT), first = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT),
                second = ui_style(UI_FONT_VALUE, UI_SECONDARY, GFX_LEFT);
    size_t left = strlen(line);
    for (unsigned i = 0; left; ++i) {
        size_t n = left < ROW ? left : ROW;
        gfx_text(s, 12, TOP + STEP * (int)i, line + ROW * i, n, &mono);
        left -= n;
    }
    const char *add_to = s3_text(TEXT_CARD_ACC_PUBLIC_LINE), *keys = s3_text(TEXT_CARD_ACC_PUBLIC_KEYS);
    gfx_text(s, 12, 108, add_to, strlen(add_to), &first);
    gfx_text(s, 12, 126, keys, strlen(keys), &second);
}

static void draw_dialog(gfx_surface_t *s, const account_t *a)
{
    ui_dialog_t dialog = {.selected = a->choice};
    if (a->dialog == TELL) {
        dialog.title = s3_text(a->title);
        dialog.body = s3_text(a->body);
        dialog.choices[0] = "OK";
    } else {
        bool drop = a->dialog == DROP;
        dialog.title = s3_text(drop ? TEXT_CARD_ACC_DROP : TEXT_CARD_ACC_GONE);
        dialog.body = s3_text(drop ? TEXT_CARD_ACC_DROP_BODY : TEXT_CARD_ACC_GONE_BODY);
        dialog.choices[0] = s3_text(drop ? TEXT_CARD_ACC_STAY : TEXT_CARD_ACC_CANCEL);
        dialog.choices[1] = s3_text(drop ? TEXT_CARD_ACC_LEAVE : TEXT_CARD_ACC_YES);
    }
    gfx_rect(s, 0, 0, GFX_W, GFX_H, (gfx_ink_t){UI_BACKGROUND, UI_DIM_ALPHA});
    ui_dialog(s, &dialog);
}

void s3_account_render(const desktop_t *d)
{
    account_t *a = state();
    if (!a) {
        s3_prepare_scene(NULL);
        return;
    }
    gfx_surface_t s;
    vault_wipe(a->white, sizeof a->white);
    gfx_surface_init(&s, a->white, GFX_W, GFX_H, GFX_WHITE4);
    ui_status_t status = {.battery = d->battery < 0 ? UINT8_MAX : (uint8_t)d->battery};
#ifdef S3_WIFI
    status.wifi = s3_home_bars();
#endif
    if (a->shows == EDIT)
        draw_field(&s, a, &status);
    else if (a->shows == PUBLIC)
        draw_public(&s, a, &status);
    else
        draw_list(&s, a, &status);
    if (a->dialog)
        draw_dialog(&s, a);
    a->scene = (gfx_scene_t){.white = a->white};
    s3_prepare_scene(&a->scene);
}

void s3_account_cover(gfx_surface_t *s)
{
    int says = s3_app_account_says();
    if (says != S3_APP_ACCOUNT_MISSING && says != S3_APP_ACCOUNT_REFUSED)
        return;
    bool none = says == S3_APP_ACCOUNT_MISSING;
    const char *const lines[] = {
        s3_app_name(), s3_text(none ? TEXT_CARD_ACC_NONE : TEXT_CARD_ACC_REFUSED),
        s3_text(none ? TEXT_CARD_ACC_NONE_KEYS : TEXT_CARD_ACC_REFUSED_KEYS),
    };
    static const uint8_t ys[] = {56, 78, 111};
    gfx_clear(s, 0);
    for (unsigned i = 0; i < 3; ++i)
        gfx_text(s, GFX_W / 2, ys[i], lines[i], strlen(lines[i]),
                 &(gfx_style_t){i ? &gfx_font_inter_12_600 : &gfx_font_inter_15_600, GFX_CENTER, 0,
                                {i == 2 ? 0xbdf7 : 0xffff, 255}});
}

/* ---- The keys ---- */

unsigned s3_account_typing(void)
{
    const account_t *a = state();
    return a && a->shows == EDIT && !a->dialog ? a->selected + 1u : 0;
}

static size_t most(const account_t *a, const field_t *f)
{
    if (a->section)
        return RULES_VALUE;
    return f->marks & ADDRESS ? 320 : f->marks & RULES_SECRET ? 256 : named(f, "name") ? 48 : named(f, "port") ? 5
         : named(f, "root") ? 150 : named(f, "user") ? 120 : 128;
}

static bool continues(char c)
{
    return (c & 0xc0) == 0x80;
}

static bool type(account_t *a, field_t *f, const os_key_t *event)
{
    char c[3], *v = f->value;
    size_t at = a->cursor, to = at, length = strlen(v), n = os_key_text(event, c);
    switch (event->code) {
    case S3_KEY_LEFT:
        while (to && continues(v[--to]))
            ;
        break;
    case S3_KEY_RIGHT:
        while (to < length && continues(v[++to]))
            ;
        break;
    case S3_KEY_BACKSPACE:
        if (!length && f->kept && !needed(f) && event->kind == OS_PRESS) {
            f->kept = false; /* An optional secret goes with one more. */
            return a->dirty = true;
        }
        while (to && continues(v[--to]))
            ;
        break;
    case OS_KEY_DELETE:
        while (at < length && continues(v[++at]))
            ;
        break;
    default:
        if (!n || length + n > most(a, f))
            return false;
        memmove(v + at + n, v + at, length - at + 1);
        memcpy(v + at, c, n);
        vault_wipe(c, sizeof c);
        a->cursor = (uint16_t)(at + n);
        a->fault = 0;
        return a->dirty = true;
    }
    if (to == a->cursor && at == a->cursor)
        return false;
    if (event->code == S3_KEY_BACKSPACE || event->code == OS_KEY_DELETE) {
        memmove(v + to, v + at, length - at + 1);
        vault_wipe(v + length - (at - to), at - to);
        a->dirty = true;
        a->fault = 0;
    }
    a->cursor = (uint16_t)to;
    return true;
}

static bool edit_key(desktop_t *d, account_t *a, const os_key_t *event)
{
    unsigned i = a->selected;
    field_t *f = &a->field[i];
    int key = event->code;
    bool press = event->kind == OS_PRESS;
    if (key == S3_KEY_TAB) {
        if (!press || !(f->marks & RULES_SECRET))
            return false;
        a->plain = !a->plain;
        return true;
    }
    if (key == S3_KEY_ESC || key == S3_KEY_ENTER || key == S3_KEY_UP || key == S3_KEY_DOWN) {
        if (!press || (key == S3_KEY_UP && !i))
            return false;
        tidy(a, f);
        a->fault = 0;
        a->plain = false;
        if (key == S3_KEY_ESC && a->fresh && !a->dirty) {
            back(d, a);
            return true;
        }
        a->shows = FORM;
        a->selected = (uint8_t)(key == S3_KEY_ESC ? i : key == S3_KEY_UP ? i - 1 : i + 1);
        if (key != S3_KEY_ESC && a->selected < a->fields)
            edit(a, a->selected, 0);
        show(a);
        return true;
    }
    return type(a, f, event);
}

static bool dialog_key(desktop_t *d, account_t *a, const os_key_t *event)
{
    int key = event->code;
    if (event->kind != OS_PRESS)
        return false;
    if (a->dialog != TELL && (key == S3_KEY_LEFT || key == S3_KEY_RIGHT)) {
        uint8_t to = key == S3_KEY_RIGHT;
        bool moved = to != a->choice;
        a->choice = to;
        return moved;
    }
    if (key != S3_KEY_ESC && key != S3_KEY_ENTER)
        return false;
    int dialog = a->dialog;
    a->dialog = NOTHING;
    if (dialog == TELL && a->ends)
        finish(d, a);
    else if (dialog == DROP && key == S3_KEY_ENTER && a->choice)
        back(d, a);
    else if (dialog == GONE && key == S3_KEY_ENTER && a->choice)
        save(d, a, false);
    return true;
}

static void ask(account_t *a, int dialog)
{
    a->dialog = (uint8_t)dialog;
    a->choice = 0;
}

static void enter(desktop_t *d, account_t *a)
{
    unsigned i = a->selected;
    if (a->shows == LIST) {
        const char *section;
        a->app = a->selected;
        a->first = a->top;
        if (!has_account(a->listed[i], &section) || !begin(a, a->listed[i], section))
            return;
        if (a->accounts && !single(a))
            several(a, 0);
        else
            open_form(a, 0);
    } else if (a->shows == SEVERAL) {
        open_form(a, i);
    } else if (i == a->fields) {
        save(d, a, true);
    } else if (i > a->fields) {
        ask(a, GONE);
    } else if (a->field[i].marks & RULES_SWITCH) {
        a->field[i].value[0] = a->field[i].value[0] == '1' ? '0' : '1';
        a->field[i].value[1] = 0;
        a->dirty = true;
    } else if (!(a->field[i].marks & LOGIN)) {
        edit(a, i, 0);
    } else if (a->field[i].value[0]) {
        a->shows = PUBLIC;
    } else {
        make_key(a, &a->field[i]);
    }
}

bool s3_account_key(desktop_t *d, const os_key_t *event)
{
    account_t *a = state();
    int key = event->code;
    if (event->kind == OS_RELEASE)
        return false;
    if (!a) {
        d->view = HOME;
        s3_home_leave();
        return true;
    }
    if (key == GO_HOME) {
        leave(d, a, true);
        return true;
    }
    if (a->dialog)
        return dialog_key(d, a, event);
    if (a->shows == EDIT)
        return edit_key(d, a, event);
    if (a->shows == PUBLIC) {
        if (event->kind != OS_PRESS || (key != S3_KEY_ESC && key != S3_KEY_ENTER && key != S3_KEY_BACKSPACE))
            return false;
        if (key == S3_KEY_BACKSPACE) {
            a->field[a->selected].value[0] = 0;
            a->dirty = true;
        }
        a->shows = FORM;
        return true;
    }
    int to = a->selected + (key == S3_KEY_DOWN) - (key == S3_KEY_UP);
    if (to != a->selected) {
        if (to < 0 || to >= (int)rows_of(a))
            return false;
        a->selected = (uint8_t)to;
        show(a);
        return true;
    }
    if (event->kind != OS_PRESS)
        return false;
    bool slide = a->shows == FORM && a->selected < a->fields && a->field[a->selected].marks & RULES_SWITCH &&
                 (key == S3_KEY_LEFT || key == S3_KEY_RIGHT);
    if (key == S3_KEY_ESC) {
        if (a->shows == LIST)
            leave(d, a, false);
        else if (a->shows == FORM && a->dirty)
            ask(a, DROP);
        else
            back(d, a);
        return true;
    }
    if ((key != S3_KEY_ENTER && !slide) || !rows_of(a))
        return false;
    enter(d, a);
    return true;
}
