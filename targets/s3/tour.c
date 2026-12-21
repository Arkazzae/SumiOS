#include "desktop.h"
#include "app.h"
#include "keys.h"
#include "effects.h"
#include "store.h"
#include <string.h>
#ifdef S3_BOOT_APPS
#include "civil.h"
#endif
#ifdef S3_FILE_TEST
#ifndef S3_IR_MODEL
#error "The package tour must never transmit through GPIO44"
#endif
#include "ir.h"
#include "pcm.h"
#include "i2s.h"
#include "tests/files_disk.h"
#include "tests/silence.h"
#include "vault.h"
#include "usb/hid.h"
#include "tests/usb_model.h"
#include "sumios/devices.h"
#include "sumios/weather.h"
#include "playback.h"
#include "card/files.h"
#include "home.h"
#include "package.h"
#include "preferences.h"

/* Simulate a full SD/USB transfer before the shell reclaims this page.
 * The following frames must not depend on the old contents. */
static bool dirty_page(void)
{
    uint8_t *page = s3_app_buffer(OS_APP_PAGE);
    if (!page || s3_app_buffer(OS_APP_PAGE + 1) || (void *)page != (void *)s3_home_frame())
        return false;
    /* Different patterns make a stale pixel fail the QEMU/host comparison. */
#ifdef HOST
    memset(page, 0x5a, OS_APP_PAGE);
#else
    memset(page, 0xa5, OS_APP_PAGE);
#endif
    return true;
}

static bool type(desktop_t *d, const char *s)
{
    while (*s)
        if (!dispatch(d, *s++))
            return false;
    return true;
}

/* Pump bounded incremental I/O just as the scheduler services a due
 * frame. Keep the final image for the host/Xtensa comparison. */
static void settle(desktop_t *d)
{
    for (unsigned i = 0; i < 32; ++i) {
        d->now += 16000;
        render(d, 0);
        if (d->next_draw > d->now + 16000)
            break;
    }
}

static bool launch_next(desktop_t *d, unsigned view)
{
    if (d->view != HOME && !dispatch(d, GO_HOME))
        return false;
    if (model.started || model.fault || !dispatch(d, S3_KEY_RIGHT) ||
        !dispatch(d, S3_KEY_ENTER) || d->view != view)
        return false;
    settle(d);
    return !model.fault;
}

static bool contains(const char *path, const char *text, uint32_t size)
{
    os_entry_t e;
    if (!os_look(path, &e) || e.folder || (size && e.size != size))
        return false;
    os_file_t *f = os_open(path, OS_READ);
    char bytes[512];
    size_t n = os_read(f, bytes, sizeof bytes), len = strlen(text);
    if (!os_close(f))
        return false;
    for (size_t i = 0; i + len <= n; ++i)
        if (!memcmp(bytes + i, text, len))
            return true;
    return false;
}

static bool shelf(void)
{
    const char book[] = "Harbour\n\nThe path follows the river to a wooden bridge. "
                        "A small boat waits on the far bank.\n";
    if (!os_make_folder("/books"))
        return false;
    os_file_t *f = os_open("/books/Harbour.txt", OS_WRITE);
    bool ok = f && os_write(f, book, sizeof book - 1) && os_close(f);
    s3_files_release();
    return ok;
}

static bool stroke(desktop_t *d)
{
    static const int directions[] = {S3_KEY_RIGHT, S3_KEY_UP, S3_KEY_LEFT, S3_KEY_DOWN};
    if (!dispatch(d, ' '))
        return false;
    for (unsigned i = 0; i < 4; ++i) {
        int key = directions[i];
        if (!dispatch(d, key))
            return false;
        for (unsigned j = 0; j < (i % 2 ? 12 : 17); ++j) {
            d->now += 66000;
            render(d, 0);
        }
        if (!dispatch_event(d, &(os_key_t){.code = key, .kind = OS_RELEASE}))
            return false;
    }
    return dispatch_event(d, &(os_key_t){.code = ' ', .kind = OS_RELEASE});
}
#endif

/* Same path as physical keys. The clock stays frozen during the test. */
bool exercise(desktop_t *d, unsigned step)
{
    switch (step) {
    case 0: return d->view == HOME && d->selection == QR;
    case 1: return dispatch(d, S3_KEY_LEFT) && d->selection == STOPWATCH;
    case 2: return dispatch(d, S3_KEY_ENTER) && d->view == STOPWATCH;
    case 3:
        if (!dispatch(d, S3_KEY_ESC) || !dispatch(d, S3_KEY_RIGHT) ||
            !dispatch(d, S3_KEY_ENTER) || d->view != QR)
            return false;
        for (const char *p = "SUMIOS"; *p; ++p)
            if (!dispatch(d, *p))
                return false;
        return true;
    case 4: return dispatch(d, S3_KEY_ENTER) && dispatch(d, ' ');
    case 5:
        if (!dispatch(d, GO_HOME) || d->view != HOME)
            return false;
        s3_qr_reset();
        return dispatch(d, S3_KEY_RIGHT) && d->selection == SYSTEM;
    case 6: return dispatch(d, S3_KEY_ENTER) && d->view == SYSTEM;
    case 7: return dispatch(d, S3_KEY_ESC) && dispatch(d, S3_KEY_RIGHT) && d->selection == PAD;
    case 8: return dispatch(d, S3_KEY_ENTER) && d->view == PAD;
    case 9:
        if (!dispatch(d, S3_KEY_ESC))
            return false;
        for (int i = PAD; i <= LAST_VIEW; ++i)
            if (!dispatch(d, S3_KEY_RIGHT))
                return false;
        return d->selection == COUNTDOWN;
    case 10: return dispatch(d, S3_KEY_ENTER) && d->view == COUNTDOWN;
    case 11:
        return dispatch(d, S3_KEY_ESC) && dispatch(d, S3_KEY_RIGHT) &&
               dispatch(d, S3_KEY_RIGHT) && d->selection == QR;
#ifdef S3_BOOT_APPS
    case 12:
        return dispatch(d, S3_KEY_RIGHT) && dispatch(d, S3_KEY_RIGHT) &&
               dispatch(d, S3_KEY_RIGHT) && d->selection == LEVEL;
    case 13:
        return dispatch(d, S3_KEY_ENTER) && d->view == LEVEL;
    case 14:
        /* Its first frame asked for the sensor. */
        if (d->next_draw != d->now + 1000000 || d->motion != MOTION_LOADING)
            return false;
        d->now = d->next_draw;
        d->motion = MOTION_READING;
        d->tilt = (os_tilt_t){300, 400, 866};
        return true;
    case 15:
        if (d->next_draw != d->now + 33000)
            return false;
        d->now = d->next_draw;
        return dispatch(d, S3_KEY_ENTER);
    case 16: {
        int32_t zero[2];
        if (!dispatch(d, S3_KEY_ESC) || d->motion != MOTION_IDLE ||
            s3_app_load("level", "zero", zero, sizeof zero) != sizeof zero ||
            zero[0] || zero[1] != 3000 || !dispatch(d, S3_KEY_ENTER))
            return false;
        d->motion = MOTION_READING;
        return true;
    }
    case 17:
        return dispatch(d, GO_HOME) && dispatch(d, S3_KEY_LEFT) && dispatch(d, S3_KEY_LEFT) &&
               dispatch(d, S3_KEY_LEFT) && d->selection == QR;
    case 18:
        return exercise(d, 12) && dispatch(d, S3_KEY_RIGHT) && d->selection == METRONOME;
    case 19:
        return dispatch(d, S3_KEY_ENTER) && d->view == METRONOME;
    case 20:
        s3_effect_clear();
        return dispatch(d, ' ');
    case 21:
        if (!s3_effect_pending() || d->next_draw != d->now + 625000)
            return false;
        s3_effect_clear();
        d->now = d->next_draw;
        return true;
    case 22:
        if (!s3_effect_pending() || !dispatch(d, GO_HOME) ||
            !s3_app_load("metronome", "settings", NULL, 0))
            return false;
        s3_effect_clear();
        return dispatch(d, S3_KEY_RIGHT) && d->selection == SNAKE;
    case 23:
        return dispatch(d, S3_KEY_ENTER) && d->view == SNAKE;
    case 24:
        return dispatch(d, ' ');
    case 25:
        if (d->next_draw != d->now)
            return false;
        d->now += 80000;
        return true;
    case 26:
        return dispatch(d, GO_HOME) && s3_app_load("snake", "game", NULL, 0) &&
               dispatch(d, S3_KEY_ENTER) && d->view == SNAKE;
    case 27:
        if (d->next_draw != INT64_MAX || !dispatch(d, GO_HOME))
            return false;
        for (int i = SNAKE; i <= LAST_VIEW; ++i)
            if (!dispatch(d, S3_KEY_RIGHT))
                return false;
        return dispatch(d, S3_KEY_RIGHT) && dispatch(d, S3_KEY_RIGHT) && d->selection == QR;
    case 28:
        for (int i = QR; i < CALCULATOR; ++i)
            if (!dispatch(d, S3_KEY_RIGHT))
                return false;
        return d->selection == CALCULATOR;
    case 29:
        if (!dispatch(d, S3_KEY_ENTER) || d->view != CALCULATOR || !s3_app_typing())
            return false;
        for (const char *p = "2^10"; *p; ++p)
            if (!dispatch(d, *p))
                return false;
        return true;
    case 30:
        if (!dispatch(d, S3_KEY_ENTER))
            return false;
        for (const char *p = "5 mi to km"; *p; ++p)
            if (!dispatch(d, *p))
                return false;
        return true;
    case 31:
        return dispatch(d, S3_KEY_ENTER) && dispatch(d, '+');
    case 32: {
        char saved[16] = {0};
        return dispatch(d, GO_HOME) &&
               s3_app_load("calculator", "tape", saved, sizeof saved) > 66 &&
               !memcmp(saved + 1, "8.04672 km+", sizeof "8.04672 km+") &&
               dispatch(d, S3_KEY_ENTER) && d->view == CALCULATOR;
    }
    case 33:
        if (!dispatch(d, GO_HOME))
            return false;
        for (int i = CALCULATOR; i <= LAST_VIEW; ++i)
            if (!dispatch(d, S3_KEY_RIGHT))
                return false;
        return dispatch(d, S3_KEY_RIGHT) && dispatch(d, S3_KEY_RIGHT) && d->selection == QR;
    case 34:
        return dispatch(d, S3_KEY_RIGHT) && dispatch(d, S3_KEY_ENTER) && dispatch(d, 'T') &&
               d->setting_time;
    case 35:
        for (const char *p = "202603290159"; *p; ++p)
            if (!dispatch(d, *p))
                return false;
        return d->digit_count == 12;
    case 36:
        return dispatch(d, S3_KEY_ENTER) && !d->setting_time && dispatch(d, GO_HOME);
    case 37:
        for (int i = SYSTEM; i < CLOCK; ++i)
            if (!dispatch(d, S3_KEY_RIGHT))
                return false;
        return dispatch(d, S3_KEY_ENTER) && d->view == CLOCK;
    case 38: {
        os_time_t t;
        if (!os_time(&t) || t.hour != 1 || t.minute != 59 || t.zone != 60)
            return false;
        d->now += 60000000;
        return true;
    }
    case 39: {
        os_time_t t;
        return os_time(&t) && t.hour == 3 && !t.minute && t.zone == 120 &&
               dispatch(d, S3_KEY_TAB) && dispatch(d, '3') && dispatch(d, S3_KEY_ENTER);
    }
    case 40:
        return s3_notice()->active && s3_notice()->end == d->now + 3000000 &&
               dispatch(d, GO_HOME);
    case 41:
        d->now += 3000000;
        return s3_notice_tick(d->now) && !s3_notice_tick(d->now);
    case 42:
        if (!dispatch(d, ' ') || s3_notice()->expired || !dispatch(d, S3_KEY_RIGHT) ||
            !dispatch(d, S3_KEY_ENTER) || d->view != FISHING)
            return false;
        d->motion = MOTION_FAILED; /* A keyboard-only cast. */
        return true;
    case 43:
        return dispatch(d, ' ');
    case 44:
        d->now += 900000;
        return dispatch_event(d, &(os_key_t){.code = ' ', .kind = OS_REPEAT});
    case 45:
        return dispatch_event(d, &(os_key_t){.code = ' ', .kind = OS_RELEASE});
    case 46:
        s3_wall_forget();
        if (!dispatch(d, GO_HOME))
            return false;
#ifdef S3_FILE_TEST
        files_fixture(true);
        return dispatch(d, S3_KEY_RIGHT) && dispatch(d, S3_KEY_ENTER) &&
               d->view == TERMINAL && s3_app_typing();
    case 47:
    case 48:
    case 49:
    case 50: {
        static const char *commands[] = {"ls docs", "cat info.txt", "df", "cat info.txt"};
        if (step == 50) {
            if (os_error() != OS_OK || !model.started || model.fault || model.reads < 7)
                return false;
            model.disconnected = true;
        }
        for (const char *p = commands[step - 47]; *p; ++p)
            if (!dispatch(d, *p))
                return false;
        return dispatch(d, S3_KEY_ENTER);
    }
    case 51:
        if (os_error() != OS_NO_CARD || model.started || model.fault || !dispatch(d, GO_HOME))
            return false;
        model.disconnected = false;
        return s3_wall_set(0, "202612191430", 12) && launch_next(d, NOTES);
    case 52:
        return type(d, "Harbour") && dispatch(d, S3_KEY_ENTER) && type(d, "Meet at the bridge.");
    case 53:
        d->now += 2100000;
        settle(d);
        return model.writes && contains("/notes/Harbour.txt", "Meet at the bridge.", 19);
    case 54:
        if (!dispatch(d, GO_HOME) || model.started || !dispatch(d, S3_KEY_ENTER) || d->view != NOTES)
            return false;
        settle(d);
        return s3_app_typing();
    case 55:
        return launch_next(d, FILES);
    case 56:
        if (!dispatch(d, S3_KEY_ENTER))
            return false;
        settle(d);
        return true;
    case 57:
        return launch_next(d, CALENDAR);
    case 58:
        return type(d, "18:30 Walk");
    case 59:
        if (!dispatch(d, S3_KEY_ENTER))
            return false;
        settle(d);
        return contains("/calendar/calendar.ics", "SUMMARY:Walk", 0);
    case 60:
        return launch_next(d, PAINT);
    case 61:
        return stroke(d);
    case 62:
        if (!dispatch(d, S3_KEY_ESC))
            return false;
        settle(d);
        return contains("/drawings/Drawing 1.bmp", "BM", 16318);
    case 63:
        return dispatch(d, GO_HOME) && shelf() && launch_next(d, READER);
    case 64:
        if (!dispatch(d, S3_KEY_ENTER))
            return false;
        settle(d);
        return d->view == READER;
    case 65:
        if (!dispatch(d, S3_KEY_ENTER))
            return false;
        settle(d);
        return d->view == READER;
    case 66:
        if (model.fault || !dispatch(d, GO_HOME) || model.started || model.fault)
            return false;
        return s3_notice()->active && !strcmp(s3_notice()->title, "Walk");
    case 67:
        d->now = s3_notice()->end;
        return s3_notice_tick(d->now) && s3_notice()->expired;
    case 68:
        if (!dispatch(d, ' ') || s3_notice()->expired)
            return false;
        s3_wall_forget();
        for (int i = READER; i <= LAST_VIEW; ++i)
            if (!dispatch(d, S3_KEY_RIGHT))
                return false;
        return dispatch(d, S3_KEY_RIGHT) && dispatch(d, S3_KEY_RIGHT) && d->selection == QR;
    case 69:
        return dirty_page() && dispatch(d, 'h') && d->shell && dispatch(d, S3_KEY_DOWN);
    case 70:
        return dispatch(d, S3_KEY_ENTER) && !strcmp(s3_preferences()->language, "pl");
    case 71:
        return dispatch(d, S3_KEY_UP) && dispatch(d, S3_KEY_ENTER);
    case 72:
        return dispatch(d, S3_KEY_ENTER);
    case 73:
        return dispatch(d, S3_KEY_ENTER) && !d->unsaved && s3_wall_utc() != INT64_MIN;
    case 74:
        return dispatch(d, S3_KEY_ENTER);
    case 75:
        return type(d, "games");
    case 76:
        return dispatch(d, S3_KEY_ENTER);
    case 77:
        if (!dispatch(d, S3_KEY_RIGHT))
            return false;
        settle(d);
        return true;
    case 78:
        return dispatch(d, S3_KEY_ENTER) && (d->view == SNAKE || d->view == FISHING) &&
               !s3_home_frame() && !s3_app_buffer(1) && s3_home_clock(d->now) == INT64_MAX;
    case 79:
        return dispatch(d, GO_HOME) && d->view == HOME && d->shell && dirty_page() &&
               type(d, "settings") && dispatch(d, S3_KEY_ENTER);
    case 80:
        if (!dispatch(d, S3_KEY_RIGHT) || s3_preferences()->brightness != 8 ||
            !dispatch(d, S3_KEY_DOWN) || !dispatch(d, S3_KEY_DOWN) || !dispatch(d, S3_KEY_ENTER))
            return false;
        for (int i = 0; i < 3; ++i)
            if (!dispatch(d, S3_KEY_DOWN))
                return false;
        if (!dispatch(d, S3_KEY_ENTER) || !dispatch(d, S3_KEY_DOWN) ||
            !dispatch(d, S3_KEY_RIGHT) || !s3_home_idle(d))
            return false;
        settle(d);
        return true;
    case 81:
        if (!dispatch(d, GO_HOME) || !d->shell || d->unsaved)
            return false;
        s3_preferences_restore();
        s3_home_start(d, false);
        return d->shell && s3_home_idle(d) && s3_preferences()->brightness == 8 &&
               s3_home_clock(d->now) > d->now && dispatch(d, S3_KEY_ENTER);
    case 82:
        return type(d, "qr") && dispatch(d, S3_KEY_ENTER) && d->view == QR;
    case 83:
        if (!dispatch(d, GO_HOME))
            return false;
        s3_wall_forget();
        s3_home_start(d, false);
        return d->shell && !s3_home_idle(d);
    case 84:
        if (!dispatch(d, GO_HOME) || d->shell ||
            !s3_adjust(PREF_LANGUAGE, -1) || !s3_adjust(PREF_LIGHT, -1))
            return false;
        s3_home_start(d, false);
        return !d->shell && d->selection == QR;
    case 85:
        files_fixture(true);
        if (!os_make_folder("/music") || !os_make_folder("/music/Tests - Sound") ||
            !silent_file("/music/Tests - Sound/Silence.mp3", false, 16, 0))
            return false;
        s3_files_release();
        for (int i = QR; i < MUSIC; ++i)
            if (!dispatch(d, S3_KEY_RIGHT))
                return false;
        if (!dispatch(d, S3_KEY_ENTER) || d->view != MUSIC)
            return false;
        settle(d);
        return true;
    case 86:
        if (!dispatch(d, S3_KEY_ENTER))
            return false;
        settle(d);
        return true;
    case 87:
        s3_play_time(d->now);
        if (!dispatch(d, S3_KEY_ENTER))
            return false;
        for (unsigned i = 0; i < 80 && s3_play->state == OS_STARTING; ++i)
            s3_play_step();
        return s3_play->state == OS_PLAYING && !strcmp(s3_play->owner, "music") &&
               !strcmp(s3_play->title, "Silence");
    case 88:
        return dispatch(d, ' ') && s3_play->state == OS_PAUSED;
    case 89:
        return dispatch(d, 'x') && !s3_play->count && launch_next(d, REMOTE);
    case 90:
        return dispatch(d, S3_KEY_ENTER) && d->view == REMOTE;
    case 91:
        return dispatch(d, '+') && s3_ir_poll() == IR_BUSY;
    case 92:
        s3_effect_clear();
        return launch_next(d, RECORDER) && s3_ir_poll() == IR_IDLE;
    case 93: {
        static const int16_t silent[S3_FRAMES] = {0};
        if (!dispatch(d, S3_KEY_ENTER) || !s3_pcm_input())
            return false;
        for (int i = 0; i < 16; ++i)
            if (!s3_pcm_push(silent))
                return false;
        return true;
    }
    case 94:
        return dispatch(d, ' ') && !s3_pcm_active();
    case 95:
        return dispatch(d, S3_KEY_ENTER) &&
               contains("/recordings/S0001.wav", "RIFF", 44 + 2048);
    case 96:
        return dispatch(d, S3_KEY_DOWN) && dispatch(d, S3_KEY_ENTER) && s3_pcm_active();
    case 97: {
        int16_t played[S3_FRAMES];
        for (int i = 0; i < 8; ++i) {
            if (!s3_pcm_queued())
                return false;
            s3_pcm_output(played);
            for (int j = 0; j < S3_FRAMES; ++j)
                if (played[j])
                    return false;
        }
        return !s3_pcm_queued() && launch_next(d, TUNER) && s3_pcm_input();
    }
    case 98:
        return dispatch(d, S3_KEY_TAB) && s3_pcm_input();
    case 99:
        return dispatch(d, S3_KEY_LEFT) && s3_pcm_input();
    case 100:
        if (!dispatch(d, GO_HOME) || s3_pcm_active() || model.started || model.fault)
            return false;
        files_fixture(true);
        return launch_next(d, PASSWORDS) && s3_app_typing();
    case 101:
        return type(d, "sample passphrase") && dispatch(d, S3_KEY_ENTER) && s3_app_typing();
    case 102:
        return type(d, "sample passphrase") && dispatch(d, S3_KEY_ENTER) &&
               !s3_app_typing() && s3_vault_pending();
    case 103:
        s3_vault_step();
        if (!s3_vault_pending() || !dispatch(d, S3_KEY_ESC) || s3_vault_pending() ||
            s3_app_typing() || model.started || model.fault)
            return false;
        return launch_next(d, KEYBOARD) && !s3_hid_pending() && s3_app_typing();
    case 104: {
        usb_model_init();
        os_key_t start = {.code = 'u', .held = OS_CTRL, .kind = OS_PRESS};
        if (!dispatch_event(d, &start) || !s3_hid_pending())
            return false;
        s3_hid_step(0);
        s3_hid_step(25);
        return usb_model_connected();
    }
    case 105: {
        uint8_t packet[64];
        usb_model_event(3u << 12);
        s3_hid_step(26);
        usb_model_setup(0, 5, 7, 0, 0);
        s3_hid_step(27);
        if (usb_model_take(0, packet) != 0)
            return false;
        usb_model_setup(0, 9, 1, 0, 0);
        s3_hid_step(28);
        if (usb_model_take(0, packet) != 0 || !dispatch(d, 'a'))
            return false;
        s3_hid_step(29);
        return usb_model_take(1, packet) == 9 && packet[0] == 1 && packet[3] == 4;
    }
    case 106:
        d->motion = MOTION_READING;
        d->tilt = (os_tilt_t){585, -450, 600};
        d->now += 25000;
        return dispatch(d, S3_KEY_TAB) && !s3_app_typing();
    case 107:
        return dispatch(d, S3_KEY_TAB) && dispatch(d, ' ');
    case 108:
        return dispatch(d, S3_KEY_TAB);
    case 109: {
        uint8_t packet[64];
        if (!dispatch(d, GO_HOME) || s3_app_typing() || *s3_app_id())
            return false;
        for (unsigned id = 1; id <= 2; ++id) {
            s3_hid_step(29 + id);
            int n = usb_model_take(1, packet);
            if (n != (id == 1 ? 9 : 5) || packet[0] != id)
                return false;
            for (int i = 1; i < n; ++i)
                if (packet[i])
                    return false;
        }
        s3_hid_step(32);
        s3_hid_step(57);
        return !s3_hid_pending() && usb_model_restored() && d->view == HOME &&
               d->selection == KEYBOARD;
    }
    /* The network apps in a build without the service layer: each opens
     * and says it is offline, or that it needs its settings first. */
    case 110:
        return launch_next(d, WEATHER) && dispatch(d, S3_KEY_ENTER) &&
               os_weather_read(&(os_forecast_t){0}) == OS_WEATHER_OFFLINE;
    case 111:
        return launch_next(d, NEWS);
    case 112:
        return launch_next(d, NAMI);
    case 113:
        return launch_next(d, CHAT);
    case 114:
        return launch_next(d, MAIL);
    case 115:
        return launch_next(d, FTP);
    case 116:
        return launch_next(d, GITHUB);
    case 117:
        return launch_next(d, DOCKER);
    case 118:
        return launch_next(d, SSH);
    case 119:
        if (!dispatch(d, GO_HOME) || *s3_app_id() || model.started || model.fault)
            return false;
        for (int i = QR; i < SSH; ++i)
            if (!dispatch(d, S3_KEY_LEFT))
                return false;
        return d->view == HOME && d->selection == QR;
#else
        for (int i = FISHING; i <= LAST_VIEW; ++i)
            if (!dispatch(d, S3_KEY_RIGHT))
                return false;
        return dispatch(d, S3_KEY_RIGHT) && dispatch(d, S3_KEY_RIGHT) && d->selection == QR;
#endif
#endif
    default: return false;
    }
}
