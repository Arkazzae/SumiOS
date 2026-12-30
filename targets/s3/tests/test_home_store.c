/* The Store as home.c runs it: what the shell asks, the memory it lends and
 * takes back, and what waits. The shell is the real one. The service
 * (test_svc_store.c) is a stand-in that notes what it was asked. */
#define HOME_APPS
#include "../home.c"
#include "test.h"
#include "home_stands.h"

static desktop_t d = {.battery = 80, .no_launcher = true};

/* ---- The library: two apps, and one that the Store adds ---- */

static const char ids[][LIVE_ID] = {"alpha", "beta", "level"};
static int apps = 2, chosen = -1;
static uint32_t generation = 1;
static _Alignas(16) uint8_t work[S3_APPS_WORK];
static unsigned looks;
static bool packages; /* The Portal or an app put one on the card. */
bool s3_files_packages(void)
{
    bool was = packages;
    packages = false;
    return was;
}
static bool room_lent; /* The service has the pictures' part of the page. */

uint8_t *s3_app_buffer(unsigned size)
{
    CHECK(size <= sizeof work && !room_lent && !shell.lent);
    return work;
}
void s3_home_app(int index, const char *language, shell_app_t *out)
{
    (void)language;
    *out = (shell_app_t){0};
    if (index >= 0 && index < apps)
        *out = (shell_app_t){.id = ids[index], .name = ids[index], .english = ids[index]};
}
int s3_apps_count(void) { return apps; }
int s3_apps_find(const char *id) { (void)id; return -1; }
uint32_t s3_apps_generation(void) { return generation; }
bool s3_apps_look(uint8_t *to, bool offer) { (void)offer; CHECK(to == work); ++looks; return true; }
void s3_select(desktop_t *desktop, unsigned selection)
{
    (void)desktop;
    CHECK(!room_lent && !shell.lent); /* The app gets the whole page. */
    chosen = (int)selection - (int)APPS;
}

/* ---- What else has the card, the cable or the network ---- */

static bool portal_on, drive_on;
static s3_portal_view_t portal;
static const link_drive_t drive;
static const live_play_t silent;
const live_play_t *const s3_play = &silent;
const link_drive_t *s3_drive(void) { return &drive; }
bool s3_drive_pending(void) { return drive_on; }
void s3_drive_give(void) {}
void s3_drive_take(void) {}
void s3_drive_close(void) {}
const s3_portal_view_t *s3_portal(void) { return &portal; }
void s3_portal_open(void) { CHECK(!room_lent); }
bool s3_portal_on(void) { return portal_on; }
static int air_opens, air_closes;
static bool air_free;
void s3_portal_open_wifi(bool free) { ++air_opens, air_free = free; }
void s3_portal_close(void) { ++air_closes; }
bool s3_portal_writes(void) { return false; }
void s3_transfer_open(uint32_t now) { (void)now; }
bool s3_play_scanning(void) { return false; }
void s3_play_stop(void) {}
void s3_play_pause(bool pause) { (void)pause; }
void s3_play_move(int by) { (void)by; }

void s3_wifi_system_start(const s3_radio_port_t *radio, link_t *l, uint32_t now) { (void)radio, (void)now; l->wifi.on = true; }
void s3_wifi_system_clock(bool automatic) { (void)automatic; }
bool s3_wifi_system_ask(link_request_t *r) { (void)r; return false; }
bool s3_wifi_changed(void) { return false; }
bool s3_wifi_refused(void) { return false; }
bool s3_wifi_unsaved(void) { return false; }
bool s3_wifi_joined(s3_wifi_net_t *out) { (void)out; return false; }
int64_t s3_wall_utc(void) { return INT64_MIN; }
void s3_wall_set_utc(int64_t seconds) { (void)seconds; }
bool s3_wall_automatic(void) { return true; }
bool s3_wall_set_automatic(bool on) { (void)on; return true; }

/* ---- The service ---- */

static link_store_t facts;
static link_app_t offers[LINK_APPS_MAX];
static bool fresh, fetched;
static unsigned stubborn; /* Closes that find a job still at work. */
static unsigned asked_look, asked_install, asked_remove, asked_refuse, asked_stop;
static uint32_t page, token;
static unsigned app;

static void says(link_store_state_t state, link_store_why_t why)
{
    facts.state = (uint8_t)state;
    facts.why = (uint8_t)why;
    fresh = true;
}
bool svc_store_facts(link_store_t *out)
{
    bool f = fresh;
    if (f)
        *out = facts;
    fresh = false;
    return f;
}
void svc_store_look(void *room, const char *language, uint32_t at, bool fetch)
{
    CHECK(room == frame.pictures && !((uintptr_t)room % 16) && !strcmp(language, s3_preferences()->language));
    CHECK(!shell.lent);
    room_lent = true;
    page = at;
    fetched = fetch;
    ++asked_look;
    facts = (link_store_t){.page = at};
    says(fetch ? LINK_STORE_CONNECTING : LINK_STORE_READING, 0);
}
void svc_store_install(unsigned i, uint32_t t) { app = i, token = t; ++asked_install; says(LINK_STORE_DOWNLOADING, 0); }
void svc_store_remove(unsigned i, uint32_t t) { app = i, token = t; ++asked_remove; says(LINK_STORE_DONE, 0); }
void svc_store_refuse(void) { ++asked_refuse; says(LINK_STORE_FAILED, LINK_STORE_STOPPED); }
void svc_store_stop(void) { ++asked_stop; says(LINK_STORE_FAILED, LINK_STORE_STOPPED); }
bool svc_store_open(void) { return room_lent; }
bool svc_store_close(void)
{
    if (stubborn) {
        --stubborn;
        return false;
    }
    if (room_lent) {
        room_lent = false;
        facts = (link_store_t){0};
        says(LINK_STORE_CLOSED, 0);
        memset(offers, 0xa5, sizeof offers); /* Nobody reads them now. */
    }
    return true;
}

/* ---- Help ---- */

static bool key(int code)
{
    d.now += 1000000;
    bool open = s3_home_key(&d, (os_key_t){.code = (uint16_t)code, .kind = OS_PRESS});
    if (!open)
        s3_home_render(&d);
    CHECK(!room_lent || !shell.lent); /* Never both. */
    return open;
}

/* The page with two updates and one that is new. */
static void ready(void)
{
    static const char *const names[] = {"level", "alpha", "beta"};
    memset(offers, 0, sizeof offers);
    for (int i = 0; i < 3; ++i) {
        strcpy(offers[i].id, names[i]);
        strcpy(offers[i].name, names[i]);
        strcpy(offers[i].version, "1.1.0");
        strcpy(offers[i].have, i ? "1.0.0" : "");
        offers[i].size = 20000;
        offers[i].state = i ? LINK_APP_UPDATE : LINK_APP_NEW;
    }
    facts = (link_store_t){.count = 3, .total = 20, .token = ++token, .apps = offers};
    says(LINK_STORE_READY, 0);
    CHECK(s3_home_store(&d) && !s3_home_store(&d));
    s3_home_render(&d);
}

static void home(void)
{
    key(GO_HOME);
    CHECK_EQ(shell.screen, SHELL_HOME);
    CHECK(!room_lent && !links.store.apps);
}

static void tile(int place)
{
    for (int i = 0; i < 20 && (int)shell.launcher.target != place; ++i)
        key((int)shell.launcher.target < place ? OS_KEY_RIGHT : OS_KEY_LEFT);
    CHECK_EQ((int)shell.launcher.target, place);
}

/* Its tile is the one before Settings. */
static void enter(void)
{
    home();
    key(OS_KEY_ENTER);
    CHECK_EQ(shell.screen, SHELL_LAUNCHER);
    tile(apps);
    key(OS_KEY_ENTER);
    CHECK_EQ(shell.screen, SHELL_STORE);
    CHECK(room_lent);
}

/* On the page of ready(): all updates, alpha, beta, level, the next page. */
static void row(int place)
{
    for (int i = 0; i < 20 && shell.store_row != place; ++i)
        key(shell.store_row < place ? OS_KEY_RIGHT : OS_KEY_LEFT);
    CHECK_EQ(shell.store_row, place);
}

/* The switch of the Portal over Wi-Fi, what the shell knows of it, and what the
 * one by cable shows as before. */
static void air(void)
{
    CHECK(config.portal && config.wifi);
    /* From the row in Settings, through the search. */
    home();
    for (const char *c = "portal"; *c; ++c)
        key(*c);
    key(OS_KEY_ENTER);
    key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    CHECK(air_opens == 1 && air_free);
    /* The card is the drive's or the update's: it says so and does not start. */
    drive_on = true;
    s3_home_air(&d, true);
    CHECK(air_opens == 2 && !air_free);
    drive_on = false;
    d.card = CARD_BUSY;
    s3_home_air(&d, true);
    CHECK(air_opens == 3 && !air_free);
    d.card = CARD_CLOSED;

    portal = (s3_portal_view_t){.state = USB_START, .wifi = true};
    portal_on = true;
    s3_home_facts(&d);
    CHECK(links.portal.state == LINK_PORTAL_STARTING && !links.portal.usb && !links.portal.address);
    portal.state = USB_LISTEN;
    portal.address = 0xc0a80117;
    memcpy(portal.code, "482913", 6);
    strcpy(portal.host, "sumi.local");
    s3_home_facts(&d);
    CHECK(links.portal.state == LINK_PORTAL_ON && !links.portal.usb && links.portal.address == 0xc0a80117);
    CHECK(!strcmp(links.portal.code, "482913") && !strcmp(links.portal.host, "sumi.local"));
    CHECK(!strcmp(s3_home_portal(), "Wi-Fi Portal") && s3_home_end_first() == TEXT_CARD_AIR_FIRST);
    s3_preferences_t english = *s3_preferences(), french = english;
    strcpy(french.language, "fr");
    CHECK(s3_preferences_apply(french));
    CHECK(!strcmp(s3_home_portal(), "Portail Wi-Fi"));
    s3_home_air(&d, false);
    CHECK_EQ(air_closes, 1);

    portal = (s3_portal_view_t){.ended = true, .why = LINK_PORTAL_FORGOTTEN};
    portal_on = false;
    s3_home_facts(&d);
    CHECK(links.portal.state == LINK_PORTAL_FAILED && links.portal.why == LINK_PORTAL_FORGOTTEN);
    CHECK(!links.portal.code[0] && !links.portal.address);

    /* By cable the code stays on its own page, and this switch cannot end it. */
    portal = (s3_portal_view_t){.state = USB_LISTEN, .code = "111111"};
    portal_on = true;
    s3_home_facts(&d);
    CHECK(links.portal.state == LINK_PORTAL_ON && links.portal.usb && !links.portal.code[0]);
    CHECK(!strcmp(s3_home_portal(), "Portail USB"));
    CHECK(s3_preferences_apply(english));
    CHECK(!strcmp(s3_home_portal(), "USB Portal") && s3_home_end_first() == TEXT_CARD_NET_FIRST);
    s3_home_air(&d, false);
    CHECK_EQ(air_closes, 1);
    portal = (s3_portal_view_t){0};
    portal_on = false;
    s3_home_facts(&d);
    CHECK_EQ(links.portal.state, LINK_PORTAL_OFF);
}

/* What the keyboard is told, from the launcher to a field. */
static void keyboard(void)
{
    home();
    CHECK(s3_home_place() == S3_PLACE_SEARCH && !s3_home_typing(false) && !s3_home_typing(true));
    key('a');
    CHECK_EQ(shell.screen, SHELL_SEARCH);
    CHECK(s3_home_place() == S3_PLACE_SEARCH && !s3_home_typing(false) && s3_home_typing(true));
    home();
    shell.screen = SHELL_SETTINGS;
    CHECK(s3_home_place() == S3_PLACE_NONE && !s3_home_typing(true));
    unsigned places[2];
    for (uint8_t i = 0; i < 2; ++i) { /* A password, and the name of a network before it. */
        shell.edit = (uint8_t)(1 + i);
        places[i] = s3_home_place();
        CHECK(places[i] >= S3_PLACE_FIELDS && places[i] < S3_PLACE_ACCOUNT && s3_home_typing(false));
    }
    CHECK(places[0] != places[1]);
    shell.edit = 0;
    home();
}

/* The launcher reads the card once a minute, and at once after a package on it changed. */
static void card(void)
{
    home();
    key(OS_KEY_ENTER);
    home();
    unsigned before = looks;
    key(OS_KEY_ENTER);
    CHECK_EQ(looks, before);
    packages = true;
    CHECK_EQ(looks, before); /* Not while it stands there. */
    home();
    drive_on = true; /* The card is somebody else's, so the look waits. */
    key(OS_KEY_ENTER);
    CHECK_EQ(looks, before);
    drive_on = false;
    home();
    key(OS_KEY_ENTER);
    CHECK_EQ(looks, before + 1);
    home();
    key('a'); /* The search looks as well, and only once. */
    CHECK_EQ(looks, before + 1);
    packages = true;
    home();
    key('a');
    CHECK_EQ(looks, before + 2);
    home();
    d.now += 61000000;
    key(OS_KEY_ENTER);
    CHECK_EQ(looks, before + 3);
    home();
}

int main(void)
{
    d.now = 1000000;
    s3_home_start(&d, true);
    s3_home_wifi(0);
    CHECK(config.store);
    s3_home_render(&d);
    keyboard();
    card();

    /* Opening it lends the room and gets the first page with a new list. */
    enter();
    CHECK(asked_look == 1 && fetched && page == 0);
    CHECK_EQ(links.store.state, LINK_STORE_CONNECTING);
    CHECK(!s3_home_store(&d)); /* Nothing new, nothing to draw. */
    ready();
    CHECK_EQ(links.store.count, 3);
    /* The panel keeps the last shelf during a local page change. */
    uint8_t shelf_white[sizeof frame.white];
    memcpy(shelf_white, frame.white, sizeof shelf_white);
    d.next_draw = 0;
    key(OS_KEY_DOWN);
    CHECK(asked_look == 2 && !fetched && page == 1);
    CHECK(links.store.state == LINK_STORE_READING && d.next_draw == INT64_MAX);
    CHECK(!memcmp(shelf_white, frame.white, sizeof shelf_white));
    /* It is not there any more: the first one again, with no key. */
    facts = (link_store_t){.page = 1, .token = ++token};
    says(LINK_STORE_READY, 0);
    CHECK(s3_home_store(&d));
    CHECK(asked_look == 3 && fetched && page == 0);
    CHECK_EQ(links.store.state, LINK_STORE_CONNECTING);

    /* All updates of a page, one after the other. */
    ready();
    row(0);
    key(OS_KEY_ENTER);
    CHECK(asked_install == 1 && app == 1 && links.store.state == LINK_STORE_DOWNLOADING);
    offers[1].state = LINK_APP_INSTALLED;
    says(LINK_STORE_DONE, 0);
    CHECK(s3_home_store(&d));
    CHECK(asked_install == 2 && app == 2 && links.store.state == LINK_STORE_DOWNLOADING);
    /* G0 in the middle of it: stopped, and the page is the shell's. */
    key(GO_HOME);
    CHECK_EQ(shell.screen, SHELL_HOME);
    CHECK(asked_stop == 1 && !room_lent && links.store.state == LINK_STORE_CLOSED);

    /* A job that takes a moment more keeps its room. The shell goes on without
     * pictures, the look at the card and an app wait. */
    enter();
    ready();
    d.now += 100000000; /* A look at the card is due. */
    unsigned before = looks;
    stubborn = 100;
    key(OS_KEY_ESC);
    CHECK_EQ(shell.screen, SHELL_LAUNCHER);
    CHECK(room_lent && looks == before);
    stubborn = 100;
    tile(0);
    CHECK(room_lent);
    CHECK(!key(OS_KEY_ENTER) && chosen < 0);
    stubborn = 0;
    CHECK(s3_home_store(&d) && !room_lent);
    CHECK_EQ(links.store.state, LINK_STORE_CLOSED);
    CHECK(key(OS_KEY_ENTER) && chosen == 0);
    chosen = -1;

    /* The same with G0 to a home screen that wants pictures for its card. */
    os_card_t card = {.title = "Tea", .line = "3 min", .start = d.now, .end = d.now + 600000000};
    shell_card(&shell, ids[0], &card, d.now);
    enter();
    stubborn = 100;
    key(GO_HOME);
    CHECK_EQ(shell.screen, SHELL_HOME);
    CHECK(room_lent && shell_wants(&shell) && !shell.lent);
    stubborn = 0;
    CHECK(s3_home_store(&d) && !room_lent);
    s3_home_render(&d);
    CHECK(shell.lent == frame.pictures);
    shell_card(&shell, ids[0], NULL, d.now);

    /* Beside the Portal, the USB drive or a card update nothing begins. */
    unsigned installs = asked_install;
    for (int i = 0; i < 3; ++i) {
        enter();
        ready();
        portal_on = i == 0;
        drive_on = i == 1;
        d.card = i == 2 ? CARD_BUSY : CARD_CLOSED;
        unsigned refused = asked_refuse;
        link_request_t q = {.ask = i ? LINK_STORE_REMOVE : LINK_STORE_INSTALL, .store.token = token};
        s3_home_shop(&d, &q);
        CHECK(asked_refuse == refused + 1 && asked_install == installs && !asked_remove);
        CHECK(shell.dialog_open == (i == 0)); /* The Portal's says what to do. */
        portal_on = drive_on = false;
        d.card = CARD_CLOSED;
        s3_home_store(&d);
        shell.dialog_open = false;
    }
    /* With all of them gone it does. */
    link_request_t q = {.ask = LINK_STORE_REMOVE, .app = 2, .store.token = token};
    s3_home_shop(&d, &q);
    CHECK(asked_remove == 1 && app == 2);
    CHECK(s3_home_store(&d));

    /* After an app that closed: the page of the one it named, as soon as the
     * list is there, and Esc shows the list. */
    home();
    unsigned looked_at = asked_look;
    s3_home_open_store(&d, "beta");
    CHECK(shell.screen == SHELL_STORE && room_lent && asked_look == looked_at + 1 && fetched && page == 0);
    ready();
    CHECK(shell.store_app == 2 && shell.store_view && asked_look == looked_at + 1);
    key(OS_KEY_ESC);
    CHECK(shell.screen == SHELL_STORE && !shell.store_view);
    /* On the second page. */
    home();
    s3_home_open_store(&d, "gone");
    ready();
    CHECK(page == 1 && !fetched && links.store.state == LINK_STORE_READING);
    looked_at = asked_look;
    facts = (link_store_t){.count = 3, .total = 19, .page = 1, .token = ++token, .apps = offers};
    says(LINK_STORE_READY, 0);
    CHECK(s3_home_store(&d) && !s3_home_store(&d) && asked_look == looked_at && !shell.store_view);
    home();

    /* What was installed is in the launcher before Open is pressed. */
    enter();
    ready();
    row(3);
    key(OS_KEY_ENTER); /* The app, */
    key(OS_KEY_ENTER); /* and Install. */
    CHECK(asked_install == installs + 1 && app == 0);
    apps = 3;
    ++generation;
    offers[0].state = LINK_APP_INSTALLED;
    says(LINK_STORE_DONE, 0);
    CHECK(s3_home_store(&d));
    CHECK_EQ(shell.apps, 3);
    CHECK(key(OS_KEY_ENTER));
    CHECK(chosen == 2 && !room_lent);
    air();
    if (!test_failures)
        puts("ok    the Store on the home screen: its memory, its pages, its updates and what waits");
    TEST_END();
}
