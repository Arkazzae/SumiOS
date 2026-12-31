/* The actual pre-desktop input loop and strip renderer on a wraparound
 * 40 MHz clock. The queue holds short taps from the verification pass. */
#include "../boot/loader/menu.h"
#include "../boot/loader/screen.h"
#include "../keys.h"
#include "../panel.h"
#include "common/picture.h"
#include "test.h"
#include <string.h>

enum { MS = 40000, BASE = UINT32_MAX - 100 * MS };
volatile uint32_t s3_panel_handoff;
static uint32_t ticks, down, up, disconnect;
static unsigned boot, index_, shots, fail, event_count, rows;
static struct { uint32_t at; uint16_t code; uint8_t kind; } events[12];
static uint16_t frame[135][240];

static unsigned ms(void) { return (ticks - BASE) / MS; }
uint32_t cycles(void);
uint32_t cycles(void) { return ticks += MS / 4; }
bool s3_keys_waiting(void) { return index_ < event_count && ms() >= events[index_].at; }
bool s3_button(void) { return ms() >= down && ms() < up; }
bool s3_keys_lost(void) { return ms() >= disconnect; }
uint16_t s3_keys_boot(void) { return (uint16_t)boot; }

bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out)
{
    (void)map;
    (void)now;
    if (!s3_keys_waiting())
        return false;
    *out = (os_key_t){.code = events[index_].code, .kind = events[index_].kind};
    ++index_;
    return true;
}

void loader_screen_set(unsigned percent)
{
    CHECK(percent >= S3_PANEL_HANDOFF && percent <= 100);
    S3_PANEL_HANDOFF = percent;
}

bool s3_panel_rows(unsigned y, unsigned count, const uint16_t *pixels)
{
    CHECK(y + count <= 135 && count && count <= 4 && pixels);
    rows += count;
    if (!y || (rows == count && y == 104))
        ++shots;
    if (fail && fail == shots)
        return false;
    memcpy(frame + y, pixels, count * sizeof frame[0]);
    ticks += MS / 2;
    return true;
}

static void reset(void)
{
    ticks = BASE;
    down = up = event_count = boot = index_ = shots = fail = rows = 0;
    disconnect = UINT32_MAX;
    S3_PANEL_HANDOFF = S3_BOOT_READY;
}

static void press(unsigned at, uint16_t code)
{
    events[event_count].at = at;
    events[event_count].code = code;
    events[event_count++].kind = OS_PRESS;
}

static void screens(void)
{
    static const char languages[][3] = {"pl", "en", "es", "de", "fr", "ru", "??"};
    loader_menu_t menu = {0};
    for (unsigned l = 0; l < sizeof languages / sizeof *languages; ++l) {
        memcpy(menu.language, languages[l], 3);
        for (int guest = 0; guest < 2; ++guest) {
            menu.guest = guest;
            for (int state = MENU_HINT; state <= MENU_WAIT; ++state) {
                if (!guest && state == MENU_FOURTH)
                    continue;
                reset();
                memset(frame, 0, sizeof frame);
                CHECK(loader_draw(&menu, state));
                CHECK_EQ(rows, state == MENU_HINT ? 31 : 135);
                if (guest && state == MENU_SECOND) {
                    if (!strcmp(menu.language, "pl"))
                        CHECK(picture_same("tests/screens/boot-menu-pl.png", frame[0], 240, 135));
                    if (!strcmp(menu.language, "en"))
                        CHECK(picture_same("tests/screens/boot-menu-en.png", frame[0], 240, 135));
                }
                unsigned ink = 0;
                for (int y = 0; y < 135; ++y) {
                    CHECK(!frame[y][239]);
                    for (int x = 0; x < 240; ++x)
                        ink += frame[y][x] == 65535;
                }
                CHECK(ink > 30);
                if (state >= MENU_HOME && state <= MENU_FOURTH)
                    CHECK_EQ(frame[42 + (state - MENU_HOME) * 26][51], 65535);
            }
        }
    }
}

static void choices(void)
{
    loader_menu_t menu = {0};
    reset();
    ticks += 1200 * MS; /* The mapped check already used most of the window. */
    CHECK_EQ(loader_choose(&menu, BASE), PICK_HOME);
    CHECK(!shots && ms() >= MENU_SHORT_MS && ms() < MENU_SHORT_MS + 2);
    reset();
    boot = S3_KEY_ENTER;
    CHECK_EQ(loader_choose(&menu, BASE), PICK_HOME);
    CHECK(!shots && ms() < 2);
    reset();
    press(100, S3_KEY_ESC);
    events[0].kind = OS_RELEASE;
    press(200, S3_KEY_ENTER);
    events[1].kind = OS_REPEAT;
    press(300, S3_KEY_ESC);
    press(350, S3_KEY_DOWN);
    press(400, S3_KEY_ENTER);
    ticks += 2900 * MS;
    CHECK_EQ(loader_choose(&menu, BASE), PICK_FILES);
    CHECK_EQ(shots, 2);
    reset();
    menu.files = true;
    down = 1;
    up = 10;
    CHECK_EQ(loader_choose(&menu, BASE), PICK_HOME);
    CHECK(!shots && ms() >= MENU_LONG_MS);
    reset();
    up = 9999; /* G0 held through reset. */
    CHECK_EQ(loader_choose(&menu, BASE), PICK_HOME);
    CHECK(!shots);
    reset();
    down = 20;
    up = 100;
    press(100, S3_KEY_RIGHT);
    press(150, S3_KEY_DOWN);
    press(200, S3_KEY_ENTER);
    CHECK_EQ(loader_choose(&menu, BASE), PICK_SETTINGS);
    CHECK_EQ(shots, 3);

    menu.guest = true;
    reset();
    boot = S3_KEY_ENTER;
    CHECK_EQ(loader_choose(&menu, BASE), PICK_HOME);
    CHECK(shots == 1 && ms() >= MENU_IDLE_MS);
    reset();
    boot = S3_KEY_ESC;
    press(100, S3_KEY_DOWN);
    press(200, S3_KEY_ENTER);
    press(350, S3_KEY_ENTER); /* Cannot shorten or postpone cancellation. */
    CHECK_EQ(loader_choose(&menu, BASE), PICK_GUEST);
    CHECK(ms() >= 200 + MENU_CANCEL_MS && ms() < 250 + MENU_CANCEL_MS);
    reset();
    boot = S3_KEY_ESC;
    press(100, S3_KEY_DOWN);
    press(200, S3_KEY_ENTER);
    press(1100, S3_KEY_ESC);
    press(1150, S3_KEY_DOWN);
    press(1200, S3_KEY_ENTER);
    CHECK_EQ(loader_choose(&menu, BASE), PICK_FILES);
    for (int err = 0; err < 2; ++err) {
        reset();
        boot = S3_KEY_ESC;
        press(100, S3_KEY_DOWN);
        press(200, S3_KEY_ENTER);
        if (err)
            disconnect = 400;
        else
            fail = 3;
        CHECK_EQ(loader_choose(&menu, BASE), PICK_HOME);
    }
    reset();
    menu.locked = true;
    boot = S3_KEY_ESC;
    CHECK_EQ(loader_choose(&menu, BASE), PICK_MENU);
    CHECK(!shots);
    reset();
    menu.starting = true;
    press(800, S3_KEY_ESC);
    CHECK_EQ(loader_choose(&menu, BASE), PICK_MENU);
    CHECK_EQ(shots, 1);
    reset();
    CHECK_EQ(loader_choose(&menu, BASE), PICK_LATER);
    CHECK(ms() >= MENU_CANCEL_MS && shots == 1);
    reset();
    menu.locked = false;
    press(200, S3_KEY_ESC);
    press(250, S3_KEY_ENTER);
    CHECK_EQ(loader_choose(&menu, BASE), PICK_GUEST);
    CHECK_EQ(shots, 3);
    reset();
    menu.starting = false;
    menu.returning = true;
    CHECK_EQ(loader_choose(&menu, BASE), PICK_LATER);
    CHECK(!shots && ms() < 2);
}

/* The actual settings scanner, using the loader's read callback. Flash
 * writes are allowed only while preparing a fixture, never in the menu. */
static uint32_t fake_word;
#define GUEST_STORE fake_word
#include "../boot/loader/pick.c"

volatile uint32_t s3_stops;
static uint8_t volume[S3_VOLUME];
static bool preparing, read_error, missing, disappearing;
static guest_state_t guest_state;
static unsigned looks, disarms;
void guest_watchdog_stop(void)
{
    CHECK(!index_ && shots == 1); /* Before the first key. */
    ++disarms;
}

int rom_read(uint32_t offset, uint32_t *buffer, int32_t bytes)
{
    CHECK(offset >= 0x10000 && bytes > 0 && offset + bytes <= 0x10000 + sizeof volume);
    if (read_error)
        return -1;
    memcpy(buffer, volume + (offset - 0x10000), bytes);
    return 0;
}

bool s3_flash_program(unsigned at, const void *data, unsigned size)
{
    CHECK(preparing && at + size <= sizeof volume);
    memcpy(volume + at, data, size);
    return true;
}

bool s3_flash_erase(unsigned at)
{
    CHECK(preparing && at + S3_SECTOR <= sizeof volume);
    memset(volume + at, 255, S3_SECTOR);
    return true;
}

guest_state_t guest_look(const ota_io_t *io, guest_record_t *record)
{
    CHECK(io->read && !io->program && !io->erase && record);
    ++looks;
    return disappearing && looks > 1 ? GUEST_GOING : guest_state;
}

bool s3_keys_init(void) { return !missing; }

static void settings(const char *name, const void *value, unsigned size)
{
    static uint32_t scratch[S3_STORE_SCRATCH / 4];
    preparing = true;
    CHECK(s3_store_mount(scratch, sizeof scratch));
    CHECK(s3_app_save(S3_SYSTEM_ID, name, value, size));
    CHECK(s3_store_flush());
    preparing = false;
}

static void prepare(void)
{
    reset();
    fake_word = 0;
    guest_state = GUEST_HERE;
    missing = disappearing = read_error = false;
    looks = 0;
    s3_stops = s3_stops_word(0);
    memset(volume, 255, sizeof volume);
    settings(S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES);
    loader_menu_init(1);
    /* Esc, Down, Enter: guest if installed, files otherwise. */
    boot = S3_KEY_ESC;
    press(100, S3_KEY_DOWN);
    press(200, S3_KEY_ENTER);
}

static void policy(void)
{
    for (unsigned i = 0; i < 13; ++i) {
        prepare();
        switch (i) {
        case 0: loader_trial = true; break;
        case 1: settings(S3_FRESH_KEY, "1", 1); break;
        case 2: settings(S3_HOME_KEY, NULL, 0); break;
        case 3: settings(S3_HOME_KEY, (uint8_t[]){1, 0, 1, 0, 0, 0}, S3_HOME_BYTES); break;
        case 4: settings(S3_GUEST_KEY, (uint8_t[]){GUEST_NOTE_COPY}, 1); break;
        case 5: settings(S3_GUEST_KEY, (uint8_t[]){GUEST_NOTE_MOVE}, 1); break;
        case 6: settings("erase", "1", 1); break;
        case 7: read_error = true; break;
        case 8: missing = true; break;
        case 9: s3_stops = s3_stops_word(1); break;
        case 10: loader_menu_init(5); break;
        case 11: loader_menu_init(3); fake_word = guest_word_make(GUEST_BACK, 0, GUEST_BACK_STOPPED); break;
        case 12: loader_menu_init(12); fake_word = guest_word_make(GUEST_RUNS, GUEST_STARTS, 0); break;
        }
        loader_menu_hint(OTA_A);
        CHECK(!shots && !index_);
        CHECK_EQ(loader_menu_pick(), PICK_LATER);
    }
    for (unsigned i = 0; i < 7; ++i) {
        prepare();
        uint32_t slot = OTA_A, want = PICK_FILES;
        switch (i) {
        case 0: slot = OTA_B; break;
        case 1: guest_state = GUEST_GOING; break;
        case 2: guest_state = GUEST_NONE; break;
        case 3: guest_state = GUEST_UNKNOWN; break;
        case 4: settings(S3_LOCK_KEY, "?", 1); want = PICK_MENU; break;
        case 5: disappearing = true; want = PICK_HOME; break;
        case 6: want = PICK_GUEST; break;
        }
        loader_menu_hint(slot);
        CHECK(!index_);
        CHECK_EQ(loader_menu_pick(), want);
        CHECK(!fake_word);
    }
    CHECK(!disarms);
    prepare();
    loader_menu_init(12);
    fake_word = guest_word_make(GUEST_RUNS, 1, 0);
    event_count = 0;
    press(100, S3_KEY_DOWN);
    press(200, S3_KEY_DOWN);
    press(300, S3_KEY_DOWN);
    press(5000, S3_KEY_ENTER);
    loader_menu_hint(OTA_A);
    CHECK(!disarms);
    CHECK_EQ(loader_menu_pick(), PICK_SETTINGS);
    CHECK_EQ(disarms, 1);
    CHECK_EQ(fake_word, guest_word_make(GUEST_RUNS, 1, 0));
}

int main(void)
{
    screens();
    choices();
    policy();
    TEST_END();
}
