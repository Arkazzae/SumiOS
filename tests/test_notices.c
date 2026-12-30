/* Notifications in the shell: every key on the screen, the words on home, the bell, the page of
 * Settings, and their pictures in three languages. */
#include <string.h>

#include "data/app_icons.h"
#include "screen.h"
#include "shell/cities.h"
#include "shell/shell.h"

#define MS     1000LL
#define MINUTE (60 * 1000 * MS)
#define DAY    86400
/* 17 December 2026, 13:05 UTC, a Thursday, 14:05 in Warsaw. */
#define NOW_S ((uint32_t)(city_days(2026, 12, 17) * DAY + 13 * 3600 + 5 * 60))

static const struct {
    const char *id, *names[3];
    const uint8_t *icon;
} APPS[] = {
    {"calendar", {"Calendar", "Kalendarz", "Календарь"}, icon_notes},
    {"clock", {"Clock", "Zegar", "Часы"}, icon_clock},
    {"tea", {"Tea", "Herbata", "Чай"}, icon_level}, /* Without artwork. */
    {"weather", {"Weather", "Pogoda", "Погода"}, icon_files},
};
enum { COUNT = sizeof APPS / sizeof *APPS };
static const char *const languages[] = {"en", "pl", "ru"};
static int language;

static void app(int i, const char *l, shell_app_t *out)
{
    int k = !strcmp(l, "pl") ? 1 : !strcmp(l, "ru") ? 2 : 0;
    static char ids[COUNT][LIVE_ID];
    strncpy(ids[i], APPS[i].id, LIVE_ID - 1);
    *out = (shell_app_t){APPS[i].names[k], APPS[i].names[0], APPS[i].icon, 0, ids[i]};
}

static bool broken;
static bool error(char id[LIVE_ID], char report[SHELL_REPORT])
{
    memset(id, 0, LIVE_ID);
    strcpy(id, "tea");
    strcpy(report, "tea 1.0.0");
    return broken;
}

static link_t link;
static inbox_t inbox;
static shell_config_t config = {.app = app, .count = COUNT, .wifi = true, .bluetooth = true,
                                .store = true, .portal = true, .version = "0.1.0", .link = &link,
                                .error = error, .inbox = &inbox};
static shell_t sh;
static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static int64_t at;

static const char *say(const char *en, const char *pl, const char *ru)
{
    return language == 2 ? ru : language ? pl : en;
}

static void start(void)
{
    memset(&inbox, 0, sizeof inbox);
    link = (link_t){.flash_free = 2200, .card_free = LINK_NO_CARD};
    link.wifi.connected = link.bluetooth.connected = -1;
    shell_settings_t s = {.brightness = 7, .volume = 5, .screen_off = 1, .clock_24 = true,
                          .automatic = true, .done = true};
    memcpy(s.language, languages[language], 3);
    s.city = (uint8_t)city_of_country("PL");
    at = 0;
    shell_start(&sh, &config, &s);
    shell_status(&sh, 78, 3);
    shell_time(&sh, NOW_S * 1000000LL, 0);
}

static void press(uint16_t code)
{
    shell_key(&sh, (os_key_t){code, 0, OS_PRESS}, at);
    shell_key(&sh, (os_key_t){code, 0, OS_RELEASE}, at);
}

static void post(const char *id, const char *title, const char *line, int64_t when)
{
    CHECK_EQ(inbox_post(&inbox, id, 0, title, line, when, NOW_S), INBOX_CAME);
    shell_notices(&sh);
}

static gfx_scene_t draw(void)
{
    gfx_surface_t s;
    gfx_scene_t scene;
    at += 2000 * MS;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(&sh, &s, &scene, at);
    return scene;
}

static void moment(const char *name)
{
    char full[48];
    gfx_scene_t scene = draw();
    snprintf(full, sizeof full, "%s-%s", name, languages[language]);
    approve(full, &scene);
}

static bool selected(const char *title)
{
    const char *is = sh.notice < inbox.come_n ? inbox.come[sh.notice].title : "all";
    if (strcmp(is, title))
        printf("  selected \"%s\", want \"%s\"\n", is, title);
    return !strcmp(is, title);
}

static void opening(void)
{
    language = 0;
    start();
    post("clock", "a", NULL, 0);
    post("calendar", "b", NULL, 0);
    CHECK_EQ(inbox_unread(&inbox), 2);
    press(OS_KEY_UP);
    CHECK(shell_notices_shown(&sh));
    CHECK_EQ(shell_text(&sh), SHELL_TEXT_NONE);
    CHECK_EQ(inbox_unread(&inbox), 0);
    CHECK(inbox.come[0].flags & INBOX_FRESH && inbox.come[1].flags & INBOX_FRESH);
    CHECK(selected("b"));
    press('x');
    CHECK(shell_notices_shown(&sh));
    press(OS_KEY_ESC);
    CHECK_EQ(sh.screen, SHELL_HOME);
    CHECK(!(inbox.come[0].flags & INBOX_FRESH));
    /* From anywhere, over a dialog too. Again it stays. */
    press(OS_KEY_ENTER);
    shell_refuse(&sh, &(ui_dialog_t){"No", "body", {"OK", NULL}, 0, false});
    shell_open_notices(&sh);
    CHECK(shell_notices_shown(&sh) && !sh.dialog_open);
    press(OS_KEY_DOWN);
    shell_open_notices(&sh);
    CHECK(selected("a"));
    shell_go_home(&sh);
    CHECK_EQ(sh.screen, SHELL_HOME);
    /* Not over an app, not in the first start and not while a computer has the card. */
    shell_over(&sh, 0);
    shell_open_notices(&sh);
    CHECK_EQ(sh.screen, SHELL_HOME);
    shell_over(&sh, -1);
    sh.settings.done = false;
    shell_open_notices(&sh);
    CHECK_EQ(sh.screen, SHELL_HOME);
    sh.settings.done = true;
    config.inbox = NULL;
    shell_open_notices(&sh);
    shell_notices(&sh);
    CHECK_EQ(sh.screen, SHELL_HOME);
    draw();
    config.inbox = &inbox;
    link.drive.available = true;
    for (const char *t = "usb"; *t; t++)
        press((uint16_t)*t);
    press(OS_KEY_ENTER);
    link.drive.state = LINK_DRIVE_ON;
    shell_link(&sh);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    shell_open_notices(&sh);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    /* Another firmware is copied to its end. Before and after that its page closes. */
    for (int copies = 0; copies < 2; copies++) {
        static link_guest_t guest;
        link_request_t r;
        start();
        link.guest_page = true;
        sh.asked[0] = (shell_asked_t){.ask = LINK_STOP};
        sh.asked_count = 1;
        shell_choose(&sh, false, at);
        CHECK(shell_request(&sh, &r) && r.ask == LINK_STOP); /* Not lost. */
        CHECK(shell_request(&sh, &r) && r.ask == LINK_GUEST_OPEN && r.app == LINK_GUEST_CHOICE);
        CHECK(!shell_request(&sh, &r));
        guest.state = copies ? LINK_GUEST_COPYING : LINK_GUEST_LIST;
        link.guest = &guest;
        shell_link(&sh);
        shell_open_notices(&sh);
        CHECK_EQ(shell_notices_shown(&sh), !copies);
        CHECK_EQ(shell_request(&sh, &r), !copies);
        CHECK(copies || r.ask == LINK_GUEST_CLOSE);
        link.guest_page = false;
        link.guest = NULL;
    }
}

static void up_belongs_to_what_runs(void)
{
    start();
    char id[LIVE_ID] = "clock";
    shell_card(&sh, id, &(os_card_t){"Pasta", "Timer", NULL, 0, 0, 5000 * MS, "Up"}, 0);
    at = 6000 * MS;
    draw();
    CHECK(sh.controls);
    press(OS_KEY_UP);
    CHECK_EQ(sh.screen, SHELL_HOME); /* It left the controls. */
    press(OS_KEY_UP);
    CHECK_EQ(sh.screen, SHELL_NOTICES);
}

static void moving(void)
{
    start();
    post("clock", "a", NULL, 0);
    post("clock", "b", NULL, 0);
    post("clock", "c", NULL, 0);
    press(OS_KEY_UP);
    press(OS_KEY_UP);
    CHECK(selected("c"));
    /* On the newest one, the selection goes to the one that comes. Elsewhere it holds on. */
    post("clock", "d", NULL, 0);
    CHECK(selected("d"));
    CHECK_EQ(inbox_unread(&inbox), 0);
    CHECK(inbox.come[0].flags & INBOX_FRESH);
    press(OS_KEY_DOWN);
    press(OS_KEY_DOWN);
    CHECK(selected("b"));
    post("clock", "e", NULL, 0);
    CHECK(selected("b"));
    inbox_remove(&inbox, sh.notice); /* Its app took it back. */
    shell_notices(&sh);
    CHECK(selected("a"));
    press(OS_KEY_DOWN);
    CHECK(selected("all"));
    post("clock", "f", NULL, 0);
    CHECK(selected("all"));
    press(OS_KEY_DOWN);
    CHECK(selected("all"));
    press(OS_KEY_BACKSPACE);
    CHECK_EQ(inbox.come_n, 5);
    press(OS_KEY_UP);
    press(OS_KEY_BACKSPACE);
    CHECK(selected("all"));
    CHECK_EQ(inbox.come_n, 4);
    press(OS_KEY_ENTER);
    CHECK_EQ(inbox.come_n, 0);
    CHECK(shell_notices_shown(&sh));
    static const uint16_t keys[] = {OS_KEY_UP, OS_KEY_DOWN, OS_KEY_ENTER, OS_KEY_BACKSPACE, 'm'};
    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++)
        press(keys[i]);
    CHECK(shell_notices_shown(&sh) && !sh.dialog_open && shell_open(&sh) < 0);
}

static void entering(void)
{
    start();
    broken = true;
    post("", "stopped", NULL, 0);
    inbox.come[0].tag = SHELL_SAYS_STOPPED;
    post("", "battery", NULL, 0);
    inbox.come[0].tag = SHELL_SAYS_BATTERY;
    post("gone", "gone", NULL, 0);
    post("weather", "rain", NULL, 0);
    shell_open_notices(&sh);
    press(OS_KEY_ENTER);
    CHECK_EQ(shell_open(&sh), 3);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    CHECK_EQ(inbox.come_n, 4);
    shell_open_notices(&sh);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(sh.dialog_open && shell_open(&sh) < 0);
    CHECK(!strcmp(sh.dialog.title, "gone"));
    press(OS_KEY_ENTER);
    CHECK(shell_notices_shown(&sh));
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(shell_device_shown(&sh));
    shell_open_notices(&sh);
    for (int i = 0; i < 3; i++)
        press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(shell_error_shown(&sh));
    press(OS_KEY_ESC);
    CHECK(shell_device_shown(&sh));
    /* The report is gone: the page of the device, which says so. */
    broken = false;
    shell_open_notices(&sh);
    for (int i = 0; i < 3; i++)
        press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(shell_device_shown(&sh));
}

static void muting(void)
{
    start();
    post("", "system", NULL, 0);
    post("tea", "ready", NULL, 0);
    shell_open_notices(&sh);
    press('m');
    CHECK(sh.dialog_open);
    press(OS_KEY_ESC);
    CHECK(!inbox_is_muted(&inbox, "tea"));
    press('m');
    /* Another one comes first while the question is open. */
    post("clock", "alarm", NULL, 0);
    press(OS_KEY_ENTER);
    CHECK(inbox_is_muted(&inbox, "tea"));
    CHECK_EQ(inbox.muted_n, 1);
    press(OS_KEY_DOWN);
    CHECK(selected("ready"));
    press('M');
    press(OS_KEY_LEFT);
    press(OS_KEY_ENTER);
    CHECK(inbox_is_muted(&inbox, "tea"));
    press('M');
    press(OS_KEY_ENTER);
    CHECK(!inbox_is_muted(&inbox, "tea"));
    press(OS_KEY_DOWN);
    CHECK(selected("system"));
    press('m');
    CHECK(sh.dialog_open && !sh.dialog.choices[1]);
    press(OS_KEY_ENTER);
    CHECK_EQ(inbox.muted_n, 0);
    char id[] = "m0";
    for (; id[1] < '8'; id[1]++)
        inbox_mute(&inbox, id);
    press(OS_KEY_UP);
    press('m');
    CHECK(sh.dialog_open && !sh.dialog.choices[1]);
    press(OS_KEY_ENTER);
    CHECK(!inbox_is_muted(&inbox, "tea"));
}

static void settings(void)
{
    start();
    for (const char *t = "notif"; *t; t++)
        press((uint16_t)*t);
    press(OS_KEY_ENTER);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    press(OS_KEY_ENTER);
    CHECK(inbox.quiet && !inbox.silent);
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(inbox.quiet && inbox.silent);
    press(OS_KEY_DOWN); /* There is no third row. */
    press(OS_KEY_ENTER);
    CHECK(!inbox.silent);
    inbox_mute(&inbox, "tea");
    inbox_mute(&inbox, "clock");
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(!inbox_is_muted(&inbox, "tea") && inbox_is_muted(&inbox, "clock"));
    press(OS_KEY_ENTER);
    CHECK_EQ(inbox.muted_n, 0);
    press(OS_KEY_ENTER); /* The row is gone, and Sound is selected. */
    CHECK(inbox.silent);
}

static void pictures(void)
{
    broken = false;
    start();
    shell_open_notices(&sh);
    moment("notices-empty");
    press(OS_KEY_ESC);
    post("tea", say("Your tea is ready", "Herbata gotowa", "Чай готов"), NULL, 0);
    moment("notices-home-1");
    post("calendar", say("Dentist", "Dentysta", "Стоматолог"), say("At 14:15", "O 14:15", "В 14:15"), 0);
    moment("notices-home-2");
    for (int i = 0; i < 3; i++)
        post("tea", "x", NULL, 0);
    if (language)
        moment("notices-home-5");
    press(OS_KEY_ENTER);
    if (!language)
        moment("notices-bell");
    press(OS_KEY_ESC);
    shell_status(&sh, 9, 3);
    if (!language)
        moment("notices-battery");
    sh.settings.face = UI_BIG;
    moment("notices-battery-big");
    shell_status(&sh, 78, 3);
    for (int look = 1; look < SHELL_LOOKS; look++) {
        char name[32];
        sh.settings.face = (uint8_t)look;
        snprintf(name, sizeof name, "notices-look-%d", look + 1);
        if (language == 2 || look == UI_HANDS) /* The longest words, and the narrowest column. */
            moment(name);
    }
    sh.settings.face = 0;

    /* What is new, with what was read before it. */
    inbox_clear(&inbox);
    post("weather", say("Frost at night", "W nocy przymrozek", "Ночью заморозки"),
         say("Down to −4°, take care on the roads tomorrow morning", "Do −4°, rano na drogach będzie ślisko i mgliście",
             "До −4°, утром скользко"), NOW_S - 20 * 3600);
    inbox_seen(&inbox);
    inbox_left(&inbox);
    post("", say("Battery at 15%", "Bateria: 15%", "Батарея: 15%"),
         say("Plug it in soon", "Podłącz ładowarkę", "Подключите зарядку"), NOW_S - 3600);
    inbox.come[0].tag = SHELL_SAYS_BATTERY;
    post("calendar", say("Dentist, Main Street 14, second floor", "Dentysta, ulica Główna 14, drugie piętro",
                         "Стоматолог, Главная 14"),
         say("At 14:15", "O 14:15", "В 14:15"), 0);
    shell_open_notices(&sh);
    moment("notices-list");
    press(OS_KEY_DOWN);
    press(OS_KEY_DOWN);
    press(OS_KEY_DOWN);
    moment("notices-clear");
    press(OS_KEY_UP);
    press('m');
    moment("notices-mute");
    press(OS_KEY_ENTER);
    press('m');
    moment("notices-unmute");
    press(OS_KEY_ESC);
    press(OS_KEY_UP);
    press('m');
    moment("notices-mute-system");
    press(OS_KEY_ENTER);
    char id[] = "m0";
    for (; id[1] < '7'; id[1]++) /* With the muted one, eight. */
        inbox_mute(&inbox, id);
    press(OS_KEY_UP);
    press('m');
    moment("notices-mute-full");
    press(OS_KEY_ENTER);
    for (id[1] = '0'; id[1] < '7'; id[1]++)
        inbox_unmute(&inbox, id);

    /* More than the list holds, from days ago too. */
    for (int i = 0; i < 6; i++)
        post("tea", say("Water the plants", "Podlej kwiaty", "Полить цветы"), NULL,
             NOW_S - (uint32_t)(3 * i + 1) * DAY);
    for (int i = 0; i < 7; i++)
        post("clock", say("Time is up", "Czas minął", "Время вышло"),
             say("Pasta", "Makaron", "Макароны"), NOW_S - (uint32_t)i * 9 * DAY);
    CHECK_EQ(inbox.come_n, INBOX_MAX);
    press(OS_KEY_ESC);
    shell_open_notices(&sh);
    for (int i = 0; i < 4; i++)
        press(OS_KEY_DOWN);
    moment("notices-many");
    for (int i = 0; i < 4; i++)
        press(OS_KEY_DOWN);
    moment("notices-older");

    inbox_mute(&inbox, "calendar");
    press(OS_KEY_ESC);
    for (const char *t = "settings"; *t; t++)
        press((uint16_t)*t);
    press(OS_KEY_ENTER);
    for (int i = 0; i < 4; i++)
        press(OS_KEY_DOWN);
    inbox_set(&inbox, true, false);
    moment("notices-settings-row");
    press(OS_KEY_ENTER);
    moment("notices-settings");
}

static uint32_t seed = 1;
static uint32_t rnd(uint32_t n)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % n;
}

/* Keys and arrivals at random. The screen always draws, and its selection is within the list. */
static void anything(void)
{
    static const uint16_t keys[] = {OS_KEY_UP, OS_KEY_DOWN, OS_KEY_DOWN, OS_KEY_ENTER,
                                    OS_KEY_BACKSPACE, 'm', OS_KEY_ESC, OS_KEY_LEFT};
    start();
    int shown = 0;
    for (int i = 0; i < 20000; i++) {
        switch (rnd(4)) {
        case 0:
            inbox_post(&inbox, rnd(5) ? APPS[rnd(COUNT)].id : "gone", (uint16_t)rnd(6), "Żółć", "ż",
                       rnd(3) ? 0 : NOW_S + rnd(90), NOW_S);
            shell_notices(&sh);
            break;
        case 1: {
            bool loud;
            inbox_due(&inbox, NOW_S + rnd(100), (uint32_t)i, &loud);
            shell_notices(&sh);
            break;
        }
        case 2:
            press(keys[rnd(sizeof keys / sizeof *keys)]);
            break;
        default:
            if (!rnd(4))
                shell_open_notices(&sh);
        }
        shell_open(&sh);
        if (!rnd(8))
            draw();
        if (shell_notices_shown(&sh)) {
            shown++;
            CHECK(sh.notice <= inbox.come_n);
            CHECK_EQ(inbox_unread(&inbox), 0);
        }
    }
    CHECK(shown > 5000);
}

int main(void)
{
    opening();
    up_belongs_to_what_runs();
    moving();
    entering();
    muting();
    settings();
    anything();
    for (language = 0; language < 3; language++)
        pictures();
    TEST_END();
}
