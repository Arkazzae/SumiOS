/* After the reference tour: the page before an app that declares hosts.
 * Weather comes through the library, from both launchers. The other cases
 * have a package made here. Pictures go to the folder in S3_RECOVERY_FRAMES. */
#pragma once
#include "recovery_preview.h"
#include "../card/volume.h"
#include "../svc/access.h"

/* svc/accounts.c, without the services. */
bool direct_app(const char *id);
bool direct_app(const char *id)
{
    (void)id;
    return false;
}

/* The emulator's build of the tour never asks. Here the owner has agreed
 * to Weather before the tour opens it. */
enum { CONSENT_STEP = 110 };
static bool consent_word(const char *id)
{
    static char work[RULES_ACCOUNT];
    size_t room;
    const os_package_t *p;
    for (unsigned page = 0; (p = s3_apps_next(&page));)
        if (!strcmp(p->id, id)) {
            const char *section = s3_apps_network(p, &room);
            bool ok = section && access_agree(id, section, room, work);
            s3_files_release();
            return ok;
        }
    return false;
}

static bool consent_key(desktop_t *d, int key)
{
    d->now += 1000000;
    return dispatch(d, key);
}

/* From the small launcher, where Weather is selected. */
static bool consent_weather(desktop_t *d)
{
    files_fixture(true);
    int k = s3_apps_find("weather");
    if (k < 0 || d->view != HOME || d->shell)
        return false;
    s3_select(d, APPS + (unsigned)k);
    /* Home, and nothing opened. */
    if (!consent_key(d, S3_KEY_ENTER) || d->view != ASKING || *s3_app_id() || !recovery_picture(d, "ask-weather") ||
        s3_home_idle(d) || consent_key(d, 'x') || !consent_key(d, GO_HOME) || d->view != HOME || *s3_app_id())
        return false;
    render(d, 0);
    compose(d, "home after the question");
    /* Without the word it opens, and asks again. */
    for (int i = 0; i < 2; ++i)
        if (!consent_key(d, S3_KEY_ENTER) || d->view != ASKING || dispatch(d, S3_KEY_ENTER) ||
            !consent_key(d, S3_KEY_ESC) || d->view != APPS || strcmp(s3_app_id(), "weather") ||
            !recovery_picture(d, "ask-without") || !consent_key(d, GO_HOME) || d->view != HOME)
            return false;
    /* With it the app opens now and from then on. */
    if (!consent_key(d, S3_KEY_ENTER) || d->view != ASKING || !consent_key(d, S3_KEY_ENTER))
        return false;
    for (int i = 0; i < 2; ++i)
        if (d->view != APPS || strcmp(s3_app_id(), "weather") || !consent_key(d, GO_HOME) || d->view != HOME ||
            !consent_key(d, S3_KEY_ENTER))
            return false;
    return consent_key(d, GO_HOME) && d->view == HOME && !*s3_app_id() && !model.started && !model.fault;
}

/* From the shell, which gets its page back. */
static bool consent_shell(desktop_t *d)
{
    files_fixture(true);
    uint8_t home[S3_HOME_BYTES];
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home);
    if (!s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES))
        return false;
    s3_home_start(d, false);
    bool polish = s3_preferences()->language[0] == 'p';
    for (int i = 0; i < 2; ++i) {
        if (!d->shell || !recovery_type(d, polish ? "pogoda" : "weather") || !consent_key(d, S3_KEY_ENTER) ||
            d->view != ASKING || !recovery_picture(d, "ask-shell") ||
            !consent_key(d, i ? GO_HOME : S3_KEY_ESC) || d->view != (i ? HOME : APPS) ||
            (!i && !consent_key(d, GO_HOME)) || d->view != HOME)
            return false;
        render(d, 0);
        compose(d, "shell after the question");
    }
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? home : NULL, had);
    s3_home_start(d, false);
    return !d->shell || (consent_key(d, GO_HOME) && !d->shell);
}

static struct {
    _Alignas(16) os_package_t package;
    char section[RULES_SECTION + 8];
} consent_pack;

static bool consent_ask(desktop_t *d, const char *label, const char *section, size_t size)
{
    static const os_app_t app;
    os_package_t *p = &consent_pack.package;
    memset(&consent_pack, 0, sizeof consent_pack);
    strcpy(p->id, "example");
    snprintf(p->name, sizeof p->name, "%s", label);
    p->header = sizeof *p;
    p->network = offsetof(__typeof__(consent_pack), section);
    p->code = sizeof consent_pack;
    memcpy(consent_pack.section, section, size);
    d->view = s3_consent_due(&app, p, d->now) ? ASKING : HOME;
    return d->view == ASKING;
}

static bool consent_cases(desktop_t *d)
{
    static const char box[] = "fserver\0ftoken*\0H{server}\0aAuthorization: Bearer {token}\0";
    static const char more[] = "fserver\0ftoken*\0H{server}\0hcdn.example.com\0Hsync.example.net\0"
                               "aAuthorization: Bearer {token}\0";
    static const char moved[] = "fserver\0ftoken*\0H{server}\0Hcdn.example.com\0Hsync.example.net\0"
                                "aAuthorization: Bearer {token}\0";
    static char work[RULES_ACCOUNT], many[RULES_SECTION];
    files_fixture(true);
    if (!consent_ask(d, "Home box", box, sizeof box) || !recovery_picture(d, "ask-account"))
        return false;
    /* The card refuses the word. */
    model.fail_write = model.writes + 1;
    if (!consent_key(d, S3_KEY_ENTER) || d->view != ASKING || !recovery_picture(d, "ask-unsaved"))
        return false;
    model.fail_write = 0;
    model.fault = false;
    files_fixture(true);
    model.disconnected = true;
    if (!consent_ask(d, "Home box", box, sizeof box) || !recovery_picture(d, "ask-no-card"))
        return false;
    files_fixture(true);
    if (!access_store("example", "server=nas.example.org\ntoken*=t\n") ||
        !access_agree("example", box, sizeof box, work) || !consent_ask(d, "Home box", more, sizeof more) ||
        !recovery_picture(d, "ask-changed") || !access_agree("example", more, sizeof more, work) ||
        !consent_ask(d, "Home box", moved, sizeof moved) || !recovery_picture(d, "ask-login"))
        return false;
    volume_private = true;
    os_file_t *f = os_open("/accounts/example.net", OS_WRITE);
    bool ok = f && os_write(f, "a\0b", 3) && os_close(f);
    volume_private = false;
    if (!ok || !consent_ask(d, "Home box", box, sizeof box) || !recovery_picture(d, "ask-broken"))
        return false;
    files_fixture(true);
    size_t at = 0;
    for (int i = 0; i < 8; ++i)
        at += (size_t)snprintf(many + at, sizeof many - at, i % 3 == 2 ? "hs%d.example.com" :
                               "hlogin.example.com.a-name-that-goes-on.and-on.region-%d.service.example.net:8443", i) + 1;
    if (!consent_ask(d, "An app with a very long name", many, at + 1) || !recovery_picture(d, "ask-long") ||
        !consent_key(d, S3_KEY_LEFT) || !consent_key(d, S3_KEY_LEFT) || !recovery_picture(d, "ask-long-left") ||
        !consent_key(d, S3_KEY_DOWN) || !recovery_picture(d, "ask-long-down"))
        return false;
    return consent_key(d, GO_HOME) && d->view == HOME;
}

static bool consent_preview(desktop_t *d)
{
    int64_t now = d->now;
    unsigned selection = d->selection;
    bool ok = consent_weather(d) && consent_shell(d) && consent_cases(d);
    s3_select(d, selection);
    d->now = now;
    files_fixture(true);
    return ok && s3_apps_find("weather") >= 0;
}
