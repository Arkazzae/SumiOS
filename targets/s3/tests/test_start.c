/* What comes after the system's own start: the decision for every combination,
 * and the boot window on a clock, a keyboard and a panel of the
 * test, with what each of them was asked. */
#include "../update/ota.h"
#include "../boot/loader/image.h"
#undef OTA_RUNNING
static ota_running_t running;
#define OTA_RUNNING (&running)
static uint32_t watchdog[64];
#define S3_TG0(offset) (watchdog[(offset) / 4])
static void *trial_record(void);
#define S3_TRIAL ((volatile s3_trial_t *)trial_record())
static unsigned back;
#include "../guest/window.c"
#include "../guest/choose.c"
#include "../../../tests/test.h"
#include "sumios/files.h"
#include <stdio.h>

/* The loader header above defines the record after the register macros. */
static void *trial_record(void)
{
    static s3_trial_t trial;
    return &trial;
}

/* ---- The board ---- */

enum { MS = 240000, POLL = 2000, PICTURE = 20 * MS };
unsigned s3_ticks_us = 240;
bool s3_guest_there;
static uint32_t clock_now, began;
static struct {
    unsigned clock, keys, button, boot, show, light, other;
} asked;
static bool home_editing, panel_dead;
static uint16_t before;
static ui_frac_t bar;

guest_back_t s3_guest_back(void) { return (guest_back_t)back; }

uint32_t s3_start_cycles(void)
{
    ++asked.clock;
    return clock_now += POLL;
}

static uint32_t ms(void) { return (clock_now - began) / MS; }

/* Key events with the time at which the keyboard has them. */
static struct { uint32_t at; uint16_t code; uint8_t kind; } script[12];
static unsigned scripted, given;
static void at(uint32_t when, uint16_t code, os_key_kind_t kind)
{
    script[scripted].at = when;
    script[scripted].code = code;
    script[scripted++].kind = (uint8_t)kind;
}
bool s3_keys_waiting(void) { return given < scripted && ms() >= script[given].at; }
bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out)
{
    (void)map, (void)now;
    ++asked.keys;
    if (!s3_keys_waiting())
        return false;
    *out = (os_key_t){.code = script[given].code, .kind = script[given].kind};
    ++given;
    return true;
}
uint16_t s3_keys_boot(void) { return before; }
static uint32_t down, up; /* G0 is held from the one to the other. */
bool s3_button(void)
{
    ++asked.button;
    return ms() >= down && ms() < up;
}
void s3_home_boot(ui_frac_t progress, bool choice)
{
    ++asked.boot;
    CHECK(choice);
    CHECK(progress >= S3_BOOT_READY * UI_ONE / 100 && progress >= bar && progress < UI_ONE);
    bar = progress;
}
bool s3_show(const desktop_t *d)
{
    (void)d;
    ++asked.show;
    clock_now += PICTURE;
    return !panel_dead;
}
void s3_panel_light(uint8_t level)
{
    ++asked.light;
    CHECK(asked.show && level == 77);
}
uint8_t s3_brightness(void) { return 77; }
bool s3_home_editing(void) { return home_editing; }

/* ---- The settings and the card ---- */

static uint8_t value[80];
static size_t length;
static unsigned saves, folders, entries, closes;
static bool full;
size_t s3_app_load(const char *id, const char *name, void *data, size_t capacity)
{
    CHECK(!strcmp(id, S3_SYSTEM_ID) && !strcmp(name, S3_GUEST_KEY));
    if (length <= capacity)
        memcpy(data, value, length);
    return length;
}
bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    CHECK(!strcmp(id, S3_SYSTEM_ID) && !strcmp(name, S3_GUEST_KEY) && size <= sizeof value);
    if (full)
        return false;
    saves += size != length || (size && memcmp(value, data, size));
    if (size)
        memcpy(value, data, size);
    length = size;
    return true;
}
static const struct { const char *name; bool folder; } *listing;
static unsigned listed;
static os_error_t error;
os_error_t os_error(void) { return error; }
os_folder_t *os_folder_open(const char *path)
{
    CHECK(!strcmp(path, "/firmware"));
    ++folders;
    entries = 0;
    return error ? NULL : (os_folder_t *)&listed;
}
bool os_folder_next(os_folder_t *folder, os_entry_t *entry)
{
    (void)folder;
    if (entries == listed)
        return false;
    strcpy(entry->name, listing[entries].name);
    entry->folder = listing[entries++].folder;
    return true;
}
void os_folder_close(os_folder_t *folder) { (void)folder; ++closes; }

/* ---- The decision ---- */

static void decides(void)
{
    unsigned seen[4] = {0};
    for (unsigned bits = 0; bits < 96; ++bits)
        for (unsigned why = 0; why <= GUEST_BACK_FLASH; ++why) {
            s3_start_t f = {
                .guest = bits & 1, .files = bits & 2, .keyboard = bits & 4,
                .trial = bits & 8, .setup = bits & 16, .back = (guest_back_t)why,
                .key = bits < 32 ? 0 : bits < 64 ? S3_KEY_ENTER : S3_KEY_ESC,
            };
            s3_next_t want;
            if (!f.keyboard || f.trial || f.setup)
                want = START_SYSTEM;
            else if (f.guest && (why == GUEST_BACK_STOPPED || why == GUEST_BACK_RECORD || why == GUEST_BACK_FLASH))
                want = START_BACK;
            else if (!f.key)
                want = START_WINDOW;
            else
                want = f.guest || f.files || f.key == S3_KEY_ESC ? START_CHOICE : START_SYSTEM;
            CHECK_EQ(s3_start_next(&f), want);
            ++seen[want];
        }
    CHECK(seen[START_SYSTEM] && seen[START_WINDOW] && seen[START_CHOICE] && seen[START_BACK]);
}

/* ---- The window ---- */

static desktop_t d;
static void fresh(void)
{
    memset(&asked, 0, sizeof asked);
    memset(watchdog, 0, sizeof watchdog);
    d = (desktop_t){.keyboard = true, .shell = true};
    running = (ota_running_t){.state = OTA_STABLE};
    home_editing = panel_dead = s3_guest_there = false;
    before = 0;
    back = scripted = given = down = up = 0;
    length = 0;
    bar = 0;
    clock_now = 0u - 700u * MS; /* The counter turns over within the window. */
    began = clock_now;
}

static void note(uint8_t flags)
{
    value[0] = flags;
    length = 1;
}

/* Nothing but the record's bytes in RAM: no clock, no key, no picture. */
static void untouched(void)
{
    CHECK(!asked.clock && !asked.keys && !asked.button && !asked.boot && !asked.show && !asked.light);
    CHECK(!watchdog[0x60 / 4] && clock_now == began && !folders && !saves);
}

static void nothing_to_choose(void)
{
    fresh();
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    CHECK(ms() >= 1500 && ms() < 1530 && asked.show && !folders && !saves);
    fresh(); /* Esc can ask for a new file, even without a previous listing. */
    before = S3_KEY_ESC;
    CHECK_EQ(s3_start_screen(&d), START_CHOICE);
    untouched();
    fresh(); /* Enter still goes on to the desktop in that case. */
    before = S3_KEY_ENTER;
    note(GUEST_NOTE_WARNED);
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    untouched();
    fresh(); /* A keyboard that does not answer, */
    d.keyboard = false;
    s3_guest_there = true;
    back = GUEST_BACK_STOPPED;
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    untouched();
    fresh(); /* a system on trial, */
    running.state = OTA_TRIAL;
    s3_guest_there = true;
    before = S3_KEY_ESC;
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    untouched();
    fresh(); /* and one that nobody has set up. */
    home_editing = true;
    note(GUEST_NOTE_FILES);
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    untouched();
    fresh();
    d.shell = false;
    note(GUEST_NOTE_FILES);
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    untouched();
    /* These have an answer without a window. */
    fresh();
    before = S3_KEY_ENTER;
    note(GUEST_NOTE_FILES);
    CHECK_EQ(s3_start_screen(&d), START_CHOICE);
    untouched();
    fresh();
    s3_guest_there = true;
    back = GUEST_BACK_STOPPED;
    CHECK_EQ(s3_start_screen(&d), START_BACK);
    untouched();
}

static void waits(void)
{
    fresh();
    at(300, S3_KEY_ESC, OS_RELEASE);
    at(400, S3_KEY_ESC, OS_REPEAT);
    at(1300, S3_KEY_ESC, OS_PRESS);
    at(1300, S3_KEY_ESC, OS_RELEASE);
    CHECK_EQ(s3_start_screen(&d), START_CHOICE);
    CHECK(ms() >= 1300 && ms() < 1330 && given == scripted);

    fresh();
    note(GUEST_NOTE_FILES);
    at(100, 'x', OS_PRESS);
    at(200, 'x', OS_RELEASE);
    at(300, S3_KEY_ENTER, OS_RELEASE); /* Held since before the start. */
    at(400, S3_KEY_ENTER, OS_REPEAT);
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    CHECK(ms() >= 2000 && ms() < 2030 && given == scripted);
    CHECK(asked.show > 40 && asked.show == asked.boot && asked.show == asked.light && bar > UI_ONE * 9 / 10);
    CHECK_EQ(watchdog[0x60 / 4], 1);

    fresh(); /* Pressed while the panel was set up: no picture. */
    s3_guest_there = true;
    at(0, 'x', OS_PRESS);
    at(0, S3_KEY_ENTER, OS_PRESS);
    at(0, S3_KEY_ENTER, OS_RELEASE);
    CHECK_EQ(s3_start_screen(&d), START_CHOICE);
    CHECK(!asked.show && ms() < 1);

    fresh();
    s3_guest_there = true;
    at(1900, S3_KEY_ENTER, OS_PRESS);
    CHECK_EQ(s3_start_screen(&d), START_CHOICE);
    CHECK(ms() >= 1900 && ms() < 1930);

    fresh();
    s3_guest_there = panel_dead = true;
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    CHECK_EQ(asked.show, 1);
}

/* Keys from before the desktop never reach it, whatever comes next. */
static void forgotten(void)
{
    static const uint16_t codes[] = {S3_KEY_ENTER, S3_KEY_ESC, 'x'};
    for (unsigned i = 0; i < 3; ++i)
        for (unsigned full_ = 0; full_ < 2; ++full_)
            for (unsigned way = 0; way < 4; ++way) {
                fresh();
                for (unsigned k = 0; k < (full_ ? 5 : 1); ++k) {
                    at(0, codes[i], OS_PRESS);
                    if (full_)
                        at(0, codes[i], OS_RELEASE);
                }
                s3_guest_there = way > 0;
                back = way == 2 ? GUEST_BACK_STOPPED : 0;
                before = way == 3 ? S3_KEY_ENTER : 0;
                s3_next_t next = s3_start_screen(&d);
                bool choice = way == 3 || codes[i] == S3_KEY_ESC || (way && codes[i] == S3_KEY_ENTER);
                CHECK_EQ(next, way == 2 ? START_BACK : choice ? START_CHOICE : START_SYSTEM);
                CHECK(given == scripted && !s3_keys_waiting());
                if (!way && codes[i] != 'x')
                    CHECK(!asked.show);
            }
    fresh(); /* During a picture that ends the window. */
    s3_guest_there = panel_dead = true;
    at(10, S3_KEY_ENTER, OS_PRESS);
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    CHECK_EQ(given, 1);
}

static void button(void)
{
    static const struct { uint32_t down, up; s3_next_t want; } cases[] = {
        {500, 600, START_CHOICE},
        {1, 100, START_CHOICE},
        {500, 524, START_SYSTEM},  /* It bounced. */
        {0, 9000, START_SYSTEM},   /* Held since the start, */
        {0, 800, START_SYSTEM},    /* and let go. */
        {1990, 9000, START_SYSTEM}, /* Too late to be sure of. */
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        fresh();
        note(GUEST_NOTE_FILES);
        down = cases[i].down;
        up = cases[i].up;
        CHECK_EQ(s3_start_screen(&d), cases[i].want);
    }
}

/* ---- The record and the folder ---- */

static void record(void)
{
    guest_note_t n;
    fresh();
    guest_note_load(&n);
    CHECK(!n.flags && !n.name[0]);
    n.flags = GUEST_NOTE_FILES | GUEST_NOTE_COPY;
    memset(n.name, 'a', GUEST_NAME - 1);
    CHECK(guest_note_save(&n) && length == GUEST_NAME);
    CHECK(guest_note_set(GUEST_NOTE_WARNED, true));
    guest_note_load(&n);
    CHECK(n.flags == (GUEST_NOTE_FILES | GUEST_NOTE_COPY | GUEST_NOTE_WARNED) && strlen(n.name) == GUEST_NAME - 1);
    CHECK(guest_note_set(GUEST_NOTE_COPY, false));
    guest_note_load(&n);
    CHECK(n.flags == (GUEST_NOTE_FILES | GUEST_NOTE_WARNED) && !n.name[0] && length == 1);
    CHECK(guest_note_set(GUEST_NOTE_FILES | GUEST_NOTE_WARNED, false) && !length);
    length = sizeof value; /* Of a system with more in it. */
    memset(value, 0xff, sizeof value);
    guest_note_load(&n);
    CHECK(!n.flags && !n.name[0]);
    length = sizeof n;
    guest_note_load(&n);
    CHECK(!n.flags && !n.name[0]);
    full = true;
    CHECK(!guest_note_set(GUEST_NOTE_FILES, true));
    full = false;
}

static void folder(void)
{
    static const struct { const char *name; bool is; } names[] = {
        {"a.bin", true}, {"Some Tool 1.2.BIN", true}, {".hidden.bin", true}, {"zażółć.bin", true},
        {".bin", false}, {"bin", false}, {"", false}, {"._a.bin", false}, {"a.bin.txt", false}, {"a_bin", false},
        {"a.elf", false},
        {"a123456789012345678901234567890123456789012345678901234567.bin", true},
        {"a1234567890123456789012345678901234567890123456789012345678.bin", true},
        {"a12345678901234567890123456789012345678901234567890123456789.bin", false},
    };
    for (unsigned i = 0; i < sizeof names / sizeof *names; ++i)
        if (guest_file_listed(names[i].name) != names[i].is) {
            printf("%s\n", names[i].name);
            CHECK(false);
        }
    static const struct { const char *name; bool folder; } none[] = {{"a.bin", true}, {"._b.bin", false}, {"c.txt", false}},
        one[] = {{"x", true}, {"b.bin", false}, {"c.bin", false}};
    fresh();
    folders = closes = saves = 0;
    listing = (const void *)one;
    listed = 3;
    guest_note_card();
    CHECK(length == 1 && value[0] == GUEST_NOTE_FILES && entries == 2 && saves == 1);
    guest_note_card(); /* No news, no write. */
    CHECK_EQ(saves, 1);
    error = OS_FAILED; /* Nothing is known now. */
    guest_note_card();
    CHECK(length == 1);
    error = OS_NOT_FOUND;
    guest_note_card();
    CHECK(!length);
    error = OS_OK;
    note(GUEST_NOTE_FILES | GUEST_NOTE_WARNED);
    listing = (const void *)none;
    guest_note_card();
    CHECK(length == 1 && value[0] == GUEST_NOTE_WARNED);
    CHECK_EQ(folders, 5);
    CHECK_EQ(closes, 3);
}

/* Once the loader has handled a key, no second wait or stale input.
 * The system checks setup, a trial, and the report again before routing. */
static void from_loader(void)
{
    static const struct { uint32_t pick; s3_next_t want; } cases[] = {
        {PICK_HOME, START_SYSTEM}, {PICK_MENU, START_MENU}, {PICK_FILES, START_FILES},
        {PICK_SETTINGS, START_SETTINGS}, {PICK_GUEST, START_SYSTEM},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        for (unsigned mode = 0; mode < 6; ++mode) {
            fresh();
            s3_boot_pick = cases[i].pick;
            before = S3_KEY_ESC;
            if (mode == 1)
                back = GUEST_BACK_STOPPED, s3_guest_there = true;
            if (mode == 2)
                running.state = OTA_TRIAL;
            if (mode == 3)
                home_editing = true;
            if (mode == 4)
                d.keyboard = false;
            if (mode == 5)
                d.shell = false;
            if (d.keyboard)
                at(0, S3_KEY_ENTER, OS_PRESS);
            CHECK_EQ(s3_start_screen(&d), !mode ? cases[i].want : mode == 1 ? START_BACK : START_SYSTEM);
            CHECK(!asked.boot && !asked.clock && !asked.show && given == scripted);
            CHECK_EQ(s3_boot_pick, PICK_LATER);
        }
    }
    fresh();
    s3_boot_pick = 0xffffffff;
    CHECK_EQ(s3_start_screen(&d), START_SYSTEM);
    CHECK(asked.show && ms() >= 1500);
}

int main(void)
{
    decides();
    from_loader();
    nothing_to_choose();
    waits();
    forgotten();
    button();
    record();
    folder();
    TEST_END();
}
