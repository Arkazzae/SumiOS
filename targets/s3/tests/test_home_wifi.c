/* What Wi-Fi changes on the shell's screens (home.c), with the real shell and
 * stand-ins for the manager, the clock and the runtime: the time that comes
 * with a join, the bars, and that nothing else draws the screen again. */
#include "../home.c"
#include "test.h"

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

static uint8_t record[FIELDS] = {[ENABLED] = 1, [DONE] = 1, [CLOCK_24] = 1};
size_t s3_app_load(const char *id, const char *key, void *out, size_t size)
{
    (void)id;
    if (strcmp(key, S3_HOME_KEY) || size != sizeof record)
        return 0;
    memcpy(out, record, size);
    return size;
}
bool s3_app_save(const char *id, const char *key, const void *data, size_t size)
{
    (void)id, (void)key, (void)data, (void)size;
    return true;
}
enum s3_storage s3_storage(void) { return S3_RAM; }
size_t s3_store_free(void) { return 0; }

static s3_home_frame_t frame;
s3_home_frame_t *s3_home_frame(void) { return &frame; }
uint8_t *s3_app_buffer(unsigned size) { (void)size; return NULL; }
void s3_prepare_scene(const gfx_scene_t *s) { (void)s; }
void s3_home_app(int index, const char *language, shell_app_t *out)
{
    (void)index, (void)language;
    *out = (shell_app_t){0};
}
const uint8_t *s3_home_cover(int index, uint8_t *room) { (void)index, (void)room; return NULL; }
int s3_apps_count(void) { return 0; }
int s3_apps_find(const char *id) { (void)id; return -1; }
uint32_t s3_apps_generation(void) { return 1; }
bool s3_apps_look(uint8_t *work, bool offer) { (void)work, (void)offer; return false; }
library_app_t s3_apps_app(int k, const char *language)
{
    (void)k, (void)language;
    return (library_app_t){0};
}
void s3_select(desktop_t *desktop, unsigned selection) { (void)desktop, (void)selection; }
bool s3_card_foreign(void) { return false; }
void s3_files_release(void) {}
bool os_space(uint32_t *a, uint32_t *b) { (void)a, (void)b; return false; }
bool s3_consent_list(desktop_t *desktop) { (void)desktop; return false; }
bool s3_consent_listed(void) { return false; }
bool s3_crash_last(s3_crash_t *c) { (void)c; return false; }
void s3_crash_text(const s3_crash_t *c, char out[S3_CRASH_TEXT]) { (void)c, (void)out; }
uint32_t s3_played_seconds(const char *id) { (void)id; return 0; }
static const s3_notice_t quiet;
const s3_notice_t *s3_notice_at(unsigned i) { (void)i; return &quiet; }
const char *s3_notice_owner(unsigned i) { (void)i; return ""; }
void s3_notice_dismiss(unsigned i) { (void)i; }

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
    TEST_END();
}
