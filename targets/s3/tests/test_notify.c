/* Notifications on the board, over the real inbox, store, civil time and
 * banner: who gets a banner, a tone and light, and what a restart leaves. */
#include "../banner.h"
#include "../card/apps.h"
#include "../civil.h"
#include "../home.h"
#include "../lock.h"
#include "../notify.h"
#include "../preferences.h"
#include "../pcm.h"
#include "../store.h"
#include "../voice.h"
#include "gfx/assets.h"
#include "system/catalog.h"
#include "test.h"

#include <string.h>

enum { NOON = 1798545600 }; /* A day in 2026, noon in UTC. */
#define SECOND INT64_C(1000000)

const char *os_language(void)
{
    return s3_preferences()->language;
}

/* --- The system around it --- */

static const char *open_app = "";
static bool playing, capture, input, shown, shut;
static unsigned tones, told, generation = 1;
static desktop_t d;

const char *s3_app_id(void) { return open_app; }
bool s3_app_playing(void) { return playing; }
bool s3_voice_capture(void) { return capture; }
bool s3_pcm_input(void) { return input; }
bool s3_home_notices_shown(void) { return shown; }
void s3_home_notices(void) { ++told; }
bool s3_locked(void) { return shut; }
void os_tone(unsigned hz, unsigned ms) { tones += hz && ms; }
uint32_t s3_apps_generation(void) { return generation; }

static struct {
    os_package_t head;
    uint8_t icon[8];
} tea = {.head = {.id = "tea", .icon = sizeof(os_package_t)}}, plain = {.head = {.id = "plain"}};

const os_package_t *s3_apps_next(unsigned *page)
{
    return *page == 0 ? (++*page, &plain.head) : *page == 1 ? (++*page, &tea.head) : NULL;
}

static inbox_t *in;

static void restart(void)
{
    s3_notify_start();
    in = s3_notify_inbox();
}

static void fresh(void)
{
    static const char *const names[] = {"notices-1", "notices-2", "notices"};
    for (unsigned i = 0; i < 3; ++i)
        s3_app_save(S3_SYSTEM_ID, names[i], NULL, 0);
    for (unsigned i = 0; i < S3_NOTICES; ++i)
        s3_notice_dismiss(i);
    d = (desktop_t){.view = HOME, .shell = true, .now = SECOND * 1000};
    s3_wall_update(d.now);
    s3_wall_set_utc(NOON);
    open_app = "";
    playing = capture = input = shown = shut = false;
    tones = told = 0;
    restart();
}

static unsigned step(int seconds)
{
    d.now += seconds * SECOND;
    d.banner.until = 0;
    tones = told = 0;
    return s3_notify_step(&d, s3_notice_tick(d.now));
}

static bool post(const char *app, unsigned tag, const char *title, int after)
{
    const char *was = open_app;
    open_app = app;
    bool ok = os_notify(&(os_notice_t){.title = title, .line = "a line", .tag = (uint16_t)tag,
                                       .at = after ? s3_wall_utc() / SECOND + after : 0});
    open_app = was;
    return ok;
}

static bool banner(const char *title, const char *line)
{
    bool same = d.banner.until > d.now && !strcmp(d.banner.title, title) && !strcmp(d.banner.line, line);
    if (!same)
        printf("  the banner is %s \"%s\" \"%s\"\n", d.banner.until > d.now ? "on" : "off", d.banner.title, d.banner.line);
    return same;
}

/* --- What it does --- */

static void posting(void)
{
    fresh();
    CHECK(!post("", 0, "nobody", 0)); /* No app is open. */
    CHECK(!os_notify(NULL));
    CHECK_EQ(step(1), 0);
    /* Now, by the open app: only the entry. */
    CHECK(post("tea", 1, "saved", 0));
    CHECK_EQ(in->come_n, 1);
    CHECK_EQ(in->come[0].at, NOON + 1);
    CHECK_EQ(step(0), S3_NOTIFY_DRAW); /* For the bell. */
    CHECK_EQ(told, 1);
    CHECK_EQ(tones, 0);
    CHECK_EQ(d.banner.until, 0);
    CHECK_EQ(step(1), 0);
    CHECK_EQ(s3_notify_unread(), 1);

    /* Later: a banner, one tone and light, over home and over an app. */
    CHECK(post("tea", 2, "is ready", 10) && post("plain", 0, "other", 20));
    CHECK(!(step(9) & S3_NOTIFY_WAKE));
    CHECK_EQ(step(1), S3_NOTIFY_DRAW | S3_NOTIFY_WAKE);
    CHECK_EQ(tones, 1);
    CHECK(banner("is ready", "a line"));
    CHECK(d.banner.icon == tea.icon);
    /* The library has moved: its bytes may be another app's. */
    s3_notify_look(&d);
    CHECK(d.banner.icon == tea.icon);
    ++generation;
    s3_notify_look(&d);
    CHECK(!d.banner.icon);
    d.view = APPS;
    open_app = "tea";
    CHECK_EQ(step(10), S3_NOTIFY_DRAW | S3_NOTIFY_WAKE);
    CHECK(banner("other", "a line") && !d.banner.icon);
    CHECK_EQ(told, 0); /* The shell has given its memory to the app. */
    d.view = HOME;
    CHECK_EQ(step(0), S3_NOTIFY_DRAW); /* It hears of it once it is back. */
    CHECK_EQ(told, 1);
    CHECK_EQ(step(0), 0);
    d.view = APPS;

    /* Its own one with a time shows as well. */
    CHECK(post("tea", 0, "mine", 40));
    step(40);
    CHECK(banner("mine", "a line"));
    os_notify_cancel(0);
    CHECK_EQ(in->come_n, 1);
    CHECK(!strcmp(in->come[0].app, "plain"));
}

/* Several at once make one banner, with the plural of the language. */
static void several(void)
{
    static const struct {
        const char *language;
        int count;
        const char *says;
    } forms[] = {{"en", 2, "2 new notifications"}, {"de", 2, "2 neue Mitteilungen"}, {"es", 2, "2 notificaciones nuevas"},
                 {"fr", 2, "2 notifications"}, {"pl", 2, "2 nowe powiadomienia"},
                 {"pl", 5, "5 nowych powiadomień"}, {"ru", 3, "3 новых уведомления"},
                 {"ru", 5, "5 новых уведомлений"}};
    for (unsigned i = 0; i < sizeof forms / sizeof *forms; ++i) {
        fresh();
        s3_preferences_t p = *s3_preferences();
        memcpy(p.language, forms[i].language, 3);
        CHECK(s3_preferences_apply(p));
        for (int k = 0; k < forms[i].count; ++k)
            CHECK(post(k % 2 ? "tea" : "plain", 0, k == forms[i].count - 1 ? "last" : "x", 10 + k));
        step(60);
        CHECK(banner(forms[i].says, "last"));
        CHECK_EQ(tones, 1);
    }
    s3_preferences_t p = *s3_preferences();
    memcpy(p.language, "en", 3);
    CHECK(s3_preferences_apply(p));
    /* The system's and one that is due make two. */
    fresh();
    CHECK(post("tea", 0, "ready", 1));
    s3_notify(S3_NOTIFY_BATTERY, NULL);
    step(1);
    CHECK(banner("2 new notifications", "ready"));
}

/* Each reason for quiet alone: the entry comes, and nothing else. */
static void quiet(void)
{
    bool *const why[] = {&playing, &capture, &input};
    for (unsigned i = 0; i < 4; ++i) {
        fresh();
        d.view = APPS;
        if (i < 3)
            *why[i] = true;
        else
            inbox_set(in, true, false);
        CHECK(post("tea", 0, "x", 5));
        s3_notify(S3_NOTIFY_EMPTY, NULL);
        CHECK_EQ(step(5), 0);
        CHECK_EQ(d.banner.until, 0);
        CHECK_EQ(tones, 0);
        CHECK_EQ(s3_notify_unread(), 2);
        /* It does not come late, when the game has ended. */
        playing = capture = input = false;
        inbox_set(in, false, false);
        CHECK_EQ(step(5), 0);
    }
    /* Without a sound there still is a banner. */
    fresh();
    inbox_set(in, false, true);
    CHECK(post("tea", 0, "x", 5));
    CHECK(step(5) & S3_NOTIFY_WAKE);
    CHECK(banner("x", "a line"));
    CHECK_EQ(tones, 0);
    /* On the list itself a banner would say it twice. */
    fresh();
    shown = true;
    CHECK(post("tea", 0, "x", 5));
    CHECK(step(5) & S3_NOTIFY_WAKE);
    CHECK_EQ(d.banner.until, 0);
    CHECK_EQ(tones, 1);
    /* An app that posts in a loop is heard once in half a minute. */
    fresh();
    unsigned heard = 0, lit = 0;
    for (int i = 0; i < 60; ++i) {
        CHECK(post("tea", 0, "x", 1));
        lit += (step(1) & S3_NOTIFY_WAKE) != 0;
        heard += tones;
    }
    CHECK_EQ(heard, 2);
    CHECK_EQ(lit, 2);
    CHECK_EQ(in->come_n, INBOX_PER_APP);
}

static void restarts(void)
{
    fresh();
    CHECK(post("tea", 1, "one", 60) && post("tea", 2, "two", 3600) && post("plain", 0, "now", 0));
    inbox_mute(in, "plain");
    s3_wall_forget();
    restart();
    CHECK_EQ(in->come_n, 0); /* What had come is gone. */
    CHECK(inbox_is_muted(in, "plain"));
    CHECK_EQ(step(7200), 0); /* The clock is not set yet. */
    CHECK(!post("tea", 3, "when?", 0) || in->come[0].at == 0);
    open_app = "tea";
    CHECK(!os_notify(&(os_notice_t){.title = "x", .at = NOON + 9000}));
    open_app = "";
    s3_wall_set_utc(NOON + 86400);
    CHECK(step(0) & S3_NOTIFY_WAKE);
    CHECK(banner("2 new notifications", "two"));
    CHECK_EQ(in->come[0].at, NOON + 3600);
    CHECK_EQ(in->come[1].at, NOON + 60);
    /* It came once. */
    restart();
    CHECK_EQ(step(1), 0);
    CHECK_EQ(in->come_n, 0);
}

static void full_store(void)
{
    static uint8_t junk[1024];
    char name[4] = "a";
    fresh();
    CHECK(post("tea", 1, "kept", 60));
    while (s3_store_free() > 1100 && s3_app_save("other", name, junk, sizeof junk))
        ++name[0];
    CHECK(s3_app_save("other", "rest", junk, s3_store_free() - 40));
    CHECK(!post("tea", 2, "no room for this one any more", 90));
    CHECK(!post("tea", 1, "nor for this longer one with that tag", 90));
    CHECK(post("tea", 3, "now needs none", 0));
    inbox_entry_t e;
    CHECK(inbox_waiting(in, 0, &e) && !strcmp(e.title, "kept") && !inbox_waiting(in, 1, &e));
    step(60);
    CHECK(!strcmp(in->come[0].title, "kept"));
    for (name[0] = 'a'; name[0] < 'z'; ++name[0])
        s3_app_save("other", name, NULL, 0);
    s3_app_save("other", "rest", NULL, 0);
}

static void removed(void)
{
    inbox_entry_t e;
    fresh();
    CHECK(post("tea", 1, "one", 60) && post("tea", 0, "now", 0) && post("plain", 1, "two", 60));
    inbox_mute(in, "tea");
    s3_notify_gone("tea");
    CHECK_EQ(step(1), S3_NOTIFY_DRAW);
    CHECK_EQ(in->come_n, 0);
    CHECK(!inbox_is_muted(in, "tea"));
    CHECK(inbox_waiting(in, 0, &e) && !strcmp(e.app, "plain") && !inbox_waiting(in, 1, &e));
    /* Two before the next step. */
    CHECK(post("tea", 1, "one", 60));
    s3_notify_gone("tea");
    s3_notify_gone("plain");
    step(0);
    CHECK(!inbox_waiting(in, 0, &e));
    restart();
    CHECK(!inbox_waiting(in, 0, &e));
}

static void battery(void)
{
    static const struct {
        int level;
        const char *says;
    } levels[] = {{-1, NULL}, {40, NULL}, {16, NULL}, {15, "Battery is low"}, {14, NULL}, {16, NULL}, {15, NULL},
                  {19, NULL}, {15, NULL}, {20, NULL}, {15, "Battery is low"}, {6, NULL}, {5, "Battery is almost empty"},
                  {4, NULL}, {9, NULL}, {5, NULL}, {10, NULL}, {5, "Battery is almost empty"}, {60, NULL},
                  {3, "Battery is almost empty"}, {12, NULL}, {21, NULL}, {15, "Battery is low"}};
    fresh();
    for (unsigned i = 0; i < sizeof levels / sizeof *levels; ++i) {
        s3_notify_battery(levels[i].level);
        unsigned did = step(10);
        CHECK_EQ(did, levels[i].says ? S3_NOTIFY_DRAW : 0); /* It does not light the screen. */
        CHECK_EQ(tones, levels[i].says ? 1 : 0);
        if (levels[i].says) {
            CHECK(!strcmp(d.banner.title, levels[i].says) && d.banner.icon == gfx_icon_battery.data);
            CHECK(d.banner.until > d.now);
        }
    }
    CHECK_EQ(in->come_n, 2); /* One of each kind. */
    fresh();
    s3_notify_battery(4); /* Both at once. */
    step(0);
    CHECK(banner("Battery is almost empty", "Connect the charger now"));
    CHECK_EQ(in->come_n, 1);
    fresh();
    s3_notify_battery(15);
    step(0);
    s3_notify_battery(5); /* The worse one takes the place of the other. */
    step(0);
    CHECK_EQ(in->come_n, 1);
    CHECK_EQ(in->come[0].tag, S3_NOTIFY_EMPTY);
    fresh();
    s3_notify(S3_NOTIFY_STOPPED, "Tea");
    CHECK_EQ(step(0), S3_NOTIFY_DRAW);
    CHECK_EQ(d.banner.until, 0);
    CHECK_EQ(in->come[0].tag, SHELL_SAYS_STOPPED);
    CHECK(!strcmp(in->come[0].title, "Tea") && in->come[0].line[0]);
    s3_notify((s3_notify_t)0, "x");
    s3_notify(S3_NOTIFY_KINDS, "x");
    CHECK_EQ(in->come_n, 1);
}

static void card(const char *app, int seconds)
{
    s3_notice_focus(app);
    os_card(&(os_card_t){.title = "Green tea", .line = "2 min", .end = d.now + seconds * SECOND, .alert = "Tea is ready"});
    s3_notice_focus(NULL);
}

static void alarms(void)
{
    /* On home the shell shows the alert. The entry is there as well. */
    fresh();
    card("tea", 5);
    CHECK_EQ(step(4), 0);
    CHECK_EQ(step(1), S3_NOTIFY_DRAW | S3_NOTIFY_WAKE);
    CHECK_EQ(d.banner.until, 0);
    CHECK_EQ(tones, 0); /* The runtime rings. */
    CHECK_EQ(s3_notify_unread(), 1);
    CHECK(!strcmp(in->come[0].title, "Tea is ready") && !strcmp(in->come[0].line, "Green tea"));
    step(5);
    CHECK_EQ(s3_notify_unread(), 1);
    s3_notice_dismiss(0);
    step(0);
    CHECK_EQ(s3_notify_unread(), 0);
    CHECK_EQ(in->come_n, 1);
    /* One that is due at the same moment makes no tone into the ringing. */
    fresh();
    card("tea", 5);
    CHECK(post("plain", 0, "x", 5));
    step(5);
    CHECK_EQ(tones, 0);
    CHECK_EQ(s3_notify_unread(), 2);
    /* Over an app, a game and with do not disturb it has a banner, last of all. */
    for (int i = 0; i < 3; ++i) {
        fresh();
        d.view = APPS;
        playing = i == 1;
        inbox_set(in, i == 2, true);
        inbox_mute(in, "tea");
        card("tea", 5);
        CHECK(post("plain", 0, "x", 5));
        CHECK_EQ(step(5), S3_NOTIFY_DRAW | S3_NOTIFY_WAKE);
        CHECK(banner("Tea is ready", "Green tea"));
        CHECK(d.banner.icon == tea.icon);
        CHECK_EQ(s3_notify_unread(), 2);
    }
}

/* Behind the lock all comes in, and only its number is said. */
static void locked_up(void)
{
    for (int app = 0; app < 2; ++app) {
        fresh();
        d.view = app ? APPS : HOME;
        CHECK(post("tea", 0, "before", 1) && post("tea", 1, "first", 5) && post("plain", 1, "second", 6));
        CHECK(step(1) & S3_NOTIFY_WAKE);
        d.banner.until = d.now + 3 * SECOND;
        shut = true;
        s3_notify_look(&d); /* The lock comes over a banner. */
        CHECK_EQ(d.banner.until, 0);
        CHECK_EQ(step(3), 0);
        s3_notify(S3_NOTIFY_BATTERY, NULL);
        for (int more = 2; more <= 4; ++more) {
            CHECK_EQ(step(more == 2 ? 0 : 1), S3_NOTIFY_DRAW); /* The number, without light. */
            CHECK_EQ(s3_notify_unread(), more);
            CHECK_EQ(d.banner.until, 0);
            CHECK_EQ(tones, 0);
            CHECK_EQ(told, 0); /* The shell hears of it after the PIN. */
        }
        CHECK_EQ(step(1), 0);
        shut = false;
        CHECK_EQ(step(1), app ? 0 : S3_NOTIFY_DRAW);
        CHECK_EQ(told, !app);
        CHECK_EQ(d.banner.until, 0); /* None comes late. */
        CHECK_EQ(s3_notify_unread(), 4);
        CHECK(!strcmp(in->come[0].title, "second") && !strcmp(in->come[3].title, "before"));
    }
}

/* A card that ends behind the lock rings once and is read once it is off,
 * with Enter on the lock or with the PIN over its open app. */
static void alarm_locked(void)
{
    fresh();
    d.view = APPS;
    shut = true;
    inbox_mute(in, "tea");
    card("tea", 5);
    CHECK_EQ(step(4), 0);
    CHECK_EQ(step(1), S3_NOTIFY_DRAW | S3_NOTIFY_WAKE);
    CHECK_EQ(d.banner.until, 0);
    CHECK_EQ(in->come_n, 1);
    CHECK(in->come[0].flags & INBOX_ALARM);
    CHECK_EQ(s3_notify_unread(), 1);
    CHECK_EQ(step(5), 0); /* Once. */
    s3_notice_ack();
    CHECK_EQ(step(0), S3_NOTIFY_DRAW); /* The lock says no number now. */
    CHECK_EQ(s3_notify_unread(), 0);
    card("tea", 5);
    step(5);
    CHECK_EQ(s3_notify_unread(), 1);
    shut = false;
    s3_notice_dismiss(0); /* s3_lock_moved does this. */
    step(0);
    CHECK_EQ(s3_notify_unread(), 0);
    CHECK_EQ(in->come_n, 2);
}

int main(void)
{
    posting();
    several();
    quiet();
    restarts();
    full_store();
    removed();
    battery();
    alarms();
    locked_up();
    alarm_locked();
    TEST_END();
}
