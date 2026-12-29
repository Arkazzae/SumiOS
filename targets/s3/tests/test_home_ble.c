/* Bluetooth on the shell's screens (home.c), with the real shell and a stand-in
 * for the task: what its keys ask for, what comes back, the four messages, and
 * a picture of every screen in both languages. */
#include "screen.h"
#include "../home.c"
#include "../ble/words.c"
#include "home_stands.h"

static desktop_t d = {.battery = 80, .no_launcher = true};

/* ---- Stand-ins ---- */

void s3_wifi_system_start(const s3_radio_port_t *radio, link_t *l, uint32_t now) { (void)radio, (void)l, (void)now; }
void s3_wifi_system_clock(bool automatic) { (void)automatic; }
bool s3_wifi_system_ask(link_request_t *r) { return r->ask == LINK_SCAN || r->ask == LINK_WIFI; }
bool s3_wifi_changed(void) { return false; }
bool s3_wifi_refused(void) { return false; }
bool s3_wifi_unsaved(void) { return false; }
bool s3_wifi_joined(s3_wifi_net_t *out) { (void)out; return false; }
int64_t s3_wall_utc(void) { return INT64_MIN; }
void s3_wall_set_utc(int64_t seconds) { (void)seconds; }
bool s3_wall_automatic(void) { return true; }
bool s3_wall_set_automatic(bool on) { (void)on; return true; }

static struct {
    link_t *links;
    link_request_t last;
    unsigned asked;
    bool changed;
    s3_ble_says_t says;
} ble;

void s3_ble_system_start(link_t *l)
{
    ble.links = l;
    l->bluetooth.on = true;
}
bool s3_ble_system_ask(const link_request_t *r)
{
    if (r->ask < LINK_BLUETOOTH || r->ask > LINK_FORGET_DEVICE)
        return false;
    ble.last = *r;
    ++ble.asked;
    if (r->ask == LINK_BLUETOOTH)
        ble.links->bluetooth.on = r->on;
    if (r->ask == LINK_PAIR)
        ble.links->bluetooth.pairing = true;
    if (r->ask == LINK_FORGET_DEVICE)
        --ble.links->bluetooth.count;
    return true;
}
bool s3_ble_changed(void) { bool c = ble.changed; ble.changed = false; return c; }
s3_ble_says_t s3_ble_says(void) { return ble.says; }
void s3_ble_read(void) { ble.says = S3_BLE_SAYS_NOTHING; }

/* ---- Help ---- */

static const char *language;

static void press(unsigned code)
{
    s3_home_key(&d, (os_key_t){.code = (uint16_t)code, .kind = OS_PRESS});
}

/* The picture of the screen when it has come to rest. */
static void shows(const char *name)
{
    char full[40];
    for (int i = 0; i < 40; ++i) {
        d.now += 50000;
        s3_home_render(&d);
    }
    snprintf(full, sizeof full, "bluetooth-%s-%s", name, language);
    approve(full, &scene);
}

/* The task says something, as runtime.c hears it. */
static bool turn(s3_ble_says_t what)
{
    ble.says = what;
    ble.changed = true;
    return s3_home_ble_step(true);
}

/* Settings, Bluetooth. */
static void page(void)
{
    s3_home_leave();
    press(OS_KEY_RIGHT);
    press(OS_KEY_LEFT);
    press(OS_KEY_ENTER);
    press(OS_KEY_DOWN);
    if (links.bluetooth.count == 1)
        shows("settings"); /* the same each time */
    press(OS_KEY_ENTER);
}

static void screens(void)
{
    memset(&links.bluetooth, 0, sizeof links.bluetooth);
    links.bluetooth.connected = links.bluetooth.code = -1;
    page();
    shows("off");
    press(OS_KEY_ENTER);
    CHECK(ble.last.ask == LINK_BLUETOOTH && ble.last.on && links.bluetooth.on);
    shows("on");

    /* A pairing, from its page to the device in the list. */
    press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    CHECK(ble.last.ask == LINK_PAIR);
    shows("waits");
    links.bluetooth.code = 482913;
    CHECK(turn(S3_BLE_SAYS_NOTHING));
    shows("code");
    links.bluetooth.pairing = false;
    links.bluetooth.code = -1;
    links.bluetooth.count = 2;
    links.bluetooth.connected = 1;
    turn(S3_BLE_SAYS_NOTHING);
    shows("devices");

    /* Forgetting one asks first. */
    unsigned asked = ble.asked;
    press(OS_KEY_ENTER);
    CHECK_EQ(ble.asked, asked);
    shows("forget");
    press(OS_KEY_RIGHT);
    press(OS_KEY_ENTER);
    CHECK(ble.last.ask == LINK_FORGET_DEVICE);

    /* A window that loses the radio: back on the list, with the reason. */
    static const struct { s3_ble_says_t what; const char *name; } says[] = {
        {S3_BLE_SAYS_WIFI, "wifi"}, {S3_BLE_SAYS_GAVE_WAY, "gave-way"},
        {S3_BLE_SAYS_NOT_STARTED, "not-started"}, {S3_BLE_SAYS_UNSAVED, "unsaved"},
    };
    for (unsigned i = 0; i < 4; ++i) {
        page();
        press(OS_KEY_DOWN);
        press(OS_KEY_DOWN);
        press(OS_KEY_ENTER);
        CHECK(ble.last.ask == LINK_PAIR && links.bluetooth.pairing);
        links.bluetooth.pairing = false;
        ble.says = says[i].what;
        ble.changed = true;
        s3_home_ble_step(false); /* over an app it is app_host.c's to say */
        CHECK(!shell.dialog_open && ble.says == says[i].what);
        CHECK(turn(says[i].what) && !ble.says && shell.dialog_open);
        shows(says[i].name);
        press(OS_KEY_ENTER);
        CHECK(!shell.dialog_open && !s3_home_ble_step(true));
        asked = ble.asked;
        press(OS_KEY_ESC); /* from the list, not from a page that still waits */
        CHECK_EQ(ble.asked, asked);
    }

    /* Four devices: said on the page itself, by the shell. */
    links.bluetooth.count = LINK_DEVICES_MAX;
    page();
    for (int i = 0; i < 5; ++i)
        press(OS_KEY_DOWN);
    press(OS_KEY_ENTER);
    links.bluetooth.pairing = false;
    links.bluetooth.failed = true;
    links.bluetooth.reason = LINK_FULL;
    turn(S3_BLE_SAYS_NOTHING);
    shows("full");
    press(OS_KEY_ESC);
}

/* Each language has its column, the others English, and every line fits. */
static void words(void)
{
    static const char *const says[][2] = {{"en", "This was not saved"}, {"pl", "Nie udało się tego zapisać"},
                                          {"ru", "Не удалось сохранить"}, {"es", "No se pudo guardar"},
                                          {"fr", "Enregistrement impossible"}, {"de", "Nicht gespeichert"},
                                          {"it", "This was not saved"}};
    s3_preferences_t *p = (s3_preferences_t *)s3_preferences(), was = *p;
    for (unsigned i = 0; i < sizeof says / sizeof *says; ++i) {
        memcpy(p->language, says[i][0], 3);
        CHECK(!strcmp(s3_ble_words(S3_BLE_SAYS_UNSAVED), says[i][1]));
        for (unsigned what = 0; what < S3_BLE_SAYINGS; ++what) {
            const char *s = s3_ble_words(what);
            CHECK(!what == !*s && gfx_text_width(&gfx_font_inter_12_600, s, strlen(s), 0) <= GFX_W - 24);
        }
    }
    *p = was;
}

int main(void)
{
    words();
    static const char *const languages[] = {"en", "pl"};
    for (unsigned i = 0; i < 2; ++i) {
        language = languages[i];
        s3_preferences_t p = *s3_preferences();
        memcpy(p.language, language, 3);
        CHECK(s3_preferences_apply(p));
        d.now = 1000000;
        s3_home_start(&d, true);
        s3_home_wifi(0);
        s3_home_ble();
        CHECK(ble.links == &links && config.bluetooth);
        s3_home_render(&d);
        screens();
    }
    TEST_END();
}
