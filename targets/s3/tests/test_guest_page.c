/* The choice of system from the keys to the flash: the real shell, home.c,
 * page.c and all that writes the guest, over files, apps and flash of the
 * test. A cut at every change of flash, every refusal and every Esc. */
#include "../update/ota.h"
#undef OTA_RUNNING
static ota_running_t running;
#define OTA_RUNNING (&running)
#define HOME_APPS
#define HOME_RECORDS
#define HOME_LOCK
#include "../home.c"
#include "../guest/page.c"
#include "../guest/choose.c"
#include "../guest/system.c"
#include "guest_model.h"
#include "home_stands.h"
#include <setjmp.h>
#include <stdio.h>

static desktop_t d = {.battery = 80, .no_launcher = true, .keyboard = true};
static uint32_t clock_ms;

bool s3_shot_busy(void) { return false; }
bool s3_apps_pages(uint8_t *used, uint8_t *other, uint8_t *index)
{
    *used = *other = 0;
    *index = 1;
    return true;
}
void storage_init(link_memory_t *m) { m->ram = 400; }
void storage_look(link_memory_t *m)
{
    m->target = 32;
    m->state = LINK_SD_OTHER;
}
void storage_cancel_count(link_memory_t *m) { (void)m; }
void storage_format(link_memory_t *m, uint32_t now)
{
    (void)now;
    CHECK_EQ(m->state, LINK_SD_OTHER);
    m->state = LINK_SD_FORMATTING;
}
bool storage_step(link_memory_t *m, uint32_t now)
{
    (void)now;
    CHECK_EQ(m->state, LINK_SD_FORMATTING);
    m->state = LINK_SD_DONE;
    return true;
}

/* ---- The settings ---- */

typedef struct {
    uint8_t home[FIELDS], note[sizeof(guest_note_t)];
    size_t noted;
} saved_t;
static saved_t ram, stored;
static bool store_full;

size_t s3_app_load(const char *id, const char *key, void *out, size_t n)
{
    (void)id;
    if (!strcmp(key, S3_HOME_KEY) && n == FIELDS)
        return memcpy(out, ram.home, n), n;
    if (strcmp(key, S3_GUEST_KEY))
        return 0;
    if (out)
        memcpy(out, ram.note, ram.noted < n ? ram.noted : n);
    return ram.noted;
}
bool s3_app_save(const char *id, const char *key, const void *data, size_t n)
{
    (void)id;
    if (store_full)
        return false;
    if (!strcmp(key, S3_HOME_KEY) && data)
        memcpy(ram.home, data, FIELDS);
    if (!strcmp(key, S3_GUEST_KEY)) {
        CHECK(n <= sizeof ram.note);
        ram.noted = data ? n : 0;
        memset(ram.note, 0, sizeof ram.note);
        if (data)
            memcpy(ram.note, data, n);
    }
    return true;
}
bool s3_store_flush(void)
{
    if (!memcmp(&ram, &stored, sizeof ram))
        return true;
    if (!power)
        return false;
    if (done(2) == 2)
        stored = ram;
    return power;
}

/* ---- The card ---- */

static struct {
    bool in, folder, breaks;
    unsigned reads_left; /* Until it fails, 0 for never. */
    struct {
        char name[80];
        const uint8_t *data;
        uint32_t size;
        bool folder;
    } file[40];
    unsigned files, open, reads;
} disk = {.in = true, .folder = true};
static os_error_t error;
struct os_file { unsigned i; uint32_t at; };
struct os_folder { unsigned i; };
static os_file_t handle;
static os_folder_t folder;

os_error_t os_error(void) { return error; }
static int found_file(const char *path)
{
    size_t n = strlen(GUEST_FOLDER);
    CHECK(!strncmp(path, GUEST_FOLDER, n) && path[n] == '/');
    error = OS_NO_CARD;
    if (!disk.in)
        return -1;
    error = OS_OK;
    for (unsigned i = 0; i < disk.files; ++i)
        if (!strcmp(disk.file[i].name, path + n + 1))
            return (int)i;
    error = OS_NOT_FOUND;
    return -1;
}
bool os_look(const char *path, os_entry_t *e)
{
    int i = found_file(path);
    if (i < 0)
        return false;
    *e = (os_entry_t){.size = disk.file[i].size};
    return true;
}
os_file_t *os_open(const char *path, os_mode_t mode)
{
    CHECK(mode == OS_READ && !disk.open);
    int i = found_file(path);
    if (i < 0)
        return NULL;
    handle = (os_file_t){(unsigned)i, 0};
    ++disk.open;
    return &handle;
}
size_t os_read(os_file_t *file_, void *to, size_t n)
{
    CHECK(file_ == &handle && disk.open == 1);
    ++disk.reads;
    if (!disk.in || (disk.reads_left && !--disk.reads_left)) {
        error = disk.in ? OS_FAILED : OS_NO_CARD;
        return 0;
    }
    uint32_t left = disk.file[handle.i].size - handle.at;
    n = n < left ? n : left;
    memcpy(to, disk.file[handle.i].data + handle.at, n);
    handle.at += (uint32_t)n;
    return n;
}
bool os_close(os_file_t *file_) { CHECK(file_ == &handle); --disk.open; return true; }
os_folder_t *os_folder_open(const char *path)
{
    CHECK(!strcmp(path, GUEST_FOLDER));
    error = !disk.in ? OS_NO_CARD : disk.breaks ? OS_FAILED : OS_NOT_FOUND;
    folder.i = 0;
    return disk.in && disk.folder && !disk.breaks ? &folder : NULL;
}
bool os_folder_next(os_folder_t *f_, os_entry_t *e)
{
    if (f_->i == disk.files)
        return false;
    memset(e, 0, sizeof *e);
    strcpy(e->name, disk.file[f_->i].name);
    e->size = disk.file[f_->i].size;
    e->folder = disk.file[f_->i].folder;
    ++f_->i;
    return true;
}
void os_folder_close(os_folder_t *f_) { (void)f_; }
void s3_files_release(void) { CHECK(!disk.open); }

static void put(const char *name)
{
    strcpy(disk.file[disk.files].name, name);
    disk.file[disk.files].data = file;
    disk.file[disk.files++].size = size;
}

/* ---- The apps: `apps` of one page each at the start of the library ---- */

static unsigned apps, foreign, taken, yields_asked;
static uint32_t generation = 1;
static const os_package_t package = {.size = 1000};
static bool yield_fails;

uint8_t *s3_app_staging(unsigned n) { CHECK(n <= sizeof frame.white); return frame.white; }
uint8_t *s3_app_buffer(unsigned n) { CHECK(!links.guest); return s3_app_staging(n); }
const char *s3_app_id(void) { return d.view == APPS ? "app" : ""; }
void s3_home_app(int i, const char *l, shell_app_t *out)
{
    (void)i, (void)l;
    *out = (shell_app_t){.id = "app", .name = "App", .english = "App"};
}
int s3_apps_count(void) { return (int)apps; }
int s3_apps_find(const char *id) { (void)id; return -1; }
uint32_t s3_apps_generation(void) { return generation; }
bool s3_apps_look(uint8_t *work, bool offer)
{
    (void)offer;
    memset(work, 0xa5, S3_APPS_WORK);
    return disk.in;
}
const os_package_t *s3_apps_next(unsigned *page)
{
    return *page < apps ? ++*page, &package : NULL;
}
void s3_apps_taken(unsigned pages_) { taken = pages_; ++generation; }
int s3_apps_yield(unsigned pages_, bool lose, uint8_t *work)
{
    memset(work, 0x5a, S3_APPS_WORK);
    ++yields_asked;
    if (yield_fails)
        return -1;
    if (foreign && !lose)
        return (int)foreign;
    done(1);
    if (pages_ && power)
        apps = apps > pages_ ? apps - pages_ : 0, foreign = 0, ++generation;
    return power ? 0 : -1;
}
void s3_select(desktop_t *desktop, unsigned selection) { (void)desktop, (void)selection; }

/* ---- What else has the card, the cable or flash ---- */

static struct { bool portal, portal_waits, drive, hid, transfer, voice, lent, update; } other;
static const s3_portal_view_t portal_view;
static const link_drive_t drive;
static const live_play_t silent;
static s3_transfer_view_t transfer_view;
static voice_t voice_view;
static unsigned stops;
const live_play_t *const s3_play = &silent;
const link_drive_t *s3_drive(void) { return &drive; }
bool s3_drive_pending(void) { return other.drive; }
void s3_drive_give(void) {}
void s3_drive_take(void) {}
void s3_drive_close(void) {}
const s3_portal_view_t *s3_portal(void) { return &portal_view; }
void s3_portal_open(void) {}
void s3_portal_open_wifi(bool free) { (void)free; }
bool s3_files_packages(void) { return false; }
bool s3_portal_on(void) { return other.portal; }
bool s3_portal_pending(void) { return other.portal_waits; }
bool s3_portal_writes(void) { return false; }
bool s3_hid_pending(void) { return other.hid; }
void s3_transfer_open(uint32_t now) { (void)now; }
const s3_transfer_view_t *s3_transfer(void)
{
    transfer_view.state = other.transfer ? LINK_CLOSED + 1 : LINK_CLOSED;
    return &transfer_view;
}
const voice_t *s3_voice(void)
{
    voice_view.state = other.voice ? VOICE_CLOSED + 1 : VOICE_CLOSED;
    return &voice_view;
}
bool blocks_reserved(void) { return other.lent; }
bool svc_update_holds(void) { return other.update; }
bool s3_play_scanning(void) { return false; }
void s3_play_stop(void) { ++stops; }
void s3_play_pause(bool pause) { (void)pause; }
void s3_play_move(int by) { (void)by; }
int64_t s3_wall_utc(void) { return INT64_MIN; }
void s3_wall_set_utc(int64_t seconds) { (void)seconds; }
bool s3_wall_automatic(void) { return true; }
bool s3_wall_set_automatic(bool on) { (void)on; return true; }

/* ---- Flash and the restart ---- */

bool s3_guest_there;
const ota_io_t s3_guest_io = {flash_read, flash_program, flash_erase};
const ota_io_t s3_slot_io = {flash_read, flash_program, flash_erase};
static jmp_buf restarted;
static unsigned light = 100;
static guest_back_t back;
static bool asked, locked, tone;
bool s3_speaker_pending(void) { return tone; }
bool s3_locked(void) { return locked; }
guest_back_t s3_guest_back(void) { return back; }
void s3_guest_seen(void) { back = 0; }
void s3_guest_ask(void) { asked = true; }
void s3_panel_light(uint8_t percent) { light = percent; }
void s3_restart(void) { longjmp(restarted, 1); }

/* ---- Help ---- */

static const link_guest_t *view(void)
{
    static const link_guest_t none = {.state = 0xee};
    return links.guest ? links.guest : &none;
}

static bool dark; /* Pictures take most of the time where the same is done over and over. */
static void draw(void)
{
    if (dark)
        return;
    s3_home_render(&d);
    CHECK(!links.guest || !shell.lent); /* Never both in one place. */
}

static void key(int code)
{
    d.now += 100000;
    s3_home_key(&d, (os_key_t){.code = (uint16_t)code, .kind = OS_PRESS});
    draw();
}

/* The runtime's turns, until nothing is left to do or `state` comes. */
static void run(int state)
{
    unsigned turns = 0;
    while (s3_home_storage_busy() && view()->state != state) {
        unsigned before = change, reads = disk.reads;
        clock_ms += 50;
        d.now += 50000;
        int phase = guest->phase;
        if (s3_home_storage_step(&d, clock_ms))
            draw();
        if (phase == GUEST_FEEDS || phase == GUEST_BLANKS || phase == GUEST_READS)
            CHECK(change - before <= 17 && disk.reads - reads <= 4); /* A sector and its pages. */
        CHECK(!s3_home_storage_busy() || !s3_home_give());
        CHECK(++turns < 20000);
        if (turns == 20000)
            return;
    }
}

/* The system starts, with what flash and the record hold. */
static s3_next_t boot_with_key(uint16_t code)
{
    s3_home_guest_close();
    disk.open = 0;
    power = true;
    cut_at = 0;
    slot_a = false;
    ram = stored;
    d.view = HOME;
    d.card = CARD_CLOSED;
    light = 100;
    clock_ms = 0;
    d.now = 0;
    s3_guest_start();
    s3_home_start(&d, false);
    guest_note_t note;
    guest_note_load(&note);
    s3_next_t next = s3_start_next(&(s3_start_t){
        .guest = s3_guest_here(), .files = note.flags & GUEST_NOTE_FILES, .keyboard = true, .key = code,
        .trial = running.state == OTA_TRIAL, .back = back,
    });
    if (next >= START_CHOICE)
        s3_home_choose(&d, next == START_BACK);
    draw();
    return next;
}

static s3_next_t boot(void)
{
    return boot_with_key(OS_KEY_ENTER);
}

static void fresh(void)
{
    sumios();
    running = (ota_running_t){.slot = OTA_A, .state = OTA_STABLE};
    memset(&ram, 0, sizeof ram);
    memcpy(ram.home, (uint8_t[FIELDS]){[ENABLED] = 1, [DONE] = 1, [CLOCK_24] = 1}, FIELDS);
    memcpy(ram.note, &(guest_note_t){.flags = GUEST_NOTE_FILES}, 1);
    ram.noted = 1;
    stored = ram;
    memset(&disk, 0, sizeof disk);
    disk.in = disk.folder = true;
    memset(&other, 0, sizeof other);
    apps = 40, foreign = 0, yield_fails = store_full = false, back = 0, asked = locked = tone = false, stops = 0;
}

/* An application with small partitions, or one that wants all there is. */
static void make(bool large)
{
    const row_t r[] = {{1, 2, 0x9000, 0x3000, "nvs", 0}, {0, 0, 0x10000, 0x20000, "app", 0},
                       {1, 0x83, 0x30000, large ? 0x400000 : 0x4000, "littlefs", 0}};
    merged(r, COUNT(r), 0x10000, 0x31000);
}

static uint32_t installed_size(void)
{
    guest_record_t r;
    return guest_look(&s3_guest_io, &r) == GUEST_HERE ? r.size : 0;
}

/* From the list with one file, selected SumiOS, to the end of the copy. */
static void copy(bool warned)
{
    CHECK_EQ(view()->state, LINK_GUEST_LIST);
    key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    CHECK_EQ(view()->state, LINK_GUEST_READING);
    run(-1);
    CHECK_EQ(view()->state, LINK_GUEST_FOUND);
    key(OS_KEY_ENTER);
    if (!warned) {
        CHECK_EQ(change, 0); /* Asked first, and Cancel is selected. */
        CHECK_EQ(view()->state, LINK_GUEST_FOUND);
        key(OS_KEY_RIGHT);
        key(OS_KEY_ENTER);
    }
    CHECK_EQ(view()->state, LINK_GUEST_COPYING);
    run(-1);
}

/* ---- The tests ---- */

static void whole_flow(void)
{
    fresh();
    make(true);
    put("Other.bin");
    CHECK_EQ(boot(), START_CHOICE);
    CHECK(view()->count == 1 && view()->card && !view()->here && !view()->warned);
    copy(false);
    CHECK_EQ(view()->state, LINK_GUEST_READY);
    CHECK(view()->here && view()->warned && s3_guest_here() && links.guest_here);
    CHECK(!strcmp(view()->name, "Other"));
    CHECK(taken > 0 && apps < 40 && stops);
    CHECK_EQ(view()->give, 40 - apps);
    untouched();
    CHECK(!memcmp(flash + GUEST_AT, file + 0x10000, installed_size()));
    /* The note has no more news of the copy. */
    guest_note_t note;
    guest_note_load(&note);
    CHECK_EQ(note.flags, GUEST_NOTE_FILES | GUEST_NOTE_WARNED);
    CHECK(!note.name[0]);

    if (!setjmp(restarted)) {
        key(OS_KEY_ENTER);
        CHECK_EQ(view()->state, LINK_GUEST_LEAVING);
        key(OS_KEY_ESC);
        run(-1);
        CHECK_EQ(view()->state, LINK_GUEST_READY);
        CHECK(!asked && !s3_home_storage_busy());
        key(OS_KEY_ENTER);
        run(-1);
        CHECK(false);
    }
    CHECK(asked && !light && !disk.open);

    /* It ended by itself three times: said once. */
    back = GUEST_BACK_STOPPED;
    CHECK_EQ(boot(), START_BACK);
    CHECK_EQ(view()->state, LINK_GUEST_BACK);
    CHECK_EQ(view()->why, LINK_GUEST_STOPPED);
    key(OS_KEY_ENTER); /* Keep is selected. */
    CHECK(!links.guest && s3_guest_here());
    CHECK_EQ(shell.screen, SHELL_HOME);
    CHECK_EQ(boot(), START_CHOICE);

    /* Another in its place: No comes first. */
    make(false);
    put("Zulu.bin");
    disk.file[0].size = size;
    s3_home_choose(&d, false);
    unsigned before = change;
    key(OS_KEY_DOWN), key(OS_KEY_DOWN), key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    run(-1);
    CHECK_EQ(view()->state, LINK_GUEST_FOUND);
    key(OS_KEY_ENTER);
    CHECK(shell.dialog_open);
    key(OS_KEY_ENTER);
    CHECK_EQ(view()->state, LINK_GUEST_LIST);
    CHECK_EQ(change, before);
    key(OS_KEY_ENTER);
    run(-1);
    key(OS_KEY_ENTER);
    key(OS_KEY_RIGHT), key(OS_KEY_ENTER);
    run(-1);
    CHECK_EQ(view()->state, LINK_GUEST_READY);
    CHECK(!strcmp(view()->name, "Zulu"));
    key(OS_KEY_ESC);
    CHECK_EQ(view()->state, LINK_GUEST_LIST);

    /* Taken away: Keep comes first. */
    key(OS_KEY_UP), key(OS_KEY_UP), key(OS_KEY_UP), key(OS_KEY_DOWN);
    key(OS_KEY_BACKSPACE);
    CHECK(shell.dialog_open);
    key(OS_KEY_ENTER);
    CHECK(!s3_home_storage_busy() && s3_guest_here());
    key(OS_KEY_BACKSPACE);
    key(OS_KEY_RIGHT), key(OS_KEY_ENTER);
    CHECK_EQ(view()->state, LINK_GUEST_REMOVING);
    run(-1);
    CHECK_EQ(view()->state, LINK_GUEST_LIST);
    CHECK(!view()->here && !s3_guest_here() && !links.guest_here && !taken);
    CHECK(!memcmp(flash + 0x8000, first + 0x8000, GUEST_TABLE_BYTES));
    untouched();
}

/* What page.c says why it fails, and that nothing has changed. */
static void refused(link_guest_why_t why)
{
    CHECK_EQ(view()->state, LINK_GUEST_FAILED);
    CHECK_EQ(view()->why, why);
    CHECK(!s3_home_storage_busy() && !disk.open);
    key(OS_KEY_ENTER);
    CHECK_EQ(view()->state, LINK_GUEST_LIST);
}

static void read_first(void)
{
    key(OS_KEY_UP);
    key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    run(-1);
}

static void refusals(void)
{
    fresh();
    make(false);
    put("Other.bin");
    boot();
    static const struct { uint32_t at; uint8_t with; link_guest_why_t why; } wrong[] = {
        {0, 0x12, LINK_GUEST_NOT_FIRMWARE},
        {0x1000c, 0, LINK_GUEST_OTHER_CHIP},
        {0x10100, 0xff, LINK_GUEST_DAMAGED},
    };
    for (unsigned i = 0; i < COUNT(wrong); ++i) {
        uint8_t was = file[wrong[i].at];
        file[wrong[i].at] = wrong[i].with == was ? (uint8_t)~was : wrong[i].with;
        read_first();
        refused(wrong[i].why);
        file[wrong[i].at] = was;
    }
    /* The card. */
    disk.reads_left = 3;
    read_first();
    refused(LINK_GUEST_CARD_ERROR);
    key(OS_KEY_UP), key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    disk.in = false;
    run(-1);
    CHECK_EQ(view()->why, LINK_GUEST_NO_CARD);
    key(OS_KEY_ENTER);
    CHECK(!view()->card && !view()->count);
    disk.in = true;
    s3_home_choose(&d, false);
    CHECK(view()->card && view()->count == 1);
    disk.breaks = true;
    s3_home_choose(&d, false);
    CHECK(!view()->count);
    CHECK(ram.note[0] & GUEST_NOTE_FILES); /* An error is no news. */
    disk.breaks = false;
    disk.folder = false;
    s3_home_choose(&d, false);
    CHECK(view()->card && !view()->count && !(ram.note[0] & GUEST_NOTE_FILES));
    disk.folder = true;
    s3_home_choose(&d, false);

    /* Something else came in between, or the system is on trial. */
    bool *const busy[] = {&other.portal, &other.portal_waits, &other.drive, &other.hid, &other.transfer, &other.voice,
                          &other.lent, &other.update, &locked};
    for (unsigned i = 0; i <= COUNT(busy); ++i) {
        bool trial = i == COUNT(busy);
        read_first();
        CHECK_EQ(view()->state, LINK_GUEST_FOUND);
        key(OS_KEY_ENTER), key(OS_KEY_RIGHT);
        if (trial)
            running.state = OTA_TRIAL;
        else
            *busy[i] = true;
        key(OS_KEY_ENTER);
        CHECK_EQ(view()->state, LINK_GUEST_FAILED);
        CHECK_EQ(view()->why, trial ? LINK_GUEST_SETTLING : LINK_GUEST_BUSY);
        locked = false; /* pin() has the rest. */
        if (!trial && busy[i] != &locked) { /* The page does not open either. */
            s3_home_choose(&d, false);
            CHECK(!links.guest && shell.dialog_open);
            *busy[i] = false;
            key(OS_KEY_ENTER);
            CHECK(!shell.dialog_open);
        }
        running.state = OTA_STABLE;
        s3_home_choose(&d, false);
    }
    /* An update over the network holds the other slot: nothing at all begins. */
    static const link_guest_state_t from[] = {LINK_GUEST_LIST, LINK_GUEST_FOUND, LINK_GUEST_FOUND, LINK_GUEST_READY,
                                              LINK_GUEST_LIST};
    for (unsigned i = 0; i < COUNT(from); ++i) {
        guest->view.state = from[i];
        guest->view.aside = i == 2;
        guest->view.here = i > 2;
        other.update = true;
        switch (i) {
        case 0: guest_page_read(guest, 0); break;
        case 1: guest_page_write(guest, false); break;
        case 2: guest_page_move(guest); break;
        case 3: guest_page_start(guest); break;
        default: guest_page_remove(guest);
        }
        CHECK(view()->state == LINK_GUEST_FAILED && view()->why == LINK_GUEST_BUSY);
        CHECK(!s3_home_storage_busy() && !disk.open);
        other.update = false;
        s3_home_choose(&d, false);
        CHECK_EQ(view()->state, LINK_GUEST_LIST);
    }
    d.card = CARD_BUSY;
    s3_home_choose(&d, false);
    CHECK(!links.guest && shell.dialog_open);
    d.card = CARD_CLOSED;
    key(OS_KEY_ENTER);
    CHECK_EQ(change, 0);
    untouched();

    /* Apps that are nowhere else: a question, with Cancel first. */
    make(true);
    disk.file[0].size = size;
    s3_home_choose(&d, false);
    foreign = 2;
    for (unsigned yes = 0; yes < 2; ++yes) {
        read_first();
        key(OS_KEY_ENTER);
        if (!yes)
            key(OS_KEY_RIGHT), key(OS_KEY_ENTER);
        run(-1);
        CHECK_EQ(view()->state, LINK_GUEST_LOSE);
        CHECK_EQ(view()->lose, 2);
        CHECK(shell.dialog_open && !s3_guest_here());
        CHECK_EQ(apps, 40);
        if (yes)
            key(OS_KEY_RIGHT);
        key(OS_KEY_ENTER);
        CHECK_EQ(view()->state, yes ? LINK_GUEST_COPYING : LINK_GUEST_LIST);
        CHECK_EQ(guest->phase != GUEST_IDLE, yes);
        guest_note_t note;
        guest_note_load(&note);
        CHECK(!(note.flags & GUEST_NOTE_COPY));
    }
    run(-1);
    CHECK_EQ(view()->state, LINK_GUEST_READY);

    /* Flash or the settings do not hold. */
    fresh();
    put("Other.bin");
    boot();
    unsigned before_yield = yields_asked;
    yield_fails = true;
    copy(false);
    CHECK_EQ(yields_asked, before_yield + 1);
    refused(LINK_GUEST_FLASH);
    yield_fails = false;
    store_full = true;
    s3_home_choose(&d, false);
    read_first();
    key(OS_KEY_ENTER);
    if (!view()->warned)
        key(OS_KEY_RIGHT), key(OS_KEY_ENTER);
    run(-1);
    CHECK_EQ(view()->why, LINK_GUEST_FLASH);
    CHECK(!s3_guest_here());
}

/* Esc at every turn of the reading and of the copy. */
static void stopped(void)
{
    fresh();
    make(false);
    put("Other.bin");
    boot();
    key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    s3_home_storage_step(&d, clock_ms += 100);
    key(OS_KEY_ESC);
    CHECK_EQ(view()->state, LINK_GUEST_LIST);
    CHECK(!disk.open && !change);
    unsigned most = 1, cuts = 0;
    for (unsigned turn = 0; turn < most; ++turn) {
        fresh();
        put("Other.bin");
        boot();
        key(OS_KEY_DOWN), key(OS_KEY_ENTER);
        run(-1);
        key(OS_KEY_ENTER), key(OS_KEY_RIGHT), key(OS_KEY_ENTER);
        for (unsigned i = 0; i < turn && s3_home_storage_busy(); ++i)
            s3_home_storage_step(&d, clock_ms += 100);
        if (!s3_home_storage_busy())
            break;
        ++most;
        key(turn % 2 ? OS_KEY_ESC : GO_HOME);
        CHECK_EQ(view()->state, LINK_GUEST_CUT);
        CHECK(!s3_home_storage_busy() && !disk.open && !s3_guest_here() && !taken);
        untouched();
        CHECK_EQ(installed_size(), 0);
        /* Said once. */
        if (turn % 3) {
            key(OS_KEY_ESC);
            CHECK_EQ(view()->state, LINK_GUEST_LIST);
        } else { /* And Enter goes on with the same file. */
            key(OS_KEY_ENTER);
            run(-1);
            CHECK_EQ(view()->state, LINK_GUEST_FOUND);
            CHECK(!strcmp(view()->file, "Other.bin"));
        }
        CHECK(!(ram.note[0] & (GUEST_NOTE_COPY | GUEST_NOTE_MOVE)));
        ++cuts;
    }
    CHECK(cuts > 20);
}

/* The power goes at every change of flash, before, within and after it. */
static void power_cuts(bool over)
{
    make(false);
    unsigned most = 0, said = 0, whole = 0, old = 0;
    for (unsigned at = 0; at <= most; ++at)
        for (partial = 0; partial < (at ? 3u : 1u); ++partial) {
            fresh();
            put("Other.bin");
            boot();
            if (over) {
                copy(false);
                CHECK_EQ(view()->state, LINK_GUEST_READY);
                strcpy(disk.file[0].name, "New.bin");
                boot();
                key(OS_KEY_DOWN);
                key(OS_KEY_DOWN), key(OS_KEY_ENTER);
                run(-1);
                key(OS_KEY_ENTER);
            } else {
                key(OS_KEY_DOWN), key(OS_KEY_ENTER);
                run(-1);
                key(OS_KEY_ENTER);
            }
            change = 0;
            cut_at = at;
            key(OS_KEY_RIGHT), key(OS_KEY_ENTER);
            run(-1);
            if (!at) {
                CHECK_EQ(view()->state, LINK_GUEST_READY);
                most = change;
                CHECK(most > 40);
                continue;
            }
            CHECK(!power);
            if (partial != 2 || at < most)
                CHECK(view()->state == LINK_GUEST_FAILED || view()->state == LINK_GUEST_READY);
            CHECK_EQ(boot(), START_CHOICE);
            untouched();
            guest_record_t r;
            if (view()->here) {
                CHECK(installed_size());
                guest_look(&s3_guest_io, &r);
                if (!strcmp(r.name, "New") || !over)
                    ++whole;
                else
                    ++old;
                CHECK(!memcmp(flash + GUEST_AT, file + 0x10000, r.size));
                CHECK_EQ(view()->state, LINK_GUEST_LIST);
                CHECK_EQ(taken, guest_pages(&r));
                continue;
            }
            CHECK(!s3_guest_here() && !installed_size());
            CHECK(!memcmp(flash + 0x8000, first + 0x8000, GUEST_TABLE_BYTES));
            if (view()->state != LINK_GUEST_CUT) { /* Only while nothing was begun. */
                CHECK_EQ(view()->state, LINK_GUEST_LIST);
                CHECK_EQ(at, 1);
                continue;
            }
            ++said;
            key(OS_KEY_ENTER);
            run(-1);
            CHECK_EQ(view()->state, LINK_GUEST_FOUND);
            key(OS_KEY_ENTER);
            if (!view()->warned)
                CHECK(false); /* It was read before the copy. */
            run(-1);
            CHECK_EQ(view()->state, LINK_GUEST_READY);
        }
    CHECK(said > 3 * (most - 6));
    CHECK(whole);
    CHECK_EQ(old != 0, over);
}

/* From slot B: the system moves, restarts, and goes on by itself. */
static void aside(void)
{
    fresh();
    make(false);
    put("Other.bin");
    ota_header_t h = {.size = IMAGE_LIMIT + 5 * 4096 + 256};
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    s3_sha256_add(&hash, flash + OTA_B, h.size);
    s3_sha256_end(&hash, h.digest);
    memcpy(flash + OTA_META_B, &h, sizeof h);
    memcpy(first, flash, sizeof first);
    for (unsigned at = 0;; at += at > 40 ? 23 : 1) {
        running = (ota_running_t){.slot = OTA_B, .state = OTA_STABLE};
        memcpy(flash, first, sizeof flash);
        ram = stored;
        ram.noted = 1;
        ram.note[0] = GUEST_NOTE_FILES;
        stored = ram;
        CHECK_EQ(boot(), START_CHOICE);
        CHECK(view()->aside);
        key(OS_KEY_DOWN), key(OS_KEY_ENTER);
        run(-1);
        key(OS_KEY_ENTER);
        key(OS_KEY_RIGHT), key(OS_KEY_ENTER);
        CHECK_EQ(view()->state, LINK_GUEST_FOUND); /* First: restart. */
        change = 0;
        cut_at = at;
        partial = at % 3;
        slot_a = true;
        if (setjmp(restarted))
            break;
        key(OS_KEY_ENTER);
        run(-1);
        CHECK(at && !power);
        CHECK(!memcmp(flash + OTA_B, first + OTA_B, 0x520000 - OTA_B)); /* The one that runs. */
    }
    if (cut_at) /* The last write, whole, and then no power: the note was not saved, or it was. */
        CHECK(power);
    /* The loader tries A. */
    CHECK(!memcmp(flash + OTA_A, flash + OTA_B, h.size));
    CHECK(ram.note[0] & GUEST_NOTE_MOVE);
    memcpy(first, flash, sizeof first);
    running = (ota_running_t){.slot = OTA_A, .state = OTA_TRIAL};
    CHECK_EQ(boot(), START_SYSTEM);
    CHECK(!links.guest);
    running.state = OTA_STABLE;
    s3_home_moved(&d);
    CHECK_EQ(view()->state, LINK_GUEST_READING);
    CHECK(!view()->aside && view()->warned);
    d.now += 20000000; /* No countdown runs under it. */
    draw();
    run(-1);
    CHECK_EQ(view()->state, LINK_GUEST_FOUND);
    key(OS_KEY_ENTER);
    run(-1);
    CHECK_EQ(view()->state, LINK_GUEST_READY);
    s3_home_moved(&d);
    CHECK_EQ(view()->state, LINK_GUEST_READY); /* Only once. */
}

/* A damaged name in the settings is no reason to resume a copy. */
static void bad_name(void)
{
    static const char *const names[] = {"x", "other.txt", "folder/x.bin", "folder\\x.bin"};
    for (unsigned i = 0; i < COUNT(names); ++i) {
        fresh();
        put("Other.bin");
        guest_note_t note = {.flags = GUEST_NOTE_FILES | (i % 2 ? GUEST_NOTE_MOVE : GUEST_NOTE_COPY)};
        strcpy(note.name, names[i]);
        CHECK(guest_note_save(&note) && s3_store_flush());
        CHECK_EQ(boot(), START_CHOICE);
        CHECK_EQ(view()->state, LINK_GUEST_LIST);
        CHECK(!view()->file[0] && !disk.open && view()->count == 1);
        CHECK_EQ(ram.note[0], GUEST_NOTE_FILES);
    }
}

/* The list: the order, what is left out, scrolling, and the seconds. */
static void the_list(void)
{
    fresh();
    make(false);
    put("beta.bin"), put("Alpha.BIN"), put("._Alpha.bin"), put("notes.txt"), put("gamma.bin"), put(".bin");
    put("folder.bin");
    disk.file[disk.files - 1].folder = true;
    put("a name that is much too long to be kept in the record of a guest.bin");
    boot();
    CHECK_EQ(view()->count, 3);
    CHECK(!strcmp(view()->files[0].name, "Alpha.BIN") && !strcmp(view()->files[1].name, "beta.bin") &&
          !strcmp(view()->files[2].name, "gamma.bin"));
    /* Ten seconds, and each key begins them again. */
    d.now += 9000000;
    draw();
    CHECK(links.guest);
    key(OS_KEY_DOWN);
    d.now += 9900000;
    draw();
    CHECK(links.guest);
    CHECK(d.next_draw <= d.now + 1000000);
    d.now += 200000;
    draw();
    CHECK(!links.guest);
    CHECK_EQ(shell.screen, SHELL_HOME);
    /* More than fit. */
    for (unsigned i = 0; i < 30; ++i) {
        char name[16];
        snprintf(name, sizeof name, "z%02u.bin", (i * 7) % 30);
        put(name);
    }
    boot();
    CHECK_EQ(view()->count, GUEST_LISTED);
    CHECK(!strcmp(view()->files[31].name, "z28.bin"));
    for (unsigned i = 0; i < 40; ++i)
        key(OS_KEY_DOWN);
    CHECK_EQ(shell.guest.row, 32);
    /* Esc and Enter on SumiOS go on. */
    key(OS_KEY_ESC);
    CHECK(!links.guest);
    CHECK_EQ(shell.screen, SHELL_HOME);
}

/* From Settings, and an update while a guest has its place. */
static void settings(void)
{
    fresh();
    make(false);
    put("Other.bin");
    ram.noted = 0;
    stored = ram;
    CHECK_EQ(boot(), START_SYSTEM);
    key(OS_KEY_ENTER);
    for (unsigned i = 0; i < 60 && (unsigned)shell.launcher.target != apps; ++i)
        key(OS_KEY_RIGHT);
    key(OS_KEY_ENTER);
    CHECK_EQ(shell.screen, SHELL_SETTINGS);
    for (unsigned i = 0; i < 20; ++i)
        key(OS_KEY_DOWN);
    key(OS_KEY_UP); /* Boot menu, above Memory. */
    key(OS_KEY_ENTER);
    d.now += 20000000; /* It waits as long as anyone likes. */
    draw();
    copy(false);
    CHECK_EQ(view()->state, LINK_GUEST_READY);
    key(OS_KEY_ESC), key(OS_KEY_ESC);
    CHECK(!links.guest);
    CHECK_EQ(shell.screen, SHELL_SETTINGS);
    CHECK(ram.note[0] & GUEST_NOTE_FILES);

    key(OS_KEY_UP), key(OS_KEY_UP), key(OS_KEY_UP);
    key(OS_KEY_ENTER);
    CHECK_EQ(view()->state, LINK_GUEST_IN_WAY);
    CHECK(!shell_update_shown(&shell));
    key(OS_KEY_ENTER); /* Keep. */
    CHECK(!links.guest && s3_guest_here());
    CHECK(!shell_update_shown(&shell));
    key(OS_KEY_ENTER), key(OS_KEY_RIGHT), key(OS_KEY_ENTER);
    CHECK_EQ(view()->state, LINK_GUEST_REMOVING);
    run(-1);
    CHECK(!links.guest && !s3_guest_here());
    CHECK(shell_update_shown(&shell));
}

/* What the window chose waits for the PIN, and nothing gets past it. */
static void pin(void)
{
    for (int why = 0; why < 2; ++why) {
        fresh();
        make(false);
        put("Other.bin");
        if (why) {
            boot();
            copy(false);
            s3_home_guest_close();
            back = GUEST_BACK_STOPPED;
        } else {
            /* The first file arrived since the last scan of the card. */
            ram.noted = 0;
            stored = ram;
        }
        locked = true;
        unsigned before = change;
        CHECK_EQ(boot_with_key(OS_KEY_ESC), why ? START_BACK : START_CHOICE);
        CHECK(!links.guest && !disk.open && change == before);
        d.now += 60000000; /* However long the PIN takes. */
        draw();
        CHECK(!links.guest);
        CHECK_EQ(back, why ? GUEST_BACK_STOPPED : 0);
        CHECK(!s3_guest_open() && !asked);

        /* A message over the home screen is read first. */
        shell_refuse_guest(&shell, &(ui_dialog_t){.title = "A", .body = "B", .choices = {"OK"}});
        locked = false;
        draw();
        CHECK(!links.guest && shell.dialog_open);
        key(OS_KEY_ENTER);
        CHECK_EQ(view()->state, why ? LINK_GUEST_BACK : LINK_GUEST_LIST);
        if (!why)
            CHECK_EQ(view()->count, 1);
        CHECK(!back);

        /* The ten seconds begin with the page. */
        d.now += 5000000;
        draw();
        CHECK(links.guest);
        key(OS_KEY_ESC);
        CHECK(!links.guest);
        draw();
        CHECK(!links.guest); /* Once. */
    }

    /* Whoever is elsewhere by then is not called back later. */
    fresh();
    make(false);
    put("Other.bin");
    locked = true;
    boot();
    locked = false;
    shell.screen = SHELL_LAUNCHER;
    draw();
    shell.screen = SHELL_HOME;
    draw();
    CHECK(!links.guest);

    /* Locked over an open page: nothing of it goes on. */
    fresh();
    make(false);
    put("Other.bin");
    boot();
    copy(false);
    locked = true;
    CHECK(!s3_guest_open());
    if (!setjmp(restarted)) {
        key(OS_KEY_ENTER);
        run(-1);
    } else {
        CHECK(false);
    }
    CHECK(!asked);
    locked = false;
}

/* A long step waits for the end of a tone, but not for ever. */
static void sound(void)
{
    for (int ends = 0; ends < 2; ++ends) {
        fresh();
        make(false);
        put("Other.bin");
        boot();
        tone = true;
        key(OS_KEY_DOWN);
        key(OS_KEY_ENTER);
        unsigned waited = 0, reads = disk.reads;
        while (disk.reads == reads && waited < 10000) {
            if (ends && waited == 1000)
                tone = false;
            clock_ms += 50, waited += 50;
            s3_home_storage_step(&d, clock_ms);
        }
        CHECK(ends ? waited >= 1000 && waited <= 1100 : waited >= 2950 && waited <= 3100);
        tone = false;
        run(-1);
        CHECK_EQ(view()->state, LINK_GUEST_FOUND);
    }
}

/* Search, a card in use, and giving the card to the formatter only when idle. */
static void memory_page(void)
{
    fresh();
    CHECK_EQ(boot_with_key(0), START_WINDOW);
    other.portal = true;
    const char *name = "memory";
    while (*name)
        key(*name++);
    key(OS_KEY_ENTER);
    CHECK(shell_memory_shown(&shell) && links.memory.state == LINK_SD_BUSY);
    key(OS_KEY_DOWN), key(OS_KEY_ENTER);
    key(OS_KEY_DOWN), key(OS_KEY_ENTER);
    CHECK(!shell.dialog_open && links.memory.state == LINK_SD_BUSY);
    other.portal = false;
    key(OS_KEY_ENTER);
    CHECK_EQ(links.memory.state, LINK_SD_OTHER);
    key(OS_KEY_DOWN), key(OS_KEY_ENTER);
    CHECK(shell.dialog_open);
    other.drive = true;
    key(OS_KEY_RIGHT), key(OS_KEY_ENTER), key(OS_KEY_ENTER);
    CHECK(!s3_home_storage_busy() && links.memory.state == LINK_SD_BUSY);
    other.drive = false;
    key(OS_KEY_ENTER);
    key(OS_KEY_DOWN), key(OS_KEY_ENTER);
    key(OS_KEY_RIGHT), key(OS_KEY_ENTER), key(OS_KEY_ENTER);
    CHECK(s3_home_formatting() && s3_home_storage_pending() && !s3_home_give());
    CHECK(s3_home_storage_step(&d, clock_ms));
    CHECK(!s3_home_storage_pending() && links.memory.state == LINK_SD_DONE);
    CHECK(!looked && !(ram.note[0] & GUEST_NOTE_FILES));
    key(OS_KEY_ESC), key(OS_KEY_ESC);
}

static void early_menu(void)
{
    fresh();
    make(false);
    put("Other.bin");
    CHECK_EQ(boot_with_key(0), START_WINDOW);
    locked = true;
    s3_home_route(&d, START_MENU);
    draw();
    CHECK(shell.screen == SHELL_HOME && !links.guest && !disk.open);
    locked = false;
    draw();
    CHECK(shell.boot == SHELL_BOOT_MENU && shell.screen == SHELL_SETTINGS && !links.guest);
    key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    CHECK(shell.boot == SHELL_BOOT_FILES && view()->state == LINK_GUEST_LIST && view()->count == 1);
    key(OS_KEY_ESC);
    CHECK(shell.boot == SHELL_BOOT_MENU && !links.guest && !disk.open);
    key(OS_KEY_DOWN);
    key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    CHECK(shell.boot == SHELL_BOOT_SETTINGS && shell.depth == 1 && !shell.edit);
    for (unsigned i = 0; i < 20; ++i)
        key(OS_KEY_DOWN);
    key(OS_KEY_ENTER); /* Memory, below Boot menu. */
    CHECK(shell.depth == 2 && shell_memory_shown(&shell));
    key(OS_KEY_ESC);
    CHECK(shell.boot == SHELL_BOOT_SETTINGS && shell.depth == 1);
    key(OS_KEY_ESC);
    CHECK(shell.boot == SHELL_BOOT_MENU && !links.guest);
    key(OS_KEY_ESC);
    CHECK(shell.screen == SHELL_HOME && !shell.boot);

    s3_home_route(&d, START_FILES);
    CHECK(shell.boot == SHELL_BOOT_FILES && view()->count == 1);
    copy(false);
    s3_home_guest_close();
    CHECK_EQ(boot_with_key(0), START_WINDOW);
    s3_home_route(&d, START_SETTINGS);
    CHECK(shell.boot == SHELL_BOOT_SETTINGS && shell.depth == 1);
    key(OS_KEY_ESC);
    key(OS_KEY_DOWN);
    key(OS_KEY_ENTER);
    CHECK(view()->state == LINK_GUEST_READY && !asked);
    key(OS_KEY_ESC);
    if (links.guest)
        key(OS_KEY_ESC);
    CHECK(!links.guest && !asked);

    s3_home_route(&d, START_MENU);
    d.now += 10000000;
    draw();
    CHECK(shell.screen == SHELL_HOME && !shell.boot && !links.guest);
}

int main(void)
{
    early_menu();
    memory_page();
    settings();
    pin();
    sound();
    whole_flow();
    refusals();
    bad_name();
    the_list();
    dark = true;
    stopped();
    power_cuts(false);
    power_cuts(true);
    dark = false;
    aside();
    TEST_END();
}
