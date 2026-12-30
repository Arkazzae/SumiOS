/* Recorder itself on the card's real code, as the card gets full. The
 * microphone hears a count, so a sample that is missing shows. */
#include "test.h"
#include "files_disk.h"
#include "../card/files.h"
#include "gfx/surface.h"
#include "../card/volume.h"
#include "sumios.h"
#include <string.h>

extern const os_app_t app_recorder;

/* ---- Stand-ins ---- */

static int voice;
static unsigned waiting, given, unread;

bool os_voice(int mode)
{
    voice = mode;
    if (mode != OS_MICROPHONE) {
        unread += waiting;
        waiting = 0;
    }
    return true;
}

size_t os_record(int16_t *samples, size_t count)
{
    if (voice != OS_MICROPHONE)
        return 0;
    if (count > waiting)
        count = waiting;
    for (size_t i = 0; i < count; ++i)
        samples[i] = (int16_t)given++;
    waiting -= (unsigned)count;
    return count;
}

bool os_replay(const int16_t *samples, size_t count) { return samples && count; }
const char *os_language(void) { return "en"; }
bool os_time(os_time_t *time)
{
    *time = (os_time_t){.year = 2026, .month = 12, .day = 29, .hour = 12};
    return true;
}

/* ---- Help ---- */

static _Alignas(16) uint8_t state[OS_MEMORY_MAX];
static int64_t now;

static int64_t draws(void)
{
    static uint16_t pixels[GFX_W * GFX_H];
    gfx_surface_t s;
    now += 16000;
    gfx_surface_init(&s, pixels, GFX_W, GFX_H, GFX_RGB565);
    return app_recorder.draw(state, &s, now);
}

static void press(unsigned code)
{
    CHECK(app_recorder.key(state, &(os_key_t){(uint16_t)code, 0, OS_PRESS}, now));
}

static uint32_t free_space(void)
{
    uint32_t kb = 0, total = 0;
    CHECK(os_space(&kb, &total));
    return kb;
}

/* Another file, as from the Portal, takes the card down to `kb`. */
static void fill_to(uint32_t kb)
{
    static const uint8_t bytes[512];
    static unsigned files;
    char name[16];
    snprintf(name, sizeof name, "/F%u.BIN", files++ % 100);
    os_file_t *f = os_open(name, OS_WRITE);
    CHECK(f);
    if (!kb)
        while (os_write(f, bytes, 512) && free_space()) {}
    else
        while (free_space() > kb && os_write(f, bytes, 512)) {}
    CHECK(os_close(f));
}

/* `others` small files make the folder longer, up to and over a cluster. */
static void begin(unsigned others, uint32_t kb)
{
    files_fixture(true);
    /* Most clusters are taken from the start, by nobody's file: 512 bytes each. */
    uint32_t left = 2 * kb + 40;
    for (uint32_t i = 8 + left; i < TEST_CLUSTERS; ++i)
        fat_put(files_disk.fat[1] + 4 * i, 0x0fffffff, 4);
    fat_put(files_disk.info + 488, left, 4);
    CHECK(os_make_folder("/recordings"));
    for (unsigned i = 0; i < others; ++i) {
        char name[32];
        snprintf(name, sizeof name, "/recordings/X%02u.TXT", i);
        CHECK(os_close(os_open(name, OS_WRITE)));
    }
    fill_to(kb);
    memset(state, 0, sizeof state);
    voice = 0;
    waiting = given = unread = 0;
    app_recorder.open(state, now);
}

static void record(void)
{
    press(OS_KEY_ENTER);
    CHECK(!voice);
    CHECK(draws() <= now && !voice);
    draws();
    CHECK_EQ(voice, OS_MICROPHONE);
}

static bool there(const char *path)
{
    os_entry_t e;
    return os_look(path, &e);
}

/* All that the app was given, once and in order, under a true header. */
static void whole(void)
{
    os_entry_t e;
    CHECK_EQ(unread, 0);
    CHECK(given && os_look("/recordings/S0001.wav", &e) && e.size == 44 + 2 * given);
    CHECK(!there("/recordings/S0001.tmp") && os_error() == OS_NOT_FOUND);
    os_file_t *f = os_open("/recordings/S0001.wav", OS_READ);
    uint8_t h[44];
    CHECK(f && os_read(f, h, sizeof h) == sizeof h);
    CHECK(fat_le32(h + 4) == 36 + 2 * given && fat_le32(h + 40) == 2 * given);
    unsigned count = 0;
    bool same = true;
    for (int16_t sample; os_read(f, &sample, 2) == 2; ++count)
        same = same && sample == (int16_t)count;
    CHECK(same && count == given);
    CHECK(os_close(f));
}

static void end(void)
{
    app_recorder.close(state);
    CHECK(!voice);
    s3_files_release();
    CHECK(!model.started && !model.fault);
}

/* ---- Tests ---- */

int main(void)
{
    /* The card gets full, with every length of the folder. At the end 4096
     * samples wait, the most that can. */
    for (unsigned others = 0; others < 18; ++others) {
        begin(others, 150);
        record();
        for (unsigned i = 0; i < 100 && voice; ++i) {
            waiting = 4096;
            draws();
        }
        CHECK(!voice);
        whole();
        CHECK(given > 6000 && free_space() > 64);
        end();
    }

    /* The last samples of a stop, of a pause and of a close cross the line. */
    static const unsigned keys[] = {OS_KEY_ENTER, ' ', 0};
    for (unsigned i = 0; i < 3; ++i) {
        begin(0, 129);
        record();
        waiting = 4096;
        if (keys[i])
            press(keys[i]);
        else
            app_recorder.close(state);
        CHECK(!voice);
        CHECK_EQ(given, 4096);
        whole();
        end();
    }

    /* Someone else takes most of what is left in the middle of a recording. */
    begin(0, 400);
    record();
    waiting = 4096;
    draws();
    CHECK_EQ(voice, OS_MICROPHONE);
    fill_to(60);
    waiting = 4096;
    draws();
    CHECK(!voice);
    whole();
    end();

    /* All of it at once: the recording cannot be kept, and no empty file is. */
    begin(0, 400);
    record();
    waiting = 4096;
    draws();
    fill_to(0);
    waiting = 4096;
    draws();
    CHECK(!voice && !there("/recordings/S0001.wav") && os_error() == OS_NOT_FOUND);
    CHECK(!there("/recordings/S0001.tmp") && os_error() == OS_NOT_FOUND);
    end();

    /* Too little from the start: the microphone stays off. */
    begin(0, 100);
    press(OS_KEY_ENTER);
    draws();
    draws();
    CHECK(!voice && !there("/recordings/S0001.wav") && !there("/recordings/S0001.tmp"));
    end();

    /* The card does not say how much is free. The count comes after the
     * picture that names it, before the microphone, and once. */
    begin(0, 400);
    end();
    fat_put(files_disk.info + 488, UINT32_MAX, 4);
    app_recorder.open(state, now);
    unsigned reads = model.reads;
    press(OS_KEY_ENTER);
    draws();
    CHECK_EQ(model.reads, reads);
    draws();
    CHECK(voice == OS_MICROPHONE && model.reads - reads > 1000);
    reads = model.reads;
    waiting = 4096;
    draws();
    CHECK(given && model.reads - reads < 200);
    press(OS_KEY_ENTER);
    whole();
    end();
    TEST_END();
}
