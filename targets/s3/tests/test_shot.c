/* The screenshot over the real files of the card and a model of it. The
 * pictures are made up here: desktop.c has its own check in shot_preview.h. */
#include <string.h>

#include "../../../tests/test.h"
#include "../app.h"
#include "../banner.h"
#include "../card/blocks.h"
#include "../card/files.h"
#include "../card/volume.h"
#include "../display.h"
#include "../drive.h"
#include "../lock.h"
#include "../pcm.h"
#include "../preferences.h"
#include "../shot.h"
#include "../show.h"
#include "../voice.h"
#include "card_model.h"
#include "files_disk.h"
#include "common/picture.h"
#include "gfx/assets.h"
#include "gfx/text.h"
#include "shot/png.h"
#include "sumios/system.h"

enum { MOST = 4000 };
enum look { BLACK, SLOPE, NOISE };

static _Alignas(16) uint8_t strips[2 * S3_DISPLAY_STRIP];
static struct {
    enum look look;
    bool frame, secret, locked, recording, drive, clock, own_bus;
    unsigned composed, moves, seed, selection; /* The first `moves` pictures are each another one. */
    const char *app;
} world;
_Alignas(16) uint16_t pixels[GFX_W * PIXEL_ROWS];

void *s3_show_lend(size_t *size)
{
    *size = sizeof strips;
    return strips;
}
bool s3_shows_frame(void) { return world.frame; }
bool s3_private(const desktop_t *d) { return (void)d, world.secret || world.locked; }
bool s3_locked(void) { return world.locked; }
const char *s3_app_id(void) { return world.app; }
bool s3_pcm_input(void) { return *world.app; }
bool s3_voice_capture(void) { return world.recording; }
bool s3_drive_pending(void) { return world.drive; }
bool os_time(os_time_t *time)
{
    *time = (os_time_t){.year = 2026, .month = 2, .day = 9, .hour = 4, .minute = 5, .second = 33};
    return world.clock;
}

static uint16_t pixel(unsigned x, unsigned y)
{
    uint32_t n = (y * GFX_W + x + world.seed) * 2654435761u;
    n += world.selection * 977 + world.secret * 5;
    if (world.secret || world.selection)
        return (uint16_t)(n >> 9);
    return world.look == BLACK ? 0 : world.look == SLOPE ? (uint16_t)(x / 8 * 2049 + y / 9 * 32 + world.seed) :
           (uint16_t)((n ^ n >> 15) * 48271u >> 11);
}

void s3_bare_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *out)
{
    CHECK(d->elapsed == 7);
    world.selection = d->selection;
    if (!x && world.moves) {
        --world.moves;
        ++world.seed;
    }
    world.composed += !x;
    for (unsigned i = 0; i < columns; ++i)
        for (unsigned y = 0; y < GFX_ROWS; ++y)
            out[i * GFX_ROWS + y] = y < GFX_H ? pixel(x + i, y) : 0xdead;
}

static struct {
    size_t size;
    uint8_t bytes[128 * 1024];
} want;

static bool keep(void *context, const void *data, size_t size)
{
    (void)context;
    memcpy(want.bytes + want.size, data, size);
    want.size += size;
    return true;
}

/* tests/test_shot.py reads what the encoder makes with another decoder. */
static void expect(void)
{
    static shot_png_t png;
    uint16_t row[GFX_W];
    want.size = 0;
    CHECK(shot_png_begin(&png, GFX_W, GFX_H, keep, NULL));
    for (unsigned y = 0; y < GFX_H; ++y) {
        for (unsigned x = 0; x < GFX_W; ++x)
            row[x] = pixel(x, y);
        CHECK(shot_png_row(&png, row));
    }
    CHECK(shot_png_end(&png));
}

static bool stored(const char *path)
{
    static uint8_t got[sizeof want.bytes];
    os_file_t *f = os_open(path, OS_READ);
    size_t n = f ? os_read(f, got, sizeof got) : 0;
    bool same = f && n == want.size && !memcmp(got, want.bytes, n);
    if (f)
        os_close(f);
    return same;
}

static unsigned files(void)
{
    os_entry_t e;
    unsigned n = 0;
    os_folder_t *f = os_folder_open("/screenshots");
    while (f && os_folder_next(f, &e))
        ++n;
    os_folder_close(f);
    return n;
}

static desktop_t desktop(void)
{
    return (desktop_t){.elapsed = 7, .view = HOME, .now = 1000000};
}

static void fresh(bool wide)
{
    s3_files_release();
    files_fixture(wide);
    memset(&world, 0, sizeof world);
    world.app = "";
    world.clock = true;
    world.look = SLOPE;
}

/* Runs it to its end, with something else between the turns. */
static const char *take(desktop_t *d, void between(unsigned turn, desktop_t *d))
{
    memset(&d->banner, 0, sizeof d->banner);
    for (unsigned turn = 0; s3_shot_start(d) && turn < MOST; ) {
        for (; s3_shot_busy() && turn < MOST; ++turn) {
            if (between)
                between(turn, d);
            s3_shot_step(d);
        }
        CHECK(turn < MOST);
        break;
    }
    s3_shot_step(d); /* Nothing any more. */
    return d->banner.line;
}

static bool refused(const desktop_t *d, text_t why)
{
    return !strcmp(d->banner.title, s3_text(TEXT_CARD_SHOT_NONE)) && !strcmp(d->banner.line, s3_text(why)) &&
           d->banner.until > d->now && d->banner.icon;
}

static void pictures(void)
{
    static const enum look looks[] = {BLACK, SLOPE, NOISE};
    for (unsigned i = 0; i < 12; ++i) {
        desktop_t d = desktop();
        fresh(i & 1);
        world.look = looks[i / 2 % 3];
        world.frame = i >= 6;
        for (unsigned y = 0; y < PIXEL_ROWS; ++y)
            for (unsigned x = 0; x < GFX_W; ++x)
                pixels[y * GFX_W + x] = pixel(x, y);
        expect();
        CHECK(!strcmp(take(&d, NULL), "2026-02-09-040533.png"));
        CHECK(!strcmp(d.banner.title, s3_text(TEXT_CARD_SHOT_SAVED)) && !d.shoot);
        CHECK(stored("/screenshots/2026-02-09-040533.png"));
        CHECK_EQ(files(), 1);
        CHECK(world.frame ? !world.composed : world.composed >= 9 && world.composed <= 20);
    }
}

static void names(void)
{
    desktop_t d = desktop();
    char name[] = "/screenshots/2026-02-09-040533-00.png";
    fresh(true);
    world.look = BLACK;
    expect();
    take(&d, NULL);
    CHECK(!strcmp(take(&d, NULL), "2026-02-09-040533-2.png"));
    for (unsigned n = 3; n < 100; ++n) {
        const char *got = take(&d, NULL);
        snprintf(name, sizeof name, "/screenshots/2026-02-09-040533-%u.png", n);
        CHECK(!strcmp(got, name + 13));
    }
    CHECK(stored(name));
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_FAILED));
    CHECK_EQ(files(), 99);

    /* Numbers without a clock, in a folder of many. */
    world.clock = false;
    CHECK(!strcmp(take(&d, NULL), "screenshot-001.png"));
    CHECK(!strcmp(take(&d, NULL), "screenshot-002.png"));
    static const char *const others[] = {"SCREENSHOT-3.PNG", "Screenshot-0005.jpg", "screenshot-.png", "screenshot-99999.png",
                                         "screenshots-4.png", "screen"};
    for (unsigned i = 0; i < 6; ++i) {
        char path[64] = "/screenshots/";
        os_file_t *f = os_open(strcat(path, others[i]), OS_WRITE);
        CHECK(f && os_close(f));
    }
    CHECK(!strcmp(take(&d, NULL), "screenshot-004.png"));
    CHECK(!strcmp(take(&d, NULL), "screenshot-006.png"));
    CHECK(os_remove("/screenshots/screenshot-002.png"));
    CHECK(!strcmp(take(&d, NULL), "screenshot-002.png") && stored("/screenshots/screenshot-002.png"));
}

static void many(void)
{
    desktop_t d = desktop();
    fresh(true);
    world.look = BLACK;
    world.clock = false;
    CHECK(os_make_folder("/screenshots"));
    char path[] = "/screenshots/screenshot-000.png";
    for (unsigned n = 1; n < 1000; ++n) {
        snprintf(path, sizeof path, "/screenshots/screenshot-%03u.png", n % 1000);
        os_file_t *f = os_open(path, OS_WRITE);
        CHECK(f && os_close(f));
    }
    CHECK(!strcmp(take(&d, NULL), "screenshot-1000.png"));
    CHECK(!strcmp(take(&d, NULL), "screenshot-1001.png"));
}

/* An app that writes to two files all the while, has all of its four open, and an error of its own. */
static os_file_t *open_files[4];
static unsigned written, most_writes, most_reads, writes, reads;

static void busy_app(unsigned turn, desktop_t *d)
{
    (void)d;
    if (turn) {
        CHECK_EQ(os_error(), OS_NOT_FOUND);
        CHECK(!os_open("/DOCS/x", OS_WRITE) && os_error() == OS_FULL); /* No more of them than before. */
    }
    for (unsigned i = 0; i < 2; ++i)
        CHECK(os_write(open_files[i], i ? "second " : "first ", i ? 7 : 6));
    ++written;
    os_entry_t e;
    CHECK(!os_look("/nothing", &e) && os_error() == OS_NOT_FOUND);
}

static void app_files(void)
{
    desktop_t d = desktop();
    fresh(true);
    CHECK(os_make_folder("/screenshots"));
    open_files[0] = os_open("/one.txt", OS_WRITE);
    open_files[1] = os_open("/two.txt", OS_WRITE);
    open_files[2] = os_open("/three.txt", OS_WRITE);
    open_files[3] = os_open("/INFO.TXT", OS_READ);
    CHECK(open_files[0] && open_files[1] && open_files[2] && open_files[3]);
    written = 0;
    expect();
    CHECK(!strcmp(take(&d, busy_app), "2026-02-09-040533.png"));
    CHECK_EQ(os_error(), OS_NOT_FOUND);
    for (unsigned i = 0; i < 4; ++i)
        CHECK(os_close(open_files[i]));
    CHECK(stored("/screenshots/2026-02-09-040533.png"));
    static char text[7 * MOST];
    os_file_t *f = os_open("/two.txt", OS_READ);
    CHECK_EQ(os_read(f, text, sizeof text), 7 * written);
    for (unsigned i = 0; i < written; ++i)
        CHECK(!memcmp(text + 7 * i, "second ", 7));
    os_close(f);
}

/* The app closes, which gives its own files back, and what it left is dropped. */
static void closes(unsigned turn, desktop_t *d)
{
    (void)d;
    if (turn == 12)
        s3_files_release();
}

static void app_closes(void)
{
    desktop_t d = desktop();
    fresh(true);
    expect();
    open_files[0] = os_open("/one.txt", OS_WRITE);
    CHECK(os_write(open_files[0], "half", 4));
    CHECK(!strcmp(take(&d, closes), "2026-02-09-040533.png") && stored("/screenshots/2026-02-09-040533.png"));
    os_entry_t e;
    CHECK(os_look("/one.txt", &e) && !e.size); /* As it was before the first word. */
}

/* A turn asks little of the card, and the music reads its file in between. */
static void music(unsigned turn, desktop_t *d)
{
    (void)d;
    uint8_t heard[64];
    CHECK(s3_stream_read(turn % 8, heard, 64));
    for (unsigned i = 0; i < 64; ++i)
        CHECK_EQ(heard[i], "tune "[(turn % 8 + i) % 5]);
    if (turn > 4) { /* Without the first ones, which find the folder and the name. */
        most_writes = model.writes - writes > most_writes && s3_shot_busy() ? model.writes - writes : most_writes;
        most_reads = model.reads - reads > most_reads && s3_shot_busy() ? model.reads - reads : most_reads;
    }
    writes = model.writes;
    reads = model.reads;
}

static void with_music(void)
{
    desktop_t d = desktop();
    uint32_t size;
    fresh(true);
    os_file_t *f = os_open("/tune.mp3", OS_WRITE);
    for (unsigned i = 0; i < 200; ++i)
        CHECK(os_write(f, "tune ", 5));
    CHECK(os_close(f));
    s3_files_release();
    CHECK(s3_stream_open("/tune.mp3", &size) && size == 1000);
    world.look = NOISE;
    expect();
    most_writes = most_reads = 0;
    CHECK(!strcmp(take(&d, music), "2026-02-09-040533.png") && stored("/screenshots/2026-02-09-040533.png"));
    printf("a turn: at most %u writes and %u reads\n", most_writes, most_reads);
    CHECK(most_writes && most_writes <= 6 && most_reads <= 12);
    s3_stream_close();
}

static unsigned out_at;
static void pulled(unsigned turn, desktop_t *d)
{
    (void)d;
    if (turn == out_at)
        model.disconnected = true;
}

static void card_out(void)
{
    unsigned done = 0;
    for (out_at = 0; !done; ++out_at) {
        desktop_t d = desktop();
        fresh(out_at & 1);
        world.frame = true;
        memset(pixels, 0, sizeof pixels);
        const char *line = take(&d, pulled);
        CHECK(!s3_shot_busy());
        done = !strcmp(line, "2026-02-09-040533.png"); /* It came out after the last turn. */
        CHECK(done || refused(&d, TEXT_CARD_ACC_NO_CARD) || refused(&d, TEXT_CARD_SHOT_FAILED));
        model.disconnected = false;
        CHECK_EQ(files(), done);
        CHECK(done || !strcmp(take(&d, NULL), "2026-02-09-040533.png"));
    }
    CHECK(out_at > 5);
}

/* The power goes with every one of the writes in turn. */
static void power_cut(void)
{
    unsigned last = 0, whole = 0;
    for (unsigned n = 1; !last || n <= last; ++n) {
        desktop_t d = desktop();
        fresh(true);
        world.look = BLACK;
        expect();
        model.last_write = n;
        take(&d, NULL);
        if (!last) { /* How many there are. */
            fresh(true);
            world.look = BLACK;
            take(&d, NULL);
            last = model.writes;
            continue;
        }
        model.last_write = 0;
        s3_files_release();
        model.started = false;
        unsigned found = files();
        CHECK(found <= 1 && (!found || stored("/screenshots/2026-02-09-040533.png")));
        whole += found;
    }
    CHECK(last > 5 && whole >= 1 && whole < last);
}

static void full(void)
{
    static uint8_t some[512];
    desktop_t d = desktop();
    fresh(true);
    world.look = NOISE;
    CHECK(os_make_folder("/screenshots"));
    os_file_t *f = os_open("/large.bin", OS_WRITE);
    for (unsigned i = 0; i < 4096 - 60; ++i)
        CHECK(os_write(f, some, sizeof some));
    CHECK(os_close(f));
    uint32_t before, after, total;
    CHECK(os_space(&before, &total));
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_FULL));
    CHECK(os_space(&after, &total) && after == before);
    CHECK_EQ(files(), 0);
    world.look = BLACK; /* A small one still has room. */
    CHECK(!strcmp(take(&d, NULL), "2026-02-09-040533.png"));
}

static void refusals(void)
{
    desktop_t d = desktop();
    fresh(true);
    world.secret = true;
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_PRIVATE));
    world.secret = false;
    /* The key came just before the lock, which has nothing over it. */
    d.banner.until = 0;
    world.locked = true;
    CHECK(!s3_shot_start(&d) && !s3_shot_busy() && !d.banner.until);
    world.locked = false;
    world.recording = true;
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_RECORDING));
    world.recording = false;
    world.app = "recorder";
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_RECORDING));
    CHECK(!model.transfers);
    world.app = "tuner";
    CHECK(!strcmp(take(&d, NULL), "2026-02-09-040533.png"));
    world.drive = true;
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_LENT));
    world.drive = false;
    s3_files_release();
    CHECK(blocks_lend(true));
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_LENT));
    CHECK(blocks_lend(false) && blocks_reserve(true));
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_BUSY));
    blocks_reserve(false);
    fresh(true);
    model.disconnected = true;
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_ACC_NO_CARD));
    fresh(true);
    memset(files_disk.boot, 0, sizeof files_disk.boot);
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_FORMAT));
    fresh(true);
    os_file_t *f = os_open("/screenshots", OS_WRITE);
    CHECK(f && os_close(f));
    take(&d, NULL);
    CHECK(refused(&d, TEXT_CARD_SHOT_FAILED));
    for (unsigned n = 1; n < 12; ++n) {
        fresh(true);
        model.fail_write = n;
        take(&d, NULL);
        CHECK(!strcmp(d.banner.title, s3_text(TEXT_CARD_SHOT_NONE)));
        model.fail_write = 0;
        CHECK_EQ(files(), 0);
    }
}

/* What is on the screen changes by itself while it is taken. */
static void moving(void)
{
    for (unsigned n = 1; n < 40; ++n) {
        desktop_t d = desktop();
        fresh(true);
        world.moves = n;
        const char *line = take(&d, NULL);
        if (n <= 5) {
            expect();
            CHECK(!strcmp(line, "2026-02-09-040533.png") && stored("/screenshots/2026-02-09-040533.png"));
        } else if (n > 10) {
            CHECK(refused(&d, TEXT_CARD_SHOT_MOVING));
        }
        CHECK_EQ(files(), strcmp(line, "2026-02-09-040533.png") == 0);
    }
}

/* A code comes up while the picture is taken, for good or for one turn. */
static unsigned secret_at, secret_turns;
static void secret(unsigned turn, desktop_t *d)
{
    (void)d;
    world.secret = turn >= secret_at && turn - secret_at < secret_turns;
}

static void secrets(void)
{
    unsigned before = 0, within = 0, after = 0;
    for (unsigned n = 0; n < 2 * 120; ++n) {
        desktop_t d = desktop();
        fresh(true);
        secret_at = n / 2 + 1;
        secret_turns = n % 2 ? 1 : MOST;
        const char *line = take(&d, secret);
        unsigned composed = world.composed;
        world.secret = false;
        expect();
        bool saved = !strcmp(line, "2026-02-09-040533.png");
        CHECK_EQ(files(), saved);
        CHECK(saved ? stored("/screenshots/2026-02-09-040533.png") : refused(&d, TEXT_CARD_SHOT_PRIVATE));
        if (n % 2)
            continue;
        before += !saved && !composed;
        within += !saved && composed;
        after += saved;
    }
    CHECK(before > 2 && within >= 16 && after > 2);
}

/* What the desktop became does not mix into the picture. The next one, after
 * something moved, is of the desktop as it is then. */
static void other(unsigned turn, desktop_t *d)
{
    if (turn == 2)
        d->selection = 3;
}

static void desktops(void)
{
    for (unsigned moves = 0; moves < 3; moves += 2) {
        desktop_t d = desktop();
        fresh(true);
        world.moves = moves;
        CHECK(!strcmp(take(&d, other), "2026-02-09-040533.png"));
        world.selection = moves ? 3 : 0;
        expect();
        CHECK(stored("/screenshots/2026-02-09-040533.png"));
    }
}

static unsigned gone_at;
static void goes(unsigned turn, desktop_t *d)
{
    if (turn == gone_at)
        d->view = APPS;
}

static void gone(void)
{
    for (gone_at = 0; gone_at < 40; gone_at += 3) {
        desktop_t d = desktop();
        fresh(true);
        CHECK(!*take(&d, goes) && d.shoot && !d.banner.until);
        CHECK_EQ(files(), 0);
        d.shoot = false;
        CHECK(!strcmp(take(&d, NULL), "2026-02-09-040533.png"));
    }
}

/* One handle, and nobody else's. */
static void own_file(void)
{
    static _Alignas(8) uint8_t room[S3_FILES_OWN + 8];
    fresh(true);
    memset(room + S3_FILES_OWN, 0x5a, 8);
    s3_files_own(room);
    os_error_t before = s3_files_turn(true, OS_OK);
    os_file_t *f = s3_temp_open();
    CHECK(f && !s3_temp_open() && os_error() == OS_FULL && !os_folder_open("/") && os_error() == OS_FULL);
    CHECK(os_write(f, "mine", 4));
    s3_files_turn(false, before);
    CHECK(!os_write(f, "theirs", 6) && os_error() == OS_FAILED && !os_close(f));
    os_file_t *app = os_open("/INFO.TXT", OS_READ);
    before = s3_files_turn(true, OS_OK);
    CHECK(app && !os_close(app) && s3_temp_finish(f, "/own.txt") && !s3_temp_finish(f, "/twice.txt"));
    s3_files_release();
    s3_files_own(NULL);
    s3_files_turn(false, before);
    CHECK(os_close(app));
    for (unsigned i = 0; i < 8; ++i)
        CHECK_EQ(room[S3_FILES_OWN + i], 0x5a);
}

/* Every answer in the three languages, one under another, and none is cut. */
static void answers(void)
{
    static const text_t lines[] = {TEXT_CARD_SHOT_PRIVATE, TEXT_CARD_SHOT_RECORDING, TEXT_CARD_ACC_NO_CARD,
                                   TEXT_CARD_SHOT_FORMAT, TEXT_CARD_SHOT_LENT, TEXT_CARD_SHOT_BUSY,
                                   TEXT_CARD_SHOT_FULL, TEXT_CARD_SHOT_FAILED, TEXT_CARD_SHOT_MOVING};
    enum { SHEET = 56, SHEETS = 1 + sizeof lines / sizeof *lines };
    static uint16_t all[SHEETS * SHEET][GFX_W];
    static const char *const languages[] = {"en", "pl", "ru"};
    for (unsigned l = 0; l < 3; ++l) {
        for (unsigned i = 0; i < SHEETS; ++i) {
            desktop_t d = {0};
            const char *title = s3_text_in(languages[l], i ? TEXT_CARD_SHOT_NONE : TEXT_CARD_SHOT_SAVED);
            const char *line = i ? s3_text_in(languages[l], lines[i - 1]) : "2026-12-29-140533-12.png";
            CHECK(gfx_text_width(&gfx_font_inter_15_600, title, strlen(title), 0) <= 168);
            CHECK(gfx_text_width(&gfx_font_inter_12_500, line, strlen(line), 0) <= 168);
            CHECK(strlen(title) < S3_BANNER_TEXT && strlen(line) < S3_BANNER_TEXT);
            s3_banner(&d, gfx_icon_camera.data, title, line);
            for (unsigned x = 0; x < GFX_W; x += 16) {
                static _Alignas(16) uint16_t strip[16 * GFX_ROWS];
                memset(strip, 0, sizeof strip);
                s3_banner_strip(&d, x, 16, strip);
                for (unsigned c = 0; c < 16; ++c)
                    for (unsigned y = 0; y < SHEET; ++y)
                        all[i * SHEET + y][x + c] = strip[c * GFX_ROWS + y];
            }
        }
        char path[64];
        snprintf(path, sizeof path, "tests/screens/screenshot-answers-%s.png", languages[l]);
        CHECK(picture_same(path, *all, GFX_W, SHEETS * SHEET));
    }
}

int main(void)
{
    own_file();
    answers();
    pictures();
    names();
    many();
    app_files();
    app_closes();
    with_music();
    card_out();
    power_cut();
    full();
    refusals();
    moving();
    secrets();
    desktops();
    gone();
    TEST_END();
}
