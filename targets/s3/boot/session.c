/* QEMU keyboard, ADC, I2S and accelerometer inputs. The runtime, timer interrupt, scheduler,
 * renderer, applications and storage driver are unchanged. */
#include "keys.h"
#include "guard.h"
#include "app.h"
#include "battery.h"
#include "speaker.h"
#include "es8311.h"
#include "bus.h"
#include "desktop.h"
#include "preferences.h"
#include "store.h"
#include "uart.h"
#include <string.h>

static unsigned initial, step, after_save;
static bool together, many;
static bool sampled;

int __real_s3_battery_step(s3_battery_t *b, int shown);
int __wrap_s3_battery_step(s3_battery_t *b, int shown)
{
    int result = __real_s3_battery_step(b, shown);
    if (!sampled && result != S3_ADC_PENDING) {
        sampled = true;
        emit(result == 65 ? "@battery-65\n" : "!battery\n");
    }
    return result;
}

#ifdef S3_BOOT_APPS
#include "bmi270.h"
#include "card/apps.h"
#include "civil.h"

/* System sees the absent chip. Attach a simulated chip for Level. Only
 * the QEMU session linker redirects register reads and writes here. */
enum { START_LEVEL = 600, CALIBRATE };
static bool connected, powered;
static bool setup, home;
static unsigned chunks, samples;

bool __real_s3_bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t count);
bool __wrap_s3_bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t count)
{
    if (!connected)
        return __real_s3_bus_read(address, reg, data, count);
    if (address != BMI270_ADDRESS)
        return false;
    if (reg == 0 && count == 1) {
        *data = 0x24;
    } else if (reg == 0x21 && count == 1 && chunks == 128) {
        *data = 1;
    } else if (reg == 0x0c && count == 6 && powered) {
        /* 300, 400, 866 mg in screen coordinates. */
        const int16_t chip[3] = {-4916, 6554, 14189};
        memcpy(data, chip, count);
        ++samples;
    } else {
        return false;
    }
    return true;
}

static bool motion_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    if (!connected || address != BMI270_ADDRESS)
        return false;
    if (reg == 0x5e) {
        if (count != 64 || chunks >= 128 || memcmp(data, bmi270_config + chunks * 64, 64))
            return false;
        ++chunks;
    }
    if (reg == 0x7d && count == 1)
        powered = *data == 4;
    return true;
}

static bool calibrated(void)
{
    int32_t zero[2];
    return s3_app_load("level", "zero", zero, sizeof zero) == sizeof zero &&
           zero[0] == 0 && zero[1] == 3000;
}
#endif

static unsigned codec_writes;
unsigned s3_test_audible(void);
bool __real_s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count);
bool __wrap_s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    if (address == ES_ADDRESS) {
        ++codec_writes;
        if (codec_writes == ES_CHARGE_COUNT + ES_PLAY_COUNT + 1 &&
            (reg != ES_DAC_VOLUME || count != 1 || data[0] != es8311_volume(6)))
            return false;
        return count == 1;
    }
#ifdef S3_BOOT_APPS
    return motion_write(address, reg, data, count);
#else
    return __real_s3_bus_write(address, reg, data, count);
#endif
}

bool s3_button(void)
{
    return false;
}

bool s3_keys_init(void)
{
    s3_bus_init();
    char note[2];
    initial = s3_load(S3_NOTE, note, sizeof note);
    const char *expected = "AB";
#ifdef S3_BOOT_APPS
    /* A separate disposable copy of the last valid snapshot. */
    if (initial == 2 && !memcmp(note, "AH", 2)) {
        expected = "AH";
        home = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, NULL, 0) == S3_HOME_BYTES;
        setup = !home;
    }
#endif
    const s3_preferences_t *p = s3_preferences();
    if (memcmp(p->language, initial ? "pl" : "en", 3) || p->brightness != (initial ? 8 : 7) ||
        p->volume != (initial ? 6 : 5) ||
        s3_off_time() != (initial ? 120000000 : 60000000)) {
        emit("!preferences\n");
        return false;
    }
#ifdef S3_BOOT_APPS
    os_time_t time;
    if (p->city != (initial ? 1 : 0) || os_time(&time)) {
        emit("!clock-restore\n");
        return false;
    }
    if (initial && !calibrated()) {
        emit("!calibration\n");
        return false;
    }
#endif
    uint32_t duration;
    uint8_t qr[32];
    if (s3_storage() != S3_FLASH || initial > 2 || memcmp(note, expected, initial) ||
        (initial && (s3_load(S3_DURATION, &duration, sizeof duration) != 4 ||
                     duration != 90000 || s3_load(S3_QR_PLACE, NULL, 0) != 6 ||
                     s3_load(S3_QR_FIRST, qr, sizeof qr) != 14 || memcmp(qr + 4, "SUMIOS", 7)))) {
        emit("!restore\n");
        return false;
    }
    return true;
}

/* Places in the launcher, reached with the right arrow from the last one. */
enum { SELECT_QR = 700, SELECT_LEVEL, SELECT_VIEW };

static unsigned place(int code)
{
#ifdef S3_BOOT_APPS
    if (code < SELECT_VIEW)
        return APPS + (unsigned)s3_apps_find(code == SELECT_QR ? "qr" : "level");
#else
    if (code == SELECT_QR)
        return QR;
#endif
    return (unsigned)(code - SELECT_VIEW);
}

/* One key towards it, or 0 there. The launcher wraps after the last app. */
static int towards(int code)
{
    static unsigned at = START;
#ifdef S3_BOOT_APPS
    unsigned end = APPS + (unsigned)s3_apps_count();
#else
    unsigned end = VIEW_END;
#endif
    if (at == place(code))
        return 0;
    at = at + 1 < end ? at + 1 : COUNTDOWN;
    return S3_KEY_RIGHT;
}

/* The keys for QR come as many at a time as the keyboard holds, up to the first
 * one after it: an app opens, takes its keys and closes before a picture is
 * drawn. The others come alone, for the sensor and for a commit each. */
bool s3_keys_together(void) { return together; }

int s3_key_typing(bool typing)
{
    together = false;
    static const int create[] = {
        SELECT_VIEW + SYSTEM, S3_KEY_ENTER, S3_KEY_ENTER, S3_KEY_ESC, S3_KEY_ESC,
#ifdef S3_BOOT_APPS
        SELECT_LEVEL, START_LEVEL, CALIBRATE, GO_HOME,
#endif
        SELECT_QR,
        S3_KEY_ENTER, 'S', 'U', 'M', 'I', 'O', 'S', S3_KEY_ENTER, GO_HOME,
        SELECT_VIEW + COUNTDOWN, S3_KEY_ENTER, '1', '3', '0', S3_KEY_ENTER, GO_HOME,
        SELECT_VIEW + SYSTEM, S3_KEY_ENTER, 'S', S3_KEY_LEFT, S3_KEY_LEFT, /* Polish. */
        S3_KEY_DOWN, S3_KEY_RIGHT, S3_KEY_DOWN, S3_KEY_RIGHT, S3_KEY_DOWN, S3_KEY_RIGHT,
        S3_KEY_ESC,
#ifdef S3_BOOT_APPS
        'T', S3_KEY_RIGHT, '2', '0', '2', '6', '1', '2', '1', '9', '2', '3', '4', '0',
        S3_KEY_ENTER,
#endif
        S3_KEY_ESC,
        SELECT_VIEW + PAD, S3_KEY_ENTER, 'A',
    };
    static const int reopen[] = {
        SELECT_QR, S3_KEY_ENTER, ' ', GO_HOME, SELECT_VIEW + PAD, S3_KEY_ENTER, 'B', GO_HOME,
    };
    if (!sampled)
        return 0;
    /* Leave the first two alarms for the board's wakeup check. */
    unsigned n = step++;
    if (n < 3)
        return 0;
    n -= 3;
#ifdef S3_BOOT_APPS
    if (home || setup) {
        static const int first[] = {
            'h', S3_KEY_ENTER, S3_KEY_ENTER, 'l', 'o', 'n', 'd', 'o', 'n',
            S3_KEY_ENTER, S3_KEY_ENTER,
        };
        if (setup && n < sizeof first / sizeof *first)
            return first[n];
        static const int search[] = {'q', 'r', S3_KEY_ENTER};
        if (home && n < sizeof search / sizeof *search)
            return search[n];
        if (s3_storage() == S3_PENDING)
            return 0;
        uint8_t record[S3_HOME_BYTES];
#ifdef S3_GUARD
        s3_stack_report(S3_STACK_END);
#endif
        if (s3_storage() != S3_FLASH || s3_preferences()->city != 1 ||
            s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, record, sizeof record) != sizeof record ||
            memcmp(record, (uint8_t[]){1, 1, 1, 0, 0, 0}, sizeof record) ||
            (home && (typing || !s3_app_key(' ', 0))))
            emit("!home\n");
        else
            emit(home ? "@home-restored\n" : "@setup-committed\n");
        for (;;) {}
    }
#endif
    if (!initial && n < sizeof create / sizeof *create) {
#ifdef S3_BOOT_APPS
        if (create[n] == START_LEVEL) {
            connected = true;
            return S3_KEY_ENTER;
        }
        if (create[n] == CALIBRATE) {
            if (samples < 3) {
                --step;
                return 0;
            }
            return S3_KEY_ENTER;
        }
#endif
        if (create[n] >= SELECT_QR && create[n] <= SELECT_VIEW + VIEW_END) {
            int key = towards(create[n]);
            step -= key != 0;
            together = many = create[n] == SELECT_QR;
            return key;
        }
        together = many;
        return create[n];
    }
    if (initial && n < (initial == 1 ? sizeof reopen / sizeof *reopen : 3)) {
        if ((n == 2 && typing) || (n == 6 && !typing))
            emit("!typing\n");
        if (reopen[n] >= SELECT_QR && reopen[n] <= SELECT_VIEW + VIEW_END) {
            int key = towards(reopen[n]);
            step -= key != 0;
            return key;
        }
        return reopen[n];
    }
    if (s3_storage() == S3_PENDING || s3_speaker_pending())
        return 0;
    /* Exercise the mapping again after both program and erase, without
     * a reset in between. Both writing paths finish with Notes selected. */
    if (initial < 2) {
        static const int again[] = {GO_HOME, SELECT_QR, S3_KEY_ENTER};
        if (after_save < sizeof again / sizeof *again) {
            int code = again[after_save++], key = code == SELECT_QR ? towards(code) : code;
            after_save -= code == SELECT_QR && key;
            return key;
        }
        if (typing || !s3_app_key(' ', 0))
            emit("!mapping-after-save\n");
    }
    char note[2];
    unsigned expected = initial ? 2 : 1;
    if (!initial)
        emit(codec_writes == ES_CHARGE_COUNT + ES_PLAY_COUNT + 1 + ES_PARK_COUNT && s3_test_audible() > 0 ?
             "@speaker-ok\n" : "!speaker\n");
#ifdef S3_BOOT_APPS
    os_time_t time;
    if (s3_preferences()->city != 1 || os_time(&time) != !initial ||
        (!initial && (time.year != 2026 || time.hour != 23 || time.minute != 40)))
        emit("!clock-save\n");
    if (!calibrated() || powered)
        emit("!level-save\n");
#endif
#ifdef S3_GUARD
    s3_stack_report(S3_STACK_END);
#endif
    if (s3_storage() != S3_FLASH || s3_load(S3_NOTE, note, sizeof note) != expected ||
        memcmp(note, "AB", expected))
        emit("!session\n");
    else
        emit(!initial ? "@created\n" : initial == 1 ? "@updated\n" : "@restored\n");
    for (;;) {}
}
