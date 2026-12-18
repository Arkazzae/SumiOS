/* Files, tones and tilt on the device, through the app interface. run.py reads the result lines:
 * "ok" and "FAIL" are checks, "info" are measurements.
 *
 * Files are written only in /sumios-test, which must not exist before, and it is removed at the
 * end. Names of other files on the card are never read into the log. A missing card is played by
 * holding the select line of the card high while nothing is written. */
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>

#include "board/audio.h"
#include "board/pins.h"
#include "sumios/files.h"
#include "sumios/system.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c.h"
#include "sdmmc_cmd.h"
#include "system/services.h"

#define ROOT  "/sumios-test"
#define OWNER ROOT "/owner"
#define MANY  ROOT "/many"

enum { MB = 1 << 20, ENTRIES = 500, BIG = 16384 };

static int failed, depth;
static uint8_t *big; /* BIG bytes, DMA-capable, for transfers. */

/* Until the app loader exists: count the nesting, which must be back at 0 after every call. */
void app_hold(void)
{
    depth++;
}

void app_release(void)
{
    depth--;
}

static bool check(bool ok, const char *name, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    printf("%s %s: ", ok ? "ok  " : "FAIL", name);
    vprintf(format, args);
    printf("\n");
    va_end(args);
    failed += !ok;
    return ok;
}

static void info(const char *name, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    printf("info %s: ", name);
    vprintf(format, args);
    printf("\n");
    va_end(args);
}

static int64_t now_us(void)
{
    return esp_timer_get_time();
}

static size_t heap(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_8BIT);
}

/* --- Tilt --- */

static uint8_t chip_get(i2c_master_dev_handle_t chip, uint8_t reg)
{
    uint8_t value = 0xff;
    i2c_master_transmit_receive(chip, &reg, 1, &value, 1, 20);
    return value;
}

static void tilt(void)
{
    i2c_master_dev_handle_t chip = i2c_device(0x69);
    os_tilt_t t[10];
    info("tilt chip id", "%02x", chip_get(chip, 0x00));
    int64_t start = now_us();
    bool ok = os_tilt(&t[0]);
    int64_t first = now_us() - start;
    check(ok, "tilt first", "%s after %" PRId64 " us", ok ? "answers" : "no answer", first);
    if (!ok)
        return;
    /* INTERNAL_STATUS 0x21: 0 means no configuration was loaded. */
    info("tilt chip", "internal status %02x, power %02x", chip_get(chip, 0x21),
         chip_get(chip, 0x7d));
    bool moved = false;
    for (int i = 1; i < 10; i++) {
        vTaskDelay(pdMS_TO_TICKS(20));
        os_tilt(&t[i]);
        moved |= memcmp(&t[i], &t[i - 1], sizeof t[i]) != 0;
    }
    int low = 2000, high = 0;
    for (int i = 0; i < 10; i++) {
        int g =
            (int)sqrt((double)t[i].x * t[i].x + (double)t[i].y * t[i].y + (double)t[i].z * t[i].z);
        low = g < low ? g : low;
        high = g > high ? g : high;
    }
    check(moved, "tilt live", "readings change between calls");
    check(low > 900 && high < 1100, "tilt gravity", "|a| from %d to %d, the first included", low,
          high);
    info("tilt axes", "x %d, y %d, z %d", t[9].x, t[9].y, t[9].z);
    start = now_us();
    os_tilt(&t[0]);
    info("tilt call", "%" PRId64 " us", now_us() - start);
    tilt_end();
    check(chip_get(chip, 0x7d) == 0, "tilt end", "accelerometer %s after tilt_end",
          chip_get(chip, 0x7d) ? "still on" : "off");
    /* A delay counted in ticks can be almost a tick shorter than requested. Start the
     * accelerometer at different times within a tick to catch short waits after reset. */
    enum { STARTS = 24 };
    int answered = 0;
    for (int i = 0; i < STARTS; i++) {
        vTaskDelay(pdMS_TO_TICKS(40));
        esp_rom_delay_us(i * 1000 / STARTS);
        answered += os_tilt(&t[0]);
        tilt_end();
    }
    check(answered == STARTS, "tilt again", "%d of %d starts", answered, STARTS);
    check(depth == 0, "tilt hold", "nesting %d", depth);
}

/* --- Sound --- */

/* Power at `hz` in `n` mono samples, by Goertzel. */
static double power(const int16_t *s, int n, double hz)
{
    double c = 2 * cos(2 * M_PI * hz / AUDIO_RATE), a = 0, b = 0;
    for (int i = 0; i < n; i++) {
        double v = s[i] + c * a - b;
        b = a;
        a = v;
    }
    return a * a + b * b - c * a * b;
}

static i2s_chan_handle_t listener(void)
{
    i2s_chan_handle_t rx;
    i2s_chan_config_t channel = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_SLAVE);
    if (i2s_new_channel(&channel, NULL, &rx) != ESP_OK)
        return NULL;
    /* The clocks come from the other port, which sends to the codec on the same pins. */
    const i2s_std_config_t format = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_RATE),
        .slot_cfg =
            I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED,
                     .bclk = PIN_SOUND_CLOCK,
                     .ws = PIN_SOUND_FRAME,
                     .dout = I2S_GPIO_UNUSED,
                     .din = PIN_SOUND_IN},
    };
    if (i2s_channel_init_std_mode(rx, &format) != ESP_OK || i2s_channel_enable(rx) != ESP_OK)
        return NULL;
    return rx;
}

static void microphone(i2c_master_dev_handle_t codec)
{
    static const uint8_t on[][2] = {
        {0x01, 0xbf}, /* ADC clocks as well. */
        {0x0a, 0x0c}, /* 16 bits out. */
        {0x0e, 0x02}, /* Microphone amplifier and modulator on. */
        {0x14, 0x18}, /* Microphone input, 24 dB. */
        {0x17, 0xbf}, /* 0 dB. */
        {0x1c, 0x6a},
    };
    for (size_t i = 0; i < sizeof on / sizeof *on; i++)
        i2c_master_transmit(codec, on[i], 2, 20);
}

/* `n` samples, after `skip` times as many. The microphone needs about half a second to start. */
static void record(i2s_chan_handle_t rx, int16_t *s, int n, int skip)
{
    size_t got;
    for (int i = 0; i <= skip; i++)
        i2s_channel_read(rx, s, (size_t)n * 2, &got, 500);
}

static void sound(void)
{
    i2c_master_dev_handle_t codec = i2c_device(0x18);
    enum { N = 8192 };
    int16_t *s = (int16_t *)big;
    audio_volume(5);
    int64_t start = now_us();
    os_tone(1000, 1500);
    info("tone call", "os_tone returns after %" PRId64 " us", now_us() - start);
    check(depth == 0, "tone hold", "nesting %d", depth);
    vTaskDelay(pdMS_TO_TICKS(100));
    uint8_t r00 = chip_get(codec, 0x00), r01 = chip_get(codec, 0x01), r0d = chip_get(codec, 0x0d),
            r12 = chip_get(codec, 0x12), r32 = chip_get(codec, 0x32);
    check(r00 == 0x80 && r01 == 0xb5 && !(r0d & 0xfc) && r12 == 0x00 && r32 == 0xbf - 40,
          "tone codec on", "00=%02x 01=%02x 0d=%02x 12=%02x 32=%02x", r00, r01, r0d, r12, r32);

    i2s_chan_handle_t rx = listener();
    if (check(rx, "tone listen", "a second port reads the codec")) {
        microphone(codec);
        record(rx, s, N, 4);
        int64_t sum = 0;
        for (int i = 0; i < N; i++)
            sum += s[i] * s[i];
        info("tone recorded", "rms %d, first samples %d %d %d %d", (int)sqrt((double)sum / N), s[0],
             s[1], s[2], s[3]);
        double at = power(s, N, 1000);
        os_tone(0, 0);
        vTaskDelay(pdMS_TO_TICKS(50));
        record(rx, s, N, 0);
        double after = power(s, N, 1000) + 1;
        check(at > 10 * after, "tone heard", "power at 1 kHz falls to 1/%.0f when it stops",
              at / after);
        i2s_channel_disable(rx);
        i2s_del_channel(rx);
    }
    /* Replace a tone while it plays, then let it end and the codec switch off. */
    os_tone(880, 200);
    vTaskDelay(pdMS_TO_TICKS(100));
    os_tone(660, 100);
    vTaskDelay(pdMS_TO_TICKS(1500));
    r00 = chip_get(codec, 0x00);
    r12 = chip_get(codec, 0x12);
    r0d = chip_get(codec, 0x0d);
    check(r00 == 0x1f && r12 == 0x02 && r0d == 0xfc, "tone codec off",
          "00=%02x 0d=%02x 12=%02x a second after the last tone", r00, r0d, r12);
    os_tone(500, 2000);
    vTaskDelay(pdMS_TO_TICKS(100));
    tone_end();
    vTaskDelay(pdMS_TO_TICKS(1200));
    check(chip_get(codec, 0x00) == 0x1f, "tone end", "tone_end silences a long tone");
}

/* --- Files --- */

/* Entries in ROOT other than the mark, or -1 when it cannot be read. */
static int others(void)
{
    os_entry_t e;
    int n = 0;
    os_folder_t *d = os_folder_open(ROOT);
    if (!d)
        return -1;
    while (os_folder_next(d, &e))
        n += strcmp(e.name, "owner") != 0;
    os_folder_close(d);
    return n;
}

static void cleanup(void)
{
    char path[64];
    static const char *const files[] = {ROOT "/data.bin",  ROOT "/seek.bin", ROOT "/zażółć.txt",
                                        ROOT "/a/b/c.txt", ROOT "/four0",    ROOT "/four1",
                                        ROOT "/four2",     ROOT "/four3",    ROOT "/four4",
                                        ROOT "/lost.bin"};
    static const char *const folders[] = {ROOT "/a/b", ROOT "/a", ROOT "/A2", MANY};
    for (int i = 0; i < ENTRIES; i++) {
        snprintf(path, sizeof path, MANY "/entry-%03d.txt", i);
        os_remove(path);
    }
    for (size_t i = 0; i < sizeof files / sizeof *files; i++)
        os_remove(files[i]);
    for (size_t i = 0; i < sizeof folders / sizeof *folders; i++)
        os_remove(folders[i]);
    /* The mark goes last, and only when nothing else is left, so that a later run can still
     * clean up after one that failed half way. */
    if (!others()) {
        os_remove(OWNER);
        os_remove(ROOT);
    }
}

/* Bytes per second writing then reading 1 MB in blocks of `block`, checked byte for byte. */
static void speed(int block)
{
    os_file_t *f = os_open(ROOT "/data.bin", OS_WRITE);
    if (!f)
        return;
    int64_t start = now_us();
    bool ok = true;
    for (int at = 0; at < MB; at += block) {
        for (int i = 0; i < block; i += 4)
            *(uint32_t *)(big + i) = (uint32_t)(at + i) * 2654435761u;
        ok &= os_write(f, big, (size_t)block);
    }
    ok &= os_close(f);
    int64_t wrote = now_us() - start;
    f = os_open(ROOT "/data.bin", OS_READ);
    start = now_us();
    int wrong = 0;
    for (int at = 0; f && at < MB; at += block) {
        ok &= os_read(f, big, (size_t)block) == (size_t)block;
        for (int i = 0; i < block; i += 4)
            wrong += *(uint32_t *)(big + i) != (uint32_t)(at + i) * 2654435761u;
    }
    int64_t read = now_us() - start;
    ok &= f && os_close(f);
    check(ok && !wrong, "files speed",
          "blocks of %5d: write %4" PRId64 " KB/s, read %4" PRId64 " KB/s, %d words wrong", block,
          (int64_t)MB * 1000000 / 1024 / wrote, (int64_t)MB * 1000000 / 1024 / read, wrong);
}

static void many(void)
{
    char path[64];
    os_make_folder(MANY);
    int64_t start = now_us();
    bool ok = true;
    for (int i = 0; i < ENTRIES && ok; i++) {
        snprintf(path, sizeof path, MANY "/entry-%03d.txt", i);
        os_file_t *f = os_open(path, OS_WRITE);
        ok = f && os_close(f);
    }
    info("files create", "%d empty files in %" PRId64 " ms", ENTRIES, (now_us() - start) / 1000);
    start = now_us();
    os_folder_t *folder = os_folder_open(MANY);
    os_entry_t e;
    int count = 0, ours = 0;
    while (folder && os_folder_next(folder, &e)) {
        count++;
        ours += !strncmp(e.name, "entry-", 6) && !e.folder && e.size == 0;
    }
    if (folder)
        os_folder_close(folder);
    int64_t listed = now_us() - start;
    check(ok && count == ENTRIES && ours == ENTRIES, "files list",
          "%d of %d entries in %" PRId64 " ms", ours, ENTRIES, listed / 1000);
    start = now_us();
    for (int i = 0; i < 50; i++) {
        snprintf(path, sizeof path, MANY "/entry-%03d.txt", i * 10);
        os_file_t *f = os_open(path, OS_READ);
        os_close(f);
    }
    info("files open", "open and close in a folder of %d: %" PRId64 " us", ENTRIES,
         (now_us() - start) / 50);
    start = now_us();
    for (int i = 0; i < ENTRIES; i++) {
        snprintf(path, sizeof path, MANY "/entry-%03d.txt", i);
        os_remove(path);
    }
    info("files remove", "%d files in %" PRId64 " ms", ENTRIES, (now_us() - start) / 1000);
    check(os_remove(MANY), "files remove folder", "empty again");
}

static void rules(void)
{
    os_entry_t e;
    struct timeval t = {.tv_sec = 1797516300}; /* 17 December 2026, 14:05. */
    settimeofday(&t, NULL);
    os_file_t *f = os_open(ROOT "/zażółć.txt", OS_WRITE);
    bool ok = f && os_write(f, "gęś", 5) && os_close(f);
    ok &= os_look(ROOT "/zażółć.txt", &e);
    check(ok && e.size == 5 && !strcmp(e.name, "zażółć.txt") && e.changed >= t.tv_sec - 2 &&
              e.changed <= t.tv_sec + 4,
          "files name", "UTF-8 name, size %" PRIu32 ", %+" PRId64 " s from the clock", e.size,
          (int64_t)e.changed - t.tv_sec);

    f = os_open(ROOT "/zażółć.txt", OS_APPEND);
    ok = f && os_write(f, "!", 1) && os_close(f) && os_look(ROOT "/zażółć.txt", &e);
    check(ok && e.size == 6, "files append", "size %" PRIu32, e.size);

    f = os_open(ROOT "/seek.bin", OS_WRITE);
    ok = f && os_write(f, "ab", 2) && os_seek(f, 3000) && os_write(f, "z", 1) && os_close(f);
    f = os_open(ROOT "/seek.bin", OS_READ);
    size_t n = f ? os_read(f, big, 4000) : 0;
    int nonzero = 0;
    for (size_t i = 2; i < 3000 && n == 3001; i++)
        nonzero += big[i] != 0;
    ok &= n == 3001 && big[3000] == 'z' && f && os_seek(f, 2999) && os_read(f, big, 9) == 2;
    os_close(f);
    check(ok && !nonzero, "files seek", "a gap of zeros, %d bytes not", nonzero);

    f = os_open(ROOT "/seek.bin", OS_READ);
    ok = f && !os_write(f, "x", 1) && os_error() == OS_FAILED;
    os_close(f);
    f = os_open(ROOT "/seek.bin", OS_WRITE);
    ok &= f && os_read(f, big, 1) == 0 && os_error() == OS_FAILED;
    os_close(f);
    check(ok, "files modes", "no writing what is read, no reading what is written");

    ok = !os_open(ROOT "/none/x", OS_WRITE) && os_error() == OS_NOT_FOUND;
    ok &= !os_open(ROOT "/none", OS_READ) && os_error() == OS_NOT_FOUND;
    ok &= !os_make_folder(ROOT) && os_error() == OS_EXISTS;
    ok &= !os_make_folder("/") && os_error() == OS_EXISTS;
    ok &= !os_open("relative", OS_READ) && os_error() == OS_FAILED;
    ok &= !os_open(ROOT "//x", OS_READ) && os_error() == OS_FAILED;
    ok &= !os_look(ROOT "/../x", &e) && os_error() == OS_FAILED;
    check(ok, "files errors", "missing, existing and malformed paths");

    ok = os_make_folder(ROOT "/a") && os_make_folder(ROOT "/a/b");
    f = os_open(ROOT "/a/b/c.txt", OS_WRITE);
    ok &= f && os_close(f);
    ok &= !os_rename(ROOT "/a", ROOT "/a/b/a") && os_error() == OS_FAILED;
    ok &= !os_rename(ROOT "/a", ROOT "/A/b/a") && os_error() == OS_FAILED;
    ok &= !os_remove(ROOT "/a") && os_error() == OS_FAILED;
    ok &= os_rename(ROOT "/a", ROOT "/A2") && os_look(ROOT "/A2/b/c.txt", &e);
    ok &= !os_rename(ROOT "/A2/b/c.txt", ROOT "/zażółć.txt") && os_error() == OS_EXISTS;
    ok &= os_rename(ROOT "/A2/b/c.txt", ROOT "/a2/c.txt");
    check(ok, "files rename", "not into itself in any case, not over another, folders move");
    os_remove(ROOT "/a2/c.txt");
    os_remove(ROOT "/A2/b");
    os_remove(ROOT "/A2");

    os_file_t *four[5];
    char path[32];
    size_t before = heap();
    for (int i = 0; i < 5; i++) {
        snprintf(path, sizeof path, ROOT "/four%d", i);
        four[i] = os_open(path, OS_WRITE);
    }
    check(four[3] && !four[4] && os_error() == OS_FULL, "files four", "the fifth is refused");
    check(!os_folder_open(ROOT) && os_error() == OS_FULL, "files four folders",
          "folders count as well");
    info("files memory", "four open files take %d bytes more", (int)(before - heap()));
    os_write(four[0], "x", 1);
    files_end();
    ok = os_look(ROOT "/four0", &e) && e.size == 1;
    check(ok, "files end", "closes and saves what the app left open");
    uint32_t free_kb, total_kb;
    int64_t start = now_us();
    ok = os_space(&free_kb, &total_kb);
    check(ok && free_kb < total_kb, "files space",
          "%" PRIu32 " of %" PRIu32 " MB free, %" PRId64 " ms", free_kb >> 10, total_kb >> 10,
          (now_us() - start) / 1000);
    ok = !os_close((os_file_t *)big) && os_error() == OS_FAILED;
    check(ok, "files foreign", "a pointer that is no open file is refused");
}

static void hold_select(bool high)
{
    if (high) {
        gpio_set_level(PIN_CARD_SELECT, 1);
        gpio_hold_en(PIN_CARD_SELECT);
    } else {
        gpio_hold_dis(PIN_CARD_SELECT);
    }
}

/* The card goes while a file is open for reading, and comes back. */
static void missing(void)
{
    os_entry_t e;
    os_file_t *f = os_open(ROOT "/data.bin", OS_READ);
    if (!check(f && os_read(f, big, 512) == 512, "missing setup", "a file open for reading"))
        return;
    hold_select(true);
    int64_t start = now_us();
    size_t n = os_read(f, big, BIG);
    int64_t read = now_us() - start;
    check(n < BIG && os_error() == OS_NO_CARD && read < 1000000, "missing read",
          "%u bytes, error %d after %" PRId64 " ms", (unsigned)n, os_error(), read / 1000);
    start = now_us();
    bool ok = !os_look(ROOT, &e) && os_error() == OS_NO_CARD;
    check(ok, "missing look", "no card after %" PRId64 " ms", (now_us() - start) / 1000);
    start = now_us();
    ok = !os_look(ROOT, &e) && os_error() == OS_NO_CARD;
    check(ok, "missing again", "%" PRId64 " us while the last try is recent", now_us() - start);
    hold_select(false);
    vTaskDelay(pdMS_TO_TICKS(600));
    start = now_us();
    ok = os_look(ROOT, &e) && e.folder;
    check(ok, "missing back", "the card is found again in %" PRId64 " ms",
          (now_us() - start) / 1000);
    ok = os_read(f, big, 512) == 0 && os_error() == OS_NO_CARD;
    check(ok, "missing old file", "a file from before the gap fails");
    check(!os_close(f), "missing close", "closing it reports that it was lost");
    check(depth == 0, "missing hold", "nesting %d", depth);

    /* The same while writing, with some bytes still waiting in the file's buffer. */
    f = os_open(ROOT "/lost.bin", OS_WRITE);
    if (check(f && os_write(f, big, 100), "missing write setup", "100 bytes buffered")) {
        hold_select(true);
        start = now_us();
        ok = !os_write(f, big, BIG) && os_error() == OS_NO_CARD;
        int64_t wrote = now_us() - start;
        check(ok && wrote < 1000000, "missing write", "refused, error %d after %" PRId64 " ms",
              os_error(), wrote / 1000);
        start = now_us();
        ok = !os_close(f) && os_error() == OS_NO_CARD;
        check(ok, "missing write close", "reports the file as not saved after %" PRId64 " ms",
              (now_us() - start) / 1000);
        hold_select(false);
        vTaskDelay(pdMS_TO_TICKS(600));
        ok = os_look(ROOT, &e) && e.folder;
        check(ok, "missing write back", "the card is found again");
    }

    files_end();
    size_t before = heap();
    hold_select(true);
    vTaskDelay(pdMS_TO_TICKS(600));
    start = now_us();
    ok = !os_look(ROOT, &e) && os_error() == OS_NO_CARD;
    check(ok, "missing at start", "no card after %" PRId64 " ms", (now_us() - start) / 1000);
    check(heap() == before, "missing memory", "%d bytes kept without a card",
          (int)(before - heap()));
    hold_select(false);
    vTaskDelay(pdMS_TO_TICKS(600));
}

static void files(void)
{
    os_entry_t e;
    size_t start_heap = heap();
    int64_t start = now_us();
    bool there = os_look(ROOT, &e);
    os_error_t why = os_error();
    info("files mount", "first call %" PRId64 " ms, %d bytes taken", (now_us() - start) / 1000,
         (int)(start_heap - heap()));
    if (!check(there || why == OS_NOT_FOUND, "files card", "error %d", why))
        return;
    if (there) {
        if (!check(os_look(OWNER, &e) || !others(), "files folder",
                   "a " ROOT " left over is ours or empty, else nothing is done"))
            return;
        cleanup(); /* Left over from a run of ours that stopped. */
    }
    os_file_t *f;
    bool ok = os_make_folder(ROOT) && (f = os_open(OWNER, OS_WRITE)) && os_close(f);
    if (!check(ok, "files folder", "made " ROOT))
        return;
    start = now_us();
    for (int i = 0; i < 50; i++)
        os_look(ROOT, &e);
    info("files look", "%" PRId64 " us", (now_us() - start) / 50);
    start = now_us();
    for (int i = 0; i < 50; i++)
        os_close(os_open(OWNER, OS_READ));
    info("files open small", "open and close in a folder of one: %" PRId64 " us",
         (now_us() - start) / 50);
    speed(512);
    speed(4096);
    speed(BIG);
    UBaseType_t before = uxTaskGetStackHighWaterMark(NULL);
    rules();
    many();
    info("files stack", "high water mark went from %u to %u bytes free", (unsigned)before,
         (unsigned)uxTaskGetStackHighWaterMark(NULL));
    missing();
    cleanup();
    check(!os_look(ROOT, &e) && os_error() == OS_NOT_FOUND, "files cleanup", ROOT " is gone");
    files_end();
    info("files first use", "%d bytes stay after the first mount", (int)(start_heap - heap()));
    size_t again = heap();
    os_look("/", &e);
    files_end();
    check(heap() == again, "files memory back", "%d bytes kept after another mount",
          (int)(again - heap()));
    info("files sizes", "FATFS %u, FIL %u, FF_DIR %u, sdmmc_card_t %u bytes",
         (unsigned)sizeof(FATFS), (unsigned)sizeof(FIL), (unsigned)sizeof(FF_DIR),
         (unsigned)sizeof(sdmmc_card_t));
    check(depth == 0, "files hold", "nesting %d", depth);
}

static void run(void *unused)
{
    big = heap_caps_malloc(BIG, MALLOC_CAP_DMA);
    tilt();
    sound();
    files();
    printf("services: done, %d failed\n", failed);
    vTaskDelete(NULL);
}

void app_main(void)
{
    /* Like an app: in its own task on core 1. */
    xTaskCreatePinnedToCore(run, "test", 16384, NULL, 4, NULL, 1);
}
