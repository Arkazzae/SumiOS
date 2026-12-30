/* What Wi-Fi changes on the shell's screens (home.c), with the real shell and
 * stand-ins for the manager, the clock and the runtime: the time that comes
 * with a join, the bars, and that nothing else draws the screen again. */
#include "../home.c"
#include "test.h"
#include "home_stands.h"

static desktop_t d = {.battery = 80, .no_launcher = true};
static s3_wifi_net_t net;
static bool joined, changed;
static int64_t utc = INT64_MIN;
static link_t *told; /* The links that the manager writes. */

/* ---- Stand-ins ---- */

void s3_wifi_system_start(const s3_radio_port_t *radio, link_t *l, uint32_t now)
{
    CHECK(!radio && l == &links);
    (void)now;
    told = l;
    l->wifi.on = true;
}
void s3_wifi_system_clock(bool automatic) { (void)automatic; }
bool s3_wifi_system_ask(link_request_t *r) { (void)r; return false; }
bool s3_wifi_changed(void) { bool c = changed; changed = false; return c; }
bool s3_wifi_refused(void) { return false; }
bool s3_wifi_unsaved(void) { return false; }
bool s3_wifi_joined(s3_wifi_net_t *out)
{
    *out = net;
    return joined;
}

int64_t s3_wall_utc(void) { return utc == INT64_MIN ? utc : utc + d.now; }
void s3_wall_set_utc(int64_t seconds) { (void)seconds; }
bool s3_wall_automatic(void) { return true; }
bool s3_wall_set_automatic(bool on) { (void)on; return true; }

/* ---- Help ---- */

static unsigned drawn; /* Turns that asked for a new picture. */

/* `ms` of turns of the runtime's loop, a hundredth of a second each. */
static void turns(unsigned ms)
{
    for (unsigned i = 0; i < ms; i += 10) {
        d.now += 10000;
        if (s3_home_wifi_step(d.now)) {
            ++drawn;
            s3_home_render(&d);
        }
    }
}

static unsigned redrawn(void)
{
    unsigned n = drawn;
    drawn = 0;
    return n;
}

static void level(int rssi)
{
    net.rssi = (int8_t)rssi;
    turns(10);
}

static void press(unsigned code)
{
    s3_home_key(&d, (os_key_t){.code = (uint16_t)code, .kind = OS_PRESS});
}

/* The row in Settings opens the system's list, and a refusal says why. */
static void outside(void)
{
    for (const char *p = "this dev"; *p; ++p)
        press((unsigned char)*p);
    press(OS_KEY_ENTER);
    CHECK(shell_device_shown(&shell));
    for (int i = 0; i < 30; ++i)
        press(OS_KEY_DOWN);
    press(OS_KEY_UP);
    CHECK(!outside_lists && d.view == HOME);
    press(OS_KEY_ENTER);
    CHECK(outside_lists == 1 && d.view == ALLOWING && resume);
    d.view = HOME;
    s3_home_render(&d);
    CHECK(shell_device_shown(&shell)); /* Back on the row it came from. */

    static const struct { int why; text_t says; } refusals[] = {
        {S3_APPS_OFF, TEXT_CARD_OUT_OFF}, {S3_APPS_RESERVED, TEXT_CARD_OUT_RESERVED},
        {S3_APPS_UNLISTED, TEXT_CARD_OUT_UNLISTED}, {S3_APPS_FOREIGN, TEXT_CARD_APP_FOREIGN},
        {S3_APPS_FULL, TEXT_FULL},
    };
    memcpy(d.app, "tetris", 7);
    for (unsigned i = 0; i < sizeof refusals / sizeof *refusals; ++i) {
        d.refused = refusals[i].why;
        s3_home_refuse(&d);
        CHECK(shell.dialog_open && !strcmp(shell.dialog.body, s3_text(refusals[i].says)));
        press(OS_KEY_ENTER);
        CHECK(!shell.dialog_open);
    }
}

int main(void)
{
    d.now = 1000000;
    s3_home_start(&d, true);
    s3_home_wifi(0);
    s3_home_render(&d);
    CHECK(told == &links && !shell.clock_known);
    turns(60000);
    CHECK_EQ(redrawn(), 0);
    CHECK_EQ(s3_home_bars(), 0);

    /* A join, and the time a moment later: the open home screen has both. */
    joined = changed = true;
    net.rssi = -70;
    turns(500);
    CHECK_EQ(redrawn(), 1);
    CHECK_EQ(s3_home_bars(), 2);
    CHECK(!shell.clock_known);
    utc = INT64_C(1798000000000000) - d.now;
    links.synced = 1798000000;
    changed = true;
    turns(500);
    CHECK_EQ(redrawn(), 1);
    CHECK(shell.clock_known && shell.utc == utc);

    /* A signal that wavers on an edge draws nothing. One that moves does. */
    for (int i = 0; i < 100; ++i)
        level(i & 1 ? -61 : -62);
    CHECK_EQ(redrawn(), 0);
    level(-60);
    CHECK_EQ(s3_home_bars(), 3);
    for (int i = 0; i < 100; ++i)
        level(i & 1 ? -60 : -63);
    CHECK_EQ(s3_home_bars(), 3);
    CHECK_EQ(redrawn(), 1);
    level(-64);
    CHECK_EQ(s3_home_bars(), 2);
    level(-78);
    CHECK_EQ(s3_home_bars(), 2);
    CHECK_EQ(redrawn(), 1);
    level(-79);
    CHECK_EQ(s3_home_bars(), 1);
    level(-76);
    CHECK_EQ(s3_home_bars(), 1);
    level(-75);
    CHECK_EQ(s3_home_bars(), 2);
    CHECK_EQ(redrawn(), 2);
    /* From one end to the other at once. */
    level(-90);
    CHECK_EQ(s3_home_bars(), 1);
    level(-40);
    CHECK_EQ(s3_home_bars(), 3);
    CHECK_EQ(redrawn(), 2);

    /* Wi-Fi goes off: no bars, and the clock goes on. */
    joined = false;
    changed = true;
    turns(120000);
    CHECK_EQ(redrawn(), 1);
    CHECK_EQ(s3_home_bars(), 0);
    CHECK(shell.clock_known && shell.utc == utc);
    /* The next network starts from its own strength. */
    joined = changed = true;
    level(-62);
    CHECK_EQ(s3_home_bars(), 2);
    outside();

    /* What a screenshot asks: the editors for a password, pairing and the Portal. */
    for (uint8_t edit = 0; edit < 8; ++edit) {
        shell.edit = edit;
        CHECK_EQ(s3_home_secret(), edit == 1 || edit == 4 || edit == 6);
    }
    TEST_END();
}
