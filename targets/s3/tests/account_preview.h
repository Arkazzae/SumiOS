/* The desktop around the form of an account: which view gets a key and what
 * is drawn. The form itself needs the services and is a stand-in here; it
 * has tests/test_accounts.c. */
#pragma once
#include "recovery_preview.h"
#include "../account.h"

static struct {
    int over;               /* What the page over the app does with a key. */
    bool asks;              /* The app asks for the form. */
    unsigned keys, renders, covers;
} account_form;

/* As account.c: no app is open while the form is. */
static bool account_open(desktop_t *d)
{
    s3_app_close();
    d->view = FILLING;
    return true;
}

bool s3_account_listed(void)
{
    return false;
}

bool s3_account_list(desktop_t *d)
{
    return account_open(d);
}

void s3_account_first(desktop_t *d, const os_package_t *package)
{
    (void)package;
    account_open(d);
}

void s3_account_render(const desktop_t *d)
{
    (void)d;
    ++account_form.renders;
    s3_prepare_scene(NULL);
}

bool s3_account_key(desktop_t *d, const os_key_t *event)
{
    ++account_form.keys;
    if (event->code == GO_HOME)
        d->view = HOME;
    return true;
}

unsigned s3_account_typing(void)
{
    return 0;
}

int s3_account_over(desktop_t *d, const os_key_t *event)
{
    if (event->code == S3_KEY_ENTER && account_form.over == S3_ACCOUNT_DID)
        account_open(d);
    return account_form.over;
}

bool s3_account_asked(desktop_t *d)
{
    return account_form.asks && account_open(d);
}

void s3_account_cover(gfx_surface_t *s)
{
    (void)s;
    ++account_form.covers;
}

static bool account_weather(desktop_t *d)
{
    d->now += 1000000;
    return dispatch(d, S3_KEY_ENTER) && d->view == APPS && !strcmp(s3_app_id(), "weather");
}

static bool account_preview(desktop_t *d)
{
    int64_t now = d->now;
    unsigned selection = d->selection;
    files_fixture(true);
    int k = s3_apps_find("weather");
    if (k < 0 || d->view != HOME || d->shell)
        return false;
    s3_select(d, APPS + (unsigned)k);
    memset(&account_form, 0, sizeof account_form);
    /* The system may draw over every picture of the app. */
    if (!account_weather(d))
        return false;
    render(d, 0);
    compose(d, "the app under the page");
    if (!account_form.covers)
        return false;
    /* A key that the page keeps never gets to the app or to the desktop,
     * whose Esc would close the app. */
    account_form.over = S3_ACCOUNT_KEPT;
    if (dispatch(d, S3_KEY_ESC) || d->view != APPS)
        return false;
    account_form.over = S3_ACCOUNT_DID;
    if (!dispatch(d, S3_KEY_ESC) || d->view != APPS || !dispatch(d, S3_KEY_ENTER) || d->view != FILLING || *s3_app_id())
        return false;
    /* Every key is the form's, home as well, and the form is what shows. */
    render(d, 0);
    if (!account_form.renders || !dispatch(d, 'h') || !dispatch(d, S3_KEY_ESC) || d->view != FILLING ||
        account_form.keys != 2 || !dispatch(d, GO_HOME) || d->view != HOME || account_form.keys != 3)
        return false;
    /* Home closes an app below the page, whatever the page wants. */
    account_form.over = S3_ACCOUNT_KEPT;
    if (!account_weather(d) || !dispatch(d, GO_HOME) || d->view != HOME)
        return false;
    /* The app asks by itself as it handles a key. */
    account_form.over = S3_ACCOUNT_PASS;
    account_form.asks = true;
    if (!account_weather(d) || !dispatch(d, 'x') || d->view != FILLING || *s3_app_id() || !dispatch(d, GO_HOME))
        return false;
    account_form.asks = false;
    s3_select(d, selection);
    d->now = now;
    files_fixture(true);
    return d->view == HOME;
}
