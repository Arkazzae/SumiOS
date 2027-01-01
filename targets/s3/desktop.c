#include "desktop.h"
#include "keys.h"
#ifdef S3_CARD
#include "pcm.h"
#include "voice.h"
#include "playback.h"
#include "transfer.h"
#include "net/portal.h"
#include "card/files.h"
#endif
#include "app.h"
#ifdef S3_LIBRARY
#include "card/apps.h"
#include "account.h"
#include "consent.h"
#include "openwith.h"
#include "sideload.h"
#endif
#ifdef S3_BOOT_APPS
#include "badge.h"
#include "banner.h"
#include "civil.h"
#include "crash.h"
#include "home.h"
#include "notify.h"
#include "shell/cities.h"
#include "sumios/vpn.h"
#ifdef S3_CARD
#include "lock.h"
#include "lock_view.h"
#include "usb/hid.h"
#endif
#endif
#include <string.h>
#ifdef HOST
#undef NDEBUG
#include <assert.h>
#endif
#include "gfx/assets.h"
#include "gfx/color.h"
#include "gfx/shape.h"
#include "launcher.h"
#include "tools.h"
#include "store.h"
#include "preferences.h"

_Alignas(16) uint16_t pixels[GFX_W * PIXEL_ROWS];
static gfx_surface_t screen;
/* The columns a view is drawn through, see s3_strip. */
enum { WINDOW_COLUMNS = 16 };
static _Alignas(16) uint16_t window[WINDOW_COLUMNS * GFX_ROWS];
/* What render prepared. */
static struct {
    enum { SHOWS_NOTHING, SHOWS_VIEW, SHOWS_APP, SHOWS_SCENE, SHOWS_LOCK } kind;
    const gfx_scene_t *scene;
    const uint8_t *layer; /* The small launcher's. */
    const char *name;     /* The app that stopped, or that of the last error. */
#ifdef S3_BOOT_APPS
    char app[sizeof ((s3_crash_t *)0)->app]; /* What `name` shows once the app is gone. */
#endif
} prepared;
#define SMALL (&gfx_font_inter_12_600)
#define BODY (&gfx_font_inter_15_600)
enum { WHITE = 0xffff, DIM = 0xbdf7 };
/* The last picture stays this long before "Opening". A change to another table
 * of the same app is no opening to its owner, and it gets its memory or not
 * within the second that arena.c waits. So words come only when it is stuck. */
enum { SILENT = 300000, SILENT_CHANGE = 1500000 };

static void label(int x, int y, const char *s, const gfx_font_t *font, int align, int color)
{
    size_t n = 0;
    while (s[n])
        ++n;
    gfx_style_t style = {font, align, font == &gfx_font_clock_44 ? -23 : 0, {color, 255}};
    gfx_text(&screen, x, y, s, n, &style);
}

static void pair(char *out, unsigned n)
{
    out[0] = '0' + n / 10 % 10;
    out[1] = '0' + n % 10;
}

static void row(int y, const char *name, const char *value)
{
    label(10, y, name, BODY, GFX_LEFT, DIM);
    label(230, y, value, BODY, GFX_RIGHT, WHITE);
}

static void axis(int y, const char *name, int v)
{
    char text[10] = "       mg";
    unsigned n = v < 0 ? -v : v;
    int i = 6;
    do {
        text[--i] = '0' + n % 10;
        n /= 10;
    } while (n);
    if (v < 0)
        text[--i] = '-';
    row(y, name, text + i);
}

static void settings(const desktop_t *d)
{
    const s3_preferences_t *p = s3_preferences();
    label(10, 19, s3_text(TEXT_SETTINGS), BODY, GFX_LEFT, WHITE);
    label(230, 18, s3_text(TEXT_BACK), SMALL, GFX_RIGHT, DIM);
    char light[] = "10 / 10", volume[] = "10 / 10";
    pair(volume, p->volume);
    pair(light, p->brightness);
    static const char *const times[] = {"30 s", "1 min", "2 min", "5 min"};
    static const text_t names[] = {TEXT_LANGUAGE_TITLE, TEXT_BRIGHTNESS, TEXT_SCREEN_OFF, TEXT_VOLUME};
    const char *values[] = {s3_text(TEXT_LANGUAGE), light + (p->brightness < 10),
                            p->off < 4 ? times[p->off] : s3_text(TEXT_NEVER),
                            volume + (p->volume < 10)};
    for (unsigned i = 0; i < PREF_COUNT; ++i) {
        int y = PREF_COUNT == 4 ? 40 + i * 21 : 47 + i * 26;
        if (d->row == i)
            gfx_rect(&screen, 4, y - 16, 232, 21, (gfx_ink_t){0x198b, 255});
        row(y, s3_text(names[i]), values[i]);
    }
    label(10, 126, s3_text(d->unsaved || s3_storage() == S3_FAILED ? TEXT_UNSAVED : TEXT_CHANGE),
          SMALL, GFX_LEFT, DIM);
}

#ifdef S3_BOOT_APPS
static void time_fields(char *out, const os_time_t *time)
{
    pair(out, time->year / 100);
    pair(out + 2, time->year);
    pair(out + 5, time->month);
    pair(out + 8, time->day);
    pair(out + 11, time->hour);
    pair(out + 14, time->minute);
}

static void time_view(const desktop_t *d)
{
    label(10, 19, s3_text(TEXT_SET_TIME), BODY, GFX_LEFT, WHITE);
    label(230, 18, s3_text(TEXT_BACK), SMALL, GFX_RIGHT, DIM);
    gfx_rect(&screen, 4, 29, 232, 28, (gfx_ink_t){0x198b, 255});
    label(14, 48, "<", BODY, GFX_LEFT, WHITE);
    label(226, 48, ">", BODY, GFX_RIGHT, WHITE);
    label(120, 48, os_city_name(d->city), BODY, GFX_CENTER, WHITE);
    char value[] = "YYYY-MM-DD HH:MM";
    os_time_t local;
    if (!d->digit_count && s3_wall_local(d->city, &local))
        time_fields(value, &local);
    else {
        static const uint8_t positions[] = {0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15};
        for (unsigned i = 0; i < d->digit_count; ++i)
            value[positions[i]] = d->digits[i];
    }
    label(120, 84, value, &gfx_font_mono_13, GFX_CENTER, WHITE);
    label(120, 119, s3_text(d->time_error ? TEXT_BAD_TIME : TEXT_APPLY_TIME),
          SMALL, GFX_CENTER, d->time_error ? 0xfbaa : DIM);
}

static bool time_key(desktop_t *d, int key)
{
    d->time_error = false;
    if (key == S3_KEY_ESC || key == GO_HOME) {
        d->setting_time = false;
        if (key == GO_HOME)
            d->view = HOME;
    } else if (key == S3_KEY_LEFT || key == S3_KEY_RIGHT) {
        d->city = (d->city + CITY_COUNT + (key == S3_KEY_LEFT ? -1 : 1)) % CITY_COUNT;
    } else if (key == S3_KEY_ENTER) {
        d->time_error = !s3_wall_set(d->city, d->digits, d->digit_count);
        d->setting_time = d->time_error;
    } else if (key == S3_KEY_BACKSPACE && d->digit_count) {
        --d->digit_count;
    } else if (key >= '0' && key <= '9' && d->digit_count < sizeof d->digits) {
        d->digits[d->digit_count++] = key;
    } else {
        return false;
    }
    return true;
}

/* The words of s3_crash_text on five lines, the same in every language, as
 * they go into a bug report as they are. */
static void crash_view(void)
{
    label(10, 19, s3_text(TEXT_CARD_LAST_ERROR) + 3, BODY, GFX_LEFT, WHITE);
    label(230, 18, s3_text(TEXT_BACK), SMALL, GFX_RIGHT, DIM);
    s3_crash_t crash;
    if (!s3_crash_last(&crash))
        return;
    char text[S3_CRASH_TEXT];
    s3_crash_text(&crash, text);
    char *line = text;
    for (int y = 41; *line; y += 17) {
        char *end = line;
        while (*end != '\n')
            ++end;
        *end = 0;
        label(10, y, line, &gfx_font_mono_13, GFX_LEFT, WHITE);
        line = end + 1;
    }
    label(120, 128, s3_text(TEXT_CARD_ERROR_NOTE), SMALL, GFX_CENTER, DIM);
}

/* The most that 99:59:59 can count down. */
static const int64_t long_us = INT64_C(359999000000);

static unsigned left_of(const desktop_t *d, const s3_notice_t *card)
{
    return card->end > d->now ? (card->end - d->now + 999999) / 1000000 : 0;
}

/* When what status_time shows changes next. */
static int64_t status_due(const desktop_t *d)
{
    const s3_notice_t *card = s3_notice();
    if (card->active || card->expired) {
        if (card->active && card->end > d->now + long_us)
            return card->end != INT64_MAX ? card->end - long_us : INT64_MAX;
        if (!card->active)
            return INT64_MAX;
        unsigned left = left_of(d, card);
        return left ? card->end - (int64_t)(left - 1) * 1000000 : INT64_MAX;
    }
    os_time_t local;
    return os_time(&local) ? d->now + 1000000 : INT64_MAX;
}

/* Show an unacknowledged alarm first, then the earliest deadline. */
static void status_time(const desktop_t *d)
{
    const s3_notice_t *card = s3_notice();
    if (card->active || card->expired) {
        gfx_rect(&screen, 0, 0, 148, 23, (gfx_ink_t){0, 255});
        gfx_style_t style = {SMALL, GFX_LEFT, 0, {card->colour, 255}};
        const char *name = card->expired ? card->alert : card->title;
        gfx_text_ellipsis(&screen, 12, 17, name, strlen(name), card->expired ? 127 : 68, &style);
        if (card->active && card->end > d->now + long_us) {
            gfx_style_t detail = {SMALL, GFX_RIGHT, 0, {WHITE, 255}};
            gfx_text_ellipsis(&screen, 142, 17, card->line, strlen(card->line), 60, &detail);
        } else if (card->active) {
            unsigned left = left_of(d, card);
            char remaining[] = "00:00:00";
            pair(remaining, left / 3600);
            pair(remaining + 3, left / 60 % 60);
            pair(remaining + 6, left % 60);
            label(142, 17, remaining + (left < 3600 ? 3 : 0), SMALL, GFX_RIGHT, WHITE);
        }
    } else {
        os_time_t local;
        if (os_time(&local)) {
            char hhmm[] = "00:00";
            pair(hhmm, local.hour);
            pair(hhmm + 3, local.minute);
            label(100, 17, hhmm, SMALL, GFX_CENTER, DIM);
        } else if (d->selection == SYSTEM) {
            label(101, 17, s3_text(TEXT_OPEN_HOME), SMALL, GFX_CENTER, DIM);
        }
    }
}

void s3_select(desktop_t *d, unsigned selection)
{
    d->selection = selection;
    memset(d->app, 0, sizeof d->app);
    const char *id = selection < APPS ? NULL : s3_apps_app((int)(selection - APPS), "en").id;
    if (id)
        memcpy(d->app, id, strnlen(id, sizeof d->app - 1));
}

void s3_reselect(desktop_t *d)
{
    if (d->selection < APPS)
        return;
    int k = s3_apps_find(d->app);
    d->selection = k < 0 ? SYSTEM : APPS + (unsigned)k;
}

static unsigned last(void)
{
    return APPS - 1 + (unsigned)s3_apps_count();
}
#else
static void s3_select(desktop_t *d, unsigned selection)
{
    d->selection = selection;
}

static unsigned last(void)
{
    return APPS - 1;
}
#endif

#ifdef S3_CARD
static void music_view(void)
{
    const live_play_t *p = s3_play;
    label(10, 19, "MP3", BODY, GFX_LEFT, WHITE);
    label(230, 18, s3_text(p->count ? TEXT_CARD_MUSIC_BACK : TEXT_BACK), SMALL, GFX_RIGHT, DIM);
    label(10, 126, s3_text(TEXT_CARD_TAB_MIC), SMALL, GFX_LEFT, DIM);
    if (!p->count) {
        bool reading = s3_play_scanning();
        label(120, 71, s3_text(reading ? TEXT_CARD_READ : TEXT_CARD_NO_MUSIC), BODY, GFX_CENTER, WHITE);
        if (!reading)
            label(230, 126, s3_text(TEXT_CARD_RESCAN), SMALL, GFX_RIGHT, WHITE);
        return;
    }
    char progress[] = "00/00    00:00";
    pair(progress, p->track + 1);
    pair(progress + 3, p->count);
    pair(progress + 9, p->seconds / 60);
    pair(progress + 12, p->seconds % 60);
    label(10, 48, p->title, BODY, GFX_LEFT, WHITE);
    label(10, 71, progress, SMALL, GFX_LEFT, DIM);
    text_t status = p->state == OS_BROKEN ? TEXT_CARD_BROKEN : p->state == OS_PAUSED ?
                    TEXT_PAUSED : p->state == OS_STARTING ? TEXT_CARD_READ :
                    p->state == OS_PLAYING ? TEXT_CARD_PLAYING : TEXT_READY;
    label(230, 71, s3_text(status), SMALL, GFX_RIGHT, 0x67d5);
    label(120, 99, s3_text(TEXT_CARD_TRACKS), SMALL, GFX_CENTER, DIM);
    label(230, 126, s3_text(p->state == OS_PLAYING || p->state == OS_STARTING ?
                            TEXT_PAUSE : TEXT_CARD_PLAY), SMALL, GFX_RIGHT, WHITE);
}

static bool music_key(desktop_t *d, unsigned key)
{
    if (key == S3_KEY_ESC || key == GO_HOME) {
        s3_play_cancel_scan();
        d->music = false;
        if (key == GO_HOME)
            d->view = HOME;
    } else if (key == S3_KEY_TAB) {
        s3_play_stop();
        d->music = false;
        s3_voice_open();
    } else if (key == ' ') {
        s3_play_stop();
    } else if (key == 'r' || key == 'R') {
        s3_play_scan();
    } else if (!s3_play->count) {
        return false;
    } else if (key == S3_KEY_ENTER) {
        s3_play_pause(s3_play->state == OS_PLAYING || s3_play->state == OS_STARTING);
    } else if (key == S3_KEY_LEFT || key == S3_KEY_RIGHT) {
        s3_play_move(key == S3_KEY_RIGHT ? 1 : -1);
    } else if (key == S3_KEY_UP || key == S3_KEY_DOWN) {
        uint32_t t = s3_play->seconds;
        s3_play_seek(key == S3_KEY_UP ? t + 10 : t > 10 ? t - 10 : 0);
    } else {
        return false;
    }
    return true;
}

static void voice_view(void)
{
    const voice_t *v = s3_voice();
    static const text_t status[] = {
        [VOICE_SCAN] = TEXT_CARD_READ, [VOICE_READY] = TEXT_CARD_LIMIT,
        [VOICE_STARTING] = TEXT_CARD_WARMING, [VOICE_RECORDING] = TEXT_CARD_RECORDING,
        [VOICE_PLAY] = TEXT_CARD_PLAYING, [VOICE_PAUSED] = TEXT_PAUSED,
        [VOICE_CARD_ERROR] = TEXT_CARD_ERROR, [VOICE_AUDIO_ERROR] = TEXT_CARD_AUDIO_ERROR,
        [VOICE_FORMAT_ERROR] = TEXT_CARD_BAD_WAV, [VOICE_FULL] = TEXT_FULL,
        [VOICE_MUTED] = TEXT_CARD_MUTED,
    };
    bool play = v->state == VOICE_PLAY || v->state == VOICE_PAUSED;
    bool mic = s3_voice_capture();
    label(10, 19, s3_text(TEXT_CARD_VOICE), BODY, GFX_LEFT, WHITE);
    label(230, 18, s3_text(mic ? TEXT_CARD_DISCARD : play ? TEXT_CARD_STOP : TEXT_BACK),
          SMALL, GFX_RIGHT, DIM);
    if (!mic && !play)
        label(122, 18, "Tab  MP3", SMALL, GFX_CENTER, DIM);
    if (mic || play) {
        char time[] = "00:00";
        pair(time, v->seconds / 60);
        pair(time + 3, v->seconds % 60);
        label(120, 71, time, &gfx_font_clock_44, GFX_CENTER, mic ? 0xfaca : 0x67d5);
    } else {
        const char *name = v->state == VOICE_READY && v->number ? v->path + 1 : "microSD";
        label(120, 61, name, BODY, GFX_CENTER, WHITE);
    }
    label(120, 94, s3_text(status[v->state]), BODY, GFX_CENTER, DIM);
    if (v->state == VOICE_READY) {
        label(10, 125, s3_text(TEXT_CARD_RECORD), SMALL, GFX_LEFT, WHITE);
        if (v->number)
            label(230, 125, s3_text(TEXT_CARD_PLAY), SMALL, GFX_RIGHT, WHITE);
    } else if (v->state != VOICE_STARTING && v->state != VOICE_SCAN) {
        text_t action = v->state == VOICE_PLAY ? TEXT_PAUSE :
                        v->state == VOICE_PAUSED ? TEXT_CARD_RESUME :
                        mic ? TEXT_CARD_SAVE : TEXT_AGAIN;
        label(120, 125, s3_text(action), SMALL, GFX_CENTER, WHITE);
    }
}

static unsigned transfer_fit(const char *p)
{
    return gfx_text_fit(BODY, p, strlen(p), 0, 192);
}

static void transfer_view(const desktop_t *d)
{
    const s3_transfer_view_t *v = s3_transfer();
    bool confirm = v->state == LINK_CONFIRM;
    bool active = confirm || v->state == LINK_BUSY;
    label(10, 19, "USB", BODY, GFX_LEFT, WHITE);
    label(230, 18, s3_text(active ? TEXT_CARD_USB_CANCEL : TEXT_BACK), SMALL, GFX_RIGHT, DIM);
    if (v->state == LINK_LISTEN || v->state == LINK_ERROR) {
        static const text_t errors[] = {
            TEXT_CARD_USB_WAIT, TEXT_CARD_USB_FRAME, TEXT_CARD_USB_DECLINED, TEXT_CARD_USB_TIMEOUT,
            TEXT_CARD_USB_PATH, TEXT_CARD_USB_IO, TEXT_CARD_USB_EXISTS, TEXT_CARD_USB_HASH,
            TEXT_CARD_CHANGED, TEXT_CARD_OUT_USB_OFF, TEXT_CARD_OUT_RESERVED_SHORT, TEXT_FULL,
            TEXT_CARD_CHANGED, TEXT_CARD_OUT_UNLISTED_SHORT,
        };
        label(120, 73, s3_text(errors[v->error]), BODY, GFX_CENTER, v->error ? 0xfaca : WHITE);
        return;
    }
    text_t op = v->op == LINK_APP ? TEXT_CARD_USB_APP :
                v->op == LINK_GET ? TEXT_CARD_USB_GET : TEXT_CARD_USB_PUT;
    label(109, 18, s3_text(op), SMALL, GFX_CENTER, WHITE);
    const char *path = v->name + d->row;
    unsigned n = transfer_fit(path);
    gfx_style_t style = {BODY, GFX_CENTER, 0, {WHITE, 255}};
    gfx_text(&screen, 120, 42, path, n, &style);
    if (d->row)
        label(12, 42, "<", BODY, GFX_LEFT, DIM);
    if (path[n])
        label(228, 42, ">", BODY, GFX_RIGHT, DIM);
    if (confirm && v->outside) {
        label(120, 60, s3_text(TEXT_CARD_OUT_USB), SMALL, GFX_CENTER, 0xfaca);
    } else if (!confirm || v->op != LINK_GET) {
        char size[14];
        char *p = size + sizeof size - 3;
        memcpy(p, " B", 3);
        uint32_t value = v->size;
        do {
            *--p = '0' + value % 10;
            value /= 10;
        } while (value);
        label(120, 60, p, SMALL, GFX_CENTER, DIM);
    }
    if (confirm) {
        label(120, 101, v->code, &gfx_font_clock_44, GFX_CENTER, 0x67d5);
        label(120, 127, s3_text(TEXT_CARD_USB_ACCEPT), SMALL, GFX_CENTER, WHITE);
    } else if (active) {
        char percent[] = "000%";
        pair(percent + 1, v->percent);
        percent[0] += v->percent / 100;
        label(120, 99, percent + (v->percent < 100) + (v->percent < 10), BODY, GFX_CENTER, DIM);
    } else {
        label(120, 99, s3_text(TEXT_CARD_USB_DONE), BODY, GFX_CENTER, 0x67d5);
    }
}

static bool transfer_key(desktop_t *d, int key)
{
    const s3_transfer_view_t *v = s3_transfer();
    if (key == GO_HOME) {
        s3_transfer_close();
        d->card = CARD_CLOSED;
        d->view = HOME;
    } else if (key == S3_KEY_ESC) {
        if (v->state == LINK_CONFIRM || v->state == LINK_BUSY)
            s3_transfer_cancel();
        else
            s3_transfer_close();
    } else if (key == S3_KEY_ENTER) {
        return s3_transfer_allow(d->now / 1000);
    } else if (key == S3_KEY_RIGHT) {
        unsigned n = transfer_fit(v->name + d->row);
        if (!v->name[d->row + n])
            return false;
        d->row += n;
    } else if (key == S3_KEY_LEFT && d->row) {
        unsigned previous = 0;
        for (unsigned pos = 0; pos < d->row;) {
            previous = pos;
            pos += transfer_fit(v->name + pos);
        }
        d->row = previous;
    } else {
        return false;
    }
    return true;
}

/* At most 16 bytes with the zero. */
static void dotted(char *out, uint32_t address)
{
    for (int shift = 24; shift >= 0; shift -= 8) {
        unsigned part = address >> shift & 255;
        if (part > 99)
            *out++ = (char)('0' + part / 100);
        if (part > 9)
            *out++ = (char)('0' + part / 10 % 10);
        *out++ = (char)('0' + part % 10);
        *out++ = shift ? '.' : 0;
    }
}

static void portal_view(void)
{
    const s3_portal_view_t *p = s3_portal();
    label(10, 19, s3_home_portal(), BODY, GFX_LEFT, WHITE);
    label(230, 18, s3_text(p->state == USB_FAILED ? TEXT_BACK : TEXT_CARD_NET_KEYS), SMALL, GFX_RIGHT, DIM);
    if (p->state != USB_LISTEN) {
        label(120, 74, s3_text(p->state == USB_FAILED ? TEXT_CARD_NET_FAILED :
                              p->wifi ? TEXT_CARD_AIR_WAIT : TEXT_CARD_USB_WAIT),
              BODY, GFX_CENTER, DIM);
        return;
    }
    char address[24] = "http://192.168.77.1";
    if (p->wifi)
        dotted(address + 7, p->address);
    label(120, 46, address, BODY, GFX_CENTER, WHITE);
    label(120, 92, p->code, &gfx_font_clock_44, GFX_CENTER, 0x67d5);
    label(10, 124, s3_text(p->paired ? TEXT_CARD_NET_PAIRED : TEXT_CARD_NET_PAIR),
          SMALL, GFX_LEFT, DIM);
    label(230, 124, p->host, SMALL, GFX_RIGHT, DIM);
}

static void card_view(const desktop_t *d)
{
    static const text_t status[] = {
        [CARD_CHOOSE] = TEXT_CHANGE, [CARD_BUSY] = TEXT_CARD_READ,
        [CARD_UNAVAILABLE] = TEXT_CARD_ERROR, [CARD_FORMAT] = TEXT_CARD_FORMAT,
        [CARD_STORAGE] = TEXT_CARD_STORAGE, [CARD_NO_UPDATE] = TEXT_CARD_ABSENT,
        [CARD_REJECTED] = TEXT_CARD_INVALID, [CARD_SIGNED] = TEXT_CARD_SIGNED,
        [CARD_NO_NATIVE] = TEXT_CARD_NO_NATIVE, [CARD_APPROVE] = TEXT_CARD_SIGNED,
        [CARD_STAGED] = TEXT_CARD_STAGED, [CARD_POWER] = TEXT_CARD_POWER,
    };
    label(10, 19, "microSD", BODY, GFX_LEFT, WHITE);
    label(230, 18, s3_text(TEXT_BACK), SMALL, GFX_RIGHT, DIM);
    gfx_rect(&screen, 4, 38, 232, 32, (gfx_ink_t){0x198b, 255});
    const char *name = d->package == S3_CARD_NATIVE ? "SUMIOS.S3U" : "SUMIOS.UPD";
    bool version = d->card == CARD_SIGNED || d->card == CARD_APPROVE || d->card == CARD_STAGED;
    label(120, 59, version ? d->checked : name,
          version && strlen(d->checked) > 18 ? SMALL : BODY, GFX_CENTER, WHITE);
    if (d->card != CARD_BUSY) {
        label(122, 18, "U USB  P Portal", SMALL, GFX_CENTER, DIM);
        label(14, 59, "<", BODY, GFX_LEFT, WHITE);
        label(226, 59, ">", BODY, GFX_RIGHT, WHITE);
        if (d->card != CARD_STAGED)
            label(120, 124, s3_text(d->card == CARD_APPROVE ? TEXT_CARD_INSTALL : TEXT_CARD_CHECK),
                  SMALL, GFX_CENTER, WHITE);
    } else if (d->package == S3_CARD_NATIVE) {
        gfx_rect(&screen, 20, 111, 200, 4, (gfx_ink_t){0x3186, 255});
        gfx_rect(&screen, 20, 111, 10 * d->progress, 4, (gfx_ink_t){0x2f94, 255});
    }
    label(120, 93, s3_text(d->installing ? TEXT_CARD_WRITING : status[d->card]),
          SMALL, GFX_CENTER, DIM);
}

/* Esc ends the Portal, and G0 lets it go on behind the shell and the apps.
 * Its page is then back from Settings, Portal, or with System, C. */
static bool portal_key(desktop_t *d, int key)
{
    if (key != S3_KEY_ESC && key != GO_HOME)
        return false;
    d->portal = false;
    if (key == S3_KEY_ESC || s3_portal()->state == USB_FAILED)
        s3_portal_close();
    if (key == GO_HOME) {
        d->card = CARD_CLOSED;
        d->view = HOME;
    }
    return true;
}

bool s3_portal_turn(desktop_t *d, uint32_t now)
{
    /* The app, the page before it and the list of what apps may contact point
     * into packages. */
    bool changed = s3_portal_step(now, d->battery, d->view >= APPS);
    if (!d->portal && s3_portal()->state == USB_FAILED)
        s3_portal_close(); /* Its page is not there to say so. */
    d->portal &= !s3_portal()->ended; /* The one over Wi-Fi says it in Settings. */
    if (changed && d->view < APPS) {
        s3_home_changed();
        s3_reselect(d);
    }
    return changed;
}

/* The app asked for something that the Portal has. */
static void deny(desktop_t *d)
{
    if (s3_app_denied() && !d->told)
        d->denied = true;
}

static bool card_key(desktop_t *d, int key)
{
    if (key == S3_KEY_ESC || key == GO_HOME) {
        d->card = CARD_CLOSED;
        d->installing = false;
        if (key == GO_HOME)
            d->view = HOME;
    } else if (d->card == CARD_BUSY) {
        return false;
    } else if (key == 'p' || key == 'P') {
        s3_portal_open();
        d->portal = s3_portal()->state != USB_OFF;
    } else if (key == 'u' || key == 'U') {
        d->row = 0;
        s3_transfer_open(d->now / 1000);
    } else if (key == S3_KEY_LEFT || key == S3_KEY_RIGHT) {
        enum { ITEMS = S3_CARD_ITEMS };
        d->package = (d->package + (key == S3_KEY_LEFT ? ITEMS - 1 : 1)) % ITEMS;
        d->card = CARD_CHOOSE;
    } else if (d->card == CARD_APPROVE && (key == 'i' || key == 'I')) {
        d->installing = d->battery >= 20;
        d->card = d->installing ? CARD_BUSY : CARD_POWER;
    } else if (key == S3_KEY_ENTER && d->card != CARD_STAGED) {
        d->card = CARD_BUSY;
    } else {
        return false;
    }
    return true;
}
#endif

/* Whether the view is an open app. */
static bool running(unsigned view)
{
#ifdef S3_LIBRARY
    return view == APPS;
#else
    return view == QR;
#endif
}

/* The sensor wakes when the open app first asks for it. */
static void sense(desktop_t *d)
{
    if (s3_app_tilted() && d->motion <= MOTION_IDLE)
        d->motion = MOTION_LOADING;
}

/* The small launcher's layer, in the shell's frame where there is a page. */
static void prepare_launcher(const desktop_t *d, int offset, const char *storage, int battery)
{
#ifdef S3_BOOT_APPS
    s3_home_frame_t *frame = s3_home_frame();
    if (!frame) /* A service has not given the page back yet. */
        return;
    uint8_t *packed = frame->white;
#else
    uint8_t *packed = (uint8_t *)pixels;
#endif
    gfx_surface_t layer;
    gfx_surface_init(&layer, packed, GFX_W, GFX_H, GFX_WHITE4);
    s3_launcher_layer(&layer, d->selection, offset, storage, battery);
    prepared.layer = packed;
    prepared.kind = SHOWS_VIEW;
}

#ifdef S3_BOOT_APPS
/* Whether the view is System's own page. */
static bool system_page(const desktop_t *d)
{
#ifdef S3_CARD
    if (d->music || s3_voice()->state != VOICE_CLOSED || d->portal ||
        s3_transfer()->state != LINK_CLOSED || d->card != CARD_CLOSED)
        return false;
#endif
    return d->view == SYSTEM && !d->settings && d->motion < MOTION_LOADING &&
           !d->setting_time && !d->crash;
}
#endif

/* Draws the prepared view on `screen`, the whole frame or a window of it. It
 * may only read state, as it runs once a window. Paths would be rounded
 * differently at a window's edge, so none are drawn here. */
static void view(const desktop_t *d)
{
#ifdef S3_CARD
    if (d->audio_error != AUDIO_OK) {
        gfx_clear(&screen, 0);
        label(120, 67, s3_text(d->audio_error == AUDIO_MUTED ? TEXT_CARD_MUTED :
                              TEXT_CARD_AUDIO_ERROR), BODY, GFX_CENTER, WHITE);
        label(120, 111, s3_text(TEXT_BACK), SMALL, GFX_CENTER, DIM);
        return;
    }
    if (d->denied) {
        gfx_clear(&screen, 0);
        label(120, 56, s3_home_portal(), BODY, GFX_CENTER, WHITE);
        label(120, 78, s3_text(s3_home_end_first()), SMALL, GFX_CENTER, WHITE);
        label(120, 111, s3_text(TEXT_BACK), SMALL, GFX_CENTER, DIM);
        return;
    }
#endif
    if (d->stopped) {
        gfx_clear(&screen, 0);
#ifdef S3_BOOT_APPS
        label(120, 56, prepared.name, BODY, GFX_CENTER, WHITE);
        label(120, 78, s3_text(d->stopped_app[0] ? TEXT_CARD_STOPPED : TEXT_CARD_RESTARTED), SMALL,
              GFX_CENTER, WHITE);
#else /* The rescue, after the loader has counted. */
        label(120, 56, "SumiOS", BODY, GFX_CENTER, WHITE);
        label(120, 78, s3_text(TEXT_STOPPED_OFTEN), SMALL, GFX_CENTER, WHITE);
#endif
        label(120, 111, s3_text(TEXT_BACK), SMALL, GFX_CENTER, DIM);
        return;
    }
    if (d->view == HOME) {
        s3_launcher_expand(&screen, prepared.layer);
#if defined(S3_BOOT_APPS) && !defined(S3_RECOVERY)
        status_time(d);
#endif
        return;
    }
    if (d->view == COUNTDOWN || d->view == PAD) {
        s3_tool_draw(&screen, d->view);
        return;
    }
#ifdef S3_LIBRARY
    if (d->view == ASKING) {
        s3_consent_draw(&screen);
        return;
    }
    if (d->view == ALLOWING) {
        s3_sideload_draw(&screen);
        return;
    }
    if (d->view == OPENING) {
        gfx_clear(&screen, 0);
        label(120, 56, prepared.name, BODY, GFX_CENTER, WHITE);
        label(120, 78, s3_text(TEXT_CARD_OPENING), SMALL, GFX_CENTER, WHITE);
        label(120, 111, s3_text(TEXT_CARD_USB_CANCEL), SMALL, GFX_CENTER, DIM);
        return;
    }
#endif
    gfx_clear(&screen, 0);
#ifdef S3_CARD
    if (d->music) {
        music_view();
        return;
    }
    if (s3_voice()->state != VOICE_CLOSED) {
        voice_view();
        return;
    }
    if (d->portal) {
        portal_view();
        return;
    }
    if (s3_transfer()->state != LINK_CLOSED) {
        transfer_view(d);
        return;
    }
    if (d->card != CARD_CLOSED) {
        card_view(d);
        return;
    }
#endif
#ifdef S3_BOOT_APPS
    if (d->setting_time) {
        time_view(d);
        return;
    }
    if (d->crash) {
        crash_view();
        return;
    }
#endif
    if (d->view == SYSTEM && d->settings) {
        settings(d);
        return;
    }
    if (d->view == SYSTEM && d->motion >= MOTION_LOADING) {
        label(10, 19, s3_text(TEXT_MOTION), BODY, GFX_LEFT, WHITE);
        label(230, 18, s3_text(TEXT_BACK), SMALL, GFX_RIGHT, DIM);
        if (d->motion == MOTION_READING) {
            axis(50, "X", d->tilt.x);
            axis(78, "Y", d->tilt.y);
            axis(106, "Z", d->tilt.z);
        } else {
            label(120, 76, s3_text(d->motion == MOTION_FAILED ? TEXT_NO_SENSOR : TEXT_STARTING),
                  BODY, GFX_CENTER, DIM);
        }
        return;
    }
    label(10, 19, s3_text(d->view == SYSTEM ? TEXT_SYSTEM : TEXT_STOPWATCH), BODY, GFX_LEFT, WHITE);
    label(230, 18, s3_text(TEXT_BACK), SMALL, GFX_RIGHT, DIM);
    if (d->view == SYSTEM) {
#ifdef S3_BOOT_APPS
#ifdef S3_CARD
        if (d->motion == MOTION_IDLE)
            label(117, 18, s3_text(TEXT_CARD_CLOCK_MIC), SMALL, GFX_CENTER, DIM);
        else
#endif
            label(120, 18, s3_text(TEXT_OPEN_TIME), SMALL, GFX_CENTER, DIM);
#endif
        row(44, "ESP32-S3", d->mhz == 240 ? "240 MHz" : d->mhz == 160 ? "160 MHz" :
                           d->mhz == 80 ? "80 MHz" : "40 MHz");
#ifdef S3_BOOT_APPS
        if (prepared.name)
            row(66, s3_text(TEXT_CARD_LAST_ERROR), prepared.name);
        else
#endif
        row(66, s3_text(TEXT_DISPLAY), "240 x 135");
        row(88, s3_text(TEXT_PANEL), d->panel ? "OK" : s3_text(TEXT_UNAVAILABLE));
        row(110, s3_text(TEXT_KEYBOARD_DEVICE), s3_text(d->keyboard ? TEXT_READY : TEXT_OFFLINE));
        if (d->motion == MOTION_IDLE)
            label(230, 130, s3_text(TEXT_OPEN_MOTION), SMALL, GFX_RIGHT, DIM);
        label(10, 130, s3_text(TEXT_OPEN_SETTINGS), SMALL, GFX_LEFT, DIM);
#ifdef S3_CARD
        if (d->motion != MOTION_OFF)
            label(s3_portal_on() ? 122 : 116, 130, s3_portal_on() ? "C  Portal" : s3_text(TEXT_OPEN_CARD), SMALL, GFX_CENTER,
                  s3_portal_on() ? 0x67d5 : DIM);
#endif
    } else {
        char time[] = "00:00:0";
        pair(time, d->elapsed / 60000);
        pair(time + 3, d->elapsed / 1000 % 60);
        time[6] += d->elapsed / 100 % 10;
        label(120, 83, time, &gfx_font_clock_44, GFX_CENTER, d->running ? 0x67d5 : WHITE);
        label(10, 126, s3_text(TEXT_RESET), SMALL, GFX_LEFT, DIM);
        label(230, 126, s3_text(d->running ? TEXT_PAUSE : TEXT_START), SMALL, GFX_RIGHT, WHITE);
    }
}

#ifdef HOST
unsigned s3_renders; /* For the test: a picture is rendered once. */
#endif

static void prepare(desktop_t *d, int offset)
{
#ifdef HOST
    ++s3_renders;
#endif
    bool app = running(d->view);
    d->next_draw = INT64_MAX;
    prepared.kind = SHOWS_VIEW;
    prepared.name = NULL;
#ifdef S3_CARD
#ifdef S3_BOOT_APPS
    if (s3_lock_view(d->now).shows != S3_LOCK_AWAY) {
        s3_wall_update(d->now);
        s3_home_quiet_facts(d);
        d->next_draw = s3_lock_prepare(d);
        prepared.kind = SHOWS_LOCK;
        return;
    }
#endif
    if (d->audio_error != AUDIO_OK)
        return;
    /* Beside an app, a view of the system has its memory only while the
     * Portal runs (`window` in tools/ram). */
    if (app && !s3_portal_on())
        d->denied = false;
    if (d->denied)
        return;
#endif
    if (d->stopped) {
#ifdef S3_BOOT_APPS
        prepared.name = s3_home_name(d->stopped_app);
#endif
        return;
    }
#ifdef S3_LIBRARY
    if (d->view == OPENING) {
        int64_t words = d->since + (s3_app_changing() ? SILENT_CHANGE : SILENT);
        prepared.name = s3_app_waiting();
        if (!prepared.name || d->now < words) {
            prepared.kind = SHOWS_NOTHING;
            d->next_draw = words;
        }
        return;
    }
#endif
#ifdef S3_BOOT_APPS
    s3_wall_update(d->now);
    if (d->view == HOME && d->shell) {
        prepared.kind = SHOWS_NOTHING; /* Until the scene is there. */
        s3_home_render(d);
        return;
    }
#endif
    if (app) {
        gfx_surface_init(&screen, pixels, GFX_W, BUFFER_ROWS, GFX_RGB565);
        d->next_draw = s3_app_draw(&screen, d->now,
                                   d->motion == MOTION_READING ? &d->tilt : NULL);
        sense(d);
        prepared.kind = SHOWS_APP;
#ifdef S3_CARD
        deny(d);
        if (d->denied)
            d->next_draw = d->now;
#endif
        return;
    }
    if (d->view == HOME) {
        prepared.kind = SHOWS_NOTHING;
#ifdef S3_RECOVERY
        prepare_launcher(d, offset, "Rescue RAM", -1);
#else
        enum s3_storage storage = s3_storage();
        prepare_launcher(d, offset, storage == S3_FAILED ? s3_text(TEXT_RAM_ONLY) :
                         d->lost ? s3_text(TEXT_UNSAVED) : storage == S3_FLASH ? "Flash" :
                         storage == S3_PENDING ? s3_text(TEXT_SAVING) : "RAM", d->battery);
#ifdef S3_BOOT_APPS
        /* Without the page the panel keeps its picture. Try again. */
        d->next_draw = prepared.kind == SHOWS_NOTHING ? d->now + 100000 : status_due(d);
#endif
#endif
        return;
    }
#ifdef S3_LIBRARY
    if (d->view == ASKING && s3_consent_render(d))
        return;
    if (d->view == ALLOWING && s3_sideload_render(d))
        return;
    if (d->view == FILLING) {
        s3_account_render(d);
        return;
    }
#endif
#ifdef S3_BOOT_APPS
    /* The library may take the page back and read its shelf again. */
    s3_crash_t crash;
    if (system_page(d) && s3_crash_last(&crash)) {
        memcpy(prepared.app, crash.app, sizeof prepared.app);
        prepared.name = s3_home_name(prepared.app);
    }
#endif
}

void render(desktop_t *d, int offset)
{
    prepare(d, offset);
#ifdef S3_BOOT_APPS
    s3_notify_look(d);
    if (d->now >= d->layout_until)
        d->layout_until = 0;
    else if (d->layout_until < d->next_draw)
        d->next_draw = d->layout_until;
    if (d->now < d->banner.until && d->banner.until < d->next_draw)
        d->next_draw = d->banner.until;
#endif
}

void s3_prepare_scene(const gfx_scene_t *scene)
{
    prepared.scene = scene;
    prepared.kind = scene ? SHOWS_SCENE : SHOWS_NOTHING;
}

unsigned s3_strip_piece(void)
{
    return prepared.kind == SHOWS_NOTHING ? 0 :
           prepared.kind == SHOWS_VIEW || prepared.kind == SHOWS_LOCK ? WINDOW_COLUMNS : 8;
}

bool s3_plain(const desktop_t *d)
{
#ifdef S3_BOOT_APPS
    if (d->layout_until || d->now < d->banner.until)
        return false;
#else
    (void)d;
#endif
    return prepared.kind == SHOWS_APP;
}

/* A 240 x 135 surface on the window's memory: every pixel of the columns from
 * `x` lands there, and the clip keeps the others out. */
static void window_at(unsigned x, unsigned columns)
{
    gfx_surface_init(&screen, window, GFX_W, GFX_H, GFX_RGB565);
    screen.stride = (uint16_t)(columns * sizeof *window);
    screen.pixels = (void *)((uintptr_t)window - x * sizeof *window);
    screen.clip = (gfx_rect_t){(int16_t)x, 0, (int16_t)columns, GFX_H};
}

#if defined S3_BOOT_APPS && defined S3_CARD
/* The lock is made of the shell's parts, which draw levels of white. Shown
 * too rarely for a place in internal RAM, unlike what calls it. */
static __attribute__((noinline)) void lock_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *out)
{
    gfx_surface_t s;
    uint8_t *levels = (uint8_t *)window;
    gfx_surface_init(&s, levels, GFX_W, GFX_H, GFX_WHITE4);
    s.stride = (uint16_t)(columns / 2);
    s.pixels = (void *)((uintptr_t)levels - x / 2);
    s.clip = (gfx_rect_t){(int16_t)x, 0, (int16_t)columns, GFX_H};
    s3_lock_draw(&s, d);
    uint16_t grey[16];
    for (unsigned i = 0; i < 16; ++i)
        grey[i] = gfx_grey(i);
    for (unsigned i = 0; i < columns; ++i, out += GFX_ROWS) {
        for (unsigned y = 0; y < GFX_H; ++y)
            out[y] = grey[levels[(y * columns + i) / 2] >> (i & 1) * 4 & 15];
        for (unsigned y = GFX_H; y < GFX_ROWS; ++y)
            out[y] = 0;
    }
}
#endif

#ifndef S3_BOOT_APPS
static
#endif
void s3_bare_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *out)
{
#ifdef HOST
    assert(prepared.kind != SHOWS_NOTHING);
#endif
    static const gfx_app_layer_t layer = {.rgb565 = pixels};
    static const gfx_scene_t app = {.app = &layer};
    if (prepared.kind == SHOWS_SCENE) {
        gfx_stream(prepared.scene, (int)x, (int)columns, out);
    } else if (prepared.kind == SHOWS_APP) {
        gfx_stream(&app, (int)x, (int)columns, out);
    } else if (prepared.kind == SHOWS_VIEW) {
        window_at(x, columns);
        view(d);
        /* The window has rows, the strip columns. The row after the last
         * one is off the glass. */
        for (unsigned i = 0; i < columns; ++i, out += GFX_ROWS) {
            const uint16_t *in = window + i;
            for (unsigned y = 0; y < GFX_H; ++y, in += columns)
                out[y] = *in;
            for (unsigned y = GFX_H; y < GFX_ROWS; ++y)
                out[y] = 0;
        }
        out -= columns * GFX_ROWS;
    }
#if defined S3_BOOT_APPS && defined S3_CARD
    if (prepared.kind == SHOWS_LOCK)
        lock_strip(d, x, columns, out);
#endif
}

void s3_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *out)
{
    s3_bare_strip(d, x, columns, out);
#if defined S3_BOOT_APPS && defined S3_CARD
    if (s3_locked())
        return; /* Nothing lies over the lock. */
#endif
#ifdef S3_BOOT_APPS
    s3_banner_strip(d, x, columns, out);
    if (d->layout_until)
        s3_badge(d->cyrillic ? "РУС" : "LAT", x, columns, out);
#endif
}

#ifdef S3_BOOT_APPS
bool s3_shows_frame(void)
{
    return prepared.kind == SHOWS_APP;
}

bool s3_private(const desktop_t *d)
{
#ifdef S3_CARD
    if (d->portal || s3_transfer()->state == LINK_CONFIRM)
        return true;
    /* The lock, and the same screen where Settings asks for a PIN. */
    if (s3_locked() || s3_lock_view(d->now).shows != S3_LOCK_AWAY)
        return true;
#endif
    if (d->view == FILLING || !strcmp(s3_app_id(), "passwords") ||
        (d->view == HOME && d->shell && s3_home_secret()))
        return true;
    if (strcmp(s3_app_id(), "vpn"))
        return false;
    os_vpn_status_t vpn; /* Whoever opens its address can add a device to the account. */
    os_vpn_status(&vpn);
    return vpn.state == OS_VPN_LOGIN;
}
#endif

void s3_whole(const desktop_t *d)
{
    if (prepared.kind != SHOWS_VIEW) /* An app is on `pixels` already. */
        return;
    gfx_surface_init(&screen, pixels, GFX_W, GFX_H, GFX_RGB565);
    view(d);
}

static uint32_t crc_pixel(uint32_t crc, uint16_t pixel)
{
    crc ^= pixel;
    for (unsigned i = 0; i < 16; ++i)
        crc = (crc >> 1) ^ (crc & 1 ? 0xedb88320u : 0);
    return crc;
}

uint32_t s3_picture_crc(const desktop_t *d, uint16_t *strip)
{
    uint32_t crc = ~0u;
    for (unsigned x = 0; x < GFX_W; x += WINDOW_COLUMNS) {
        s3_strip(d, x, WINDOW_COLUMNS, strip);
        for (unsigned i = 0; i < WINDOW_COLUMNS; ++i)
            for (unsigned y = 0; y < GFX_H; ++y)
                crc = crc_pixel(crc, strip[i * GFX_ROWS + y]);
    }
    return ~crc;
}

uint32_t s3_frame_crc(const uint16_t *frame)
{
    uint32_t crc = ~0u;
    for (unsigned x = 0; x < GFX_W; ++x)
        for (unsigned y = 0; y < GFX_H; ++y)
            crc = crc_pixel(crc, frame[y * GFX_W + x]);
    return ~crc;
}

bool dispatch(desktop_t *d, int key)
{
    return key > 0 && key <= UINT16_MAX &&
           dispatch_event(d, &(os_key_t){.code = (uint16_t)key, .kind = OS_PRESS});
}

/* The app draws the whole frame or a part of it, on black. */
static void s3_launch_frame(void)
{
    gfx_surface_init(&screen, pixels, GFX_W, BUFFER_ROWS, GFX_RGB565);
    gfx_clear(&screen, 0);
}

#ifdef S3_LIBRARY
bool s3_launched(desktop_t *d, int answer)
{
    if (answer == S3_APPS_WAIT) {
        if (d->view != OPENING)
            d->since = d->now;
        d->view = OPENING;
        return true;
    }
    if (answer == S3_APPS_READY) {
        /* A key held on the page before belongs to that page. */
        d->held = d->view != HOME;
        s3_launch_frame();
        d->view = APPS;
#ifdef S3_CARD
        d->told = false;
        deny(d);
#endif
        return true;
    }
    s3_reselect(d); /* Trying may have changed the list. */
    if (answer == S3_APP_ASKS || answer == S3_APP_ALLOWS) {
        d->view = answer == S3_APP_ASKS ? ASKING : ALLOWING;
        return true;
    }
    d->view = HOME;
    d->lost |= s3_app_lost(); /* By the table before a change that failed. */
    d->refused = answer;
    if (d->shell)
        s3_home_refuse(d);
#ifdef S3_CARD
    else if (answer == S3_APPS_PORTAL)
        return d->denied = true;
#endif
    return false;
}

bool s3_launch_step(desktop_t *d)
{
    if (d->view == APPS && s3_app_changes()) {
        /* os_become. No call of the app is running here, and a picture that
         * it drew in the same call is on the panel. */
        if (d->motion != MOTION_OFF)
            d->motion = MOTION_IDLE;
        s3_launched(d, s3_app_change(d->now));
        if (d->view == HOME)
            s3_open_forget();
        return true; /* Also for a wait, which has its time to say so. */
    }
    if (d->view != OPENING)
        return false;
    int answer = s3_app_opening(d->now);
    s3_launched(d, answer);
    if (d->view == HOME)
        s3_open_forget();
    return answer != S3_APPS_WAIT;
}
#endif

bool s3_launch(desktop_t *d)
{
    unsigned view = d->selection;
#if defined S3_BOOT_APPS && defined S3_CARD
    s3_lock_names();
#endif
#ifdef S3_LIBRARY
    if (view >= APPS) {
        bool shown = s3_launched(d, s3_app_open((int)(view - APPS), d->now));
        return d->view == ALLOWING ? s3_sideload_answers(d) : shown;
    }
#else
    if (view == QR && s3_app_open(0, d->now))
        return false;
#endif
    if (running(view))
        s3_launch_frame();
    d->view = view;
    return true;
}

static bool take(desktop_t *d, const os_key_t *event)
{
    int key = event->code;
    if (!key)
        return false;
#ifdef S3_CARD
    if (d->audio_error != AUDIO_OK) {
        if (event->kind != OS_PRESS)
            return false;
        d->audio_error = AUDIO_OK;
        return true;
    }
    if (d->denied) {
        if (event->kind != OS_PRESS)
            return false;
        d->denied = false;
        d->told = true;
        return true;
    }
#endif
    if (d->stopped) {
        if (event->kind != OS_PRESS)
            return false;
        d->stopped = false;
        return true;
    }
#ifdef S3_LIBRARY
    /* First, so that no key reaches home or an app meanwhile. */
    if (d->view == OPENING) {
        if (event->kind != OS_PRESS || (key != S3_KEY_ESC && key != GO_HOME))
            return false;
        if (key == S3_KEY_ESC && s3_app_change_back())
            return true; /* To the table that the owner was in. */
        s3_app_close();
        d->lost |= s3_app_lost();
        s3_reselect(d);
        d->view = HOME;
        return true;
    }
#endif
#ifdef S3_BOOT_APPS
    s3_wall_update(d->now);
    if (d->crash) {
        if (event->kind != OS_PRESS || (key != S3_KEY_ESC && key != GO_HOME))
            return false;
        d->crash = false;
        if (key == GO_HOME)
            d->view = HOME;
        return true;
    }
    if (d->setting_time && event->kind == OS_PRESS)
        return time_key(d, key);
    if (d->setting_time)
        return false;
    if (d->view == HOME && d->shell) {
        if (s3_home_key(d, *event))
            s3_launch(d);
        if (!d->shell)
            s3_reselect(d); /* The shell looks at the card. */
        return true;
    }
    if (d->view == HOME && event->kind == OS_PRESS && s3_notice()->expired) {
        s3_notice_ack();
        return true;
    }
    if (d->view == HOME && event->kind == OS_PRESS && (key == 'h' || key == 'H')) {
        s3_home_start(d, true);
        return true;
    }
#endif
#ifdef S3_LIBRARY
    if (d->view == ASKING)
        return s3_consent_key(d, event);
    if (d->view == FILLING)
        return s3_account_key(d, event);
    if (d->view == ALLOWING)
        return s3_sideload_key(d, event);
    if (running(d->view) && d->held) {
        if (event->kind != OS_PRESS)
            return false;
        d->held = false;
    }
#endif
    bool app = running(d->view);
    const os_tilt_t *sample = d->motion == MOTION_READING ? &d->tilt : NULL;
    if (app && key != GO_HOME) {
#ifdef S3_CARD
        if (event->kind == OS_PRESS)
            d->told = false;
#endif
#ifdef S3_LIBRARY
        int over = s3_account_over(d, event);
        if (over != S3_ACCOUNT_PASS)
            return over == S3_ACCOUNT_DID;
#endif
        bool handled = s3_app_event(event, d->now, sample);
#ifdef S3_LIBRARY
        if (s3_open_asked(d) || s3_account_asked(d))
            return true;
#endif
        sense(d);
#ifdef S3_CARD
        deny(d);
#endif
        if (handled)
            return true;
    }
    if (event->kind == OS_RELEASE ||
        (event->kind == OS_REPEAT && (key == S3_KEY_ENTER || key == S3_KEY_ESC)))
        return false;
    if (d->view == SYSTEM && d->settings) {
        if (key == S3_KEY_UP || key == S3_KEY_DOWN)
            d->row = (d->row + (key == S3_KEY_UP ? PREF_COUNT - 1 : 1)) % PREF_COUNT;
        else if (key == S3_KEY_LEFT || key == S3_KEY_RIGHT || key == S3_KEY_ENTER)
            d->unsaved = !s3_adjust(d->row, key == S3_KEY_LEFT ? -1 : 1);
        else if (key == S3_KEY_ESC || key == GO_HOME) {
            d->settings = false;
            if (key == GO_HOME)
                d->view = HOME;
        } else
            return false;
        return true;
    }
#ifdef S3_CARD
    if (d->music)
        return event->kind == OS_PRESS && music_key(d, key);
    if (s3_voice()->state != VOICE_CLOSED) {
        if (event->kind != OS_PRESS)
            return false;
        if (key == S3_KEY_TAB && !s3_voice_capture() &&
            s3_voice()->state != VOICE_PLAY && s3_voice()->state != VOICE_PAUSED) {
            if (s3_portal_on()) {
                d->denied = true; /* No music beside it. */
                return true;
            }
            s3_voice_close();
            d->music = true;
            s3_play_scan();
            return true;
        }
        if (key != GO_HOME)
            return s3_voice_key(key);
        s3_voice_close();
        d->view = HOME;
        return true;
    }
    if (d->portal)
        return event->kind == OS_PRESS && portal_key(d, key);
    if (s3_transfer()->state != LINK_CLOSED)
        return event->kind == OS_PRESS && transfer_key(d, key);
    if (d->card != CARD_CLOSED) {
        if ((key == 'i' || key == 'I' || key == 'p' || key == 'P') && event->kind != OS_PRESS)
            return false;
        return card_key(d, key);
    }
    if (d->view == SYSTEM && d->motion == MOTION_IDLE &&
        event->kind == OS_PRESS && (key == 'm' || key == 'M')) {
        d->music = s3_play->count != 0;
        if (!d->music)
            s3_voice_open();
        return true;
    }
    if (d->view == SYSTEM && d->motion == MOTION_IDLE && (key == 'c' || key == 'C')) {
        s3_play_stop();
        s3_files_release();
        d->card = CARD_CHOOSE;
        d->portal = s3_portal_on(); /* Then a card check and a transfer wait. */
        return true;
    }
#endif
#ifdef S3_BOOT_APPS
    s3_crash_t crash;
    if (d->view == SYSTEM && d->motion <= MOTION_IDLE && (key == 'e' || key == 'E') &&
        s3_crash_last(&crash)) {
        d->crash = true;
        return true;
    }
    if (d->view == SYSTEM && d->motion <= MOTION_IDLE && (key == 't' || key == 'T')) {
        d->setting_time = true;
        d->city = s3_preferences()->city;
        d->digit_count = 0;
        d->time_error = false;
        return true;
    }
#endif
    if (d->view == SYSTEM && d->motion <= MOTION_IDLE && (key == 's' || key == 'S')) {
        d->settings = true;
        d->row = 0;
        return true;
    }
    if (d->view == SYSTEM && d->motion != MOTION_OFF) {
        if (key == S3_KEY_ENTER && d->motion == MOTION_IDLE) {
            d->motion = MOTION_LOADING;
            return true;
        }
        if (key == S3_KEY_ESC && d->motion >= MOTION_LOADING) {
            d->motion = MOTION_IDLE;
            return true;
        }
        if (key == GO_HOME)
            d->motion = MOTION_IDLE;
    }
    if (key == S3_KEY_ESC || key == GO_HOME) {
#ifdef S3_LIBRARY
        if (app && key == S3_KEY_ESC && s3_open_back(d))
            return true;
#endif
        if (app) {
            s3_app_close();
#ifdef S3_BOOT_APPS
            d->lost = s3_app_lost();
#endif
            if (d->motion != MOTION_OFF)
                d->motion = MOTION_IDLE;
#ifdef S3_LIBRARY
            s3_reselect(d); /* Opening may have copied it, and moved others. */
#endif
        }
        d->view = HOME;
    } else if (key == S3_KEY_ENTER && d->view == HOME) {
        return s3_launch(d);
    } else if (d->view == COUNTDOWN || d->view == PAD)
        return s3_tool_key(d->view, key);
    else if (key == S3_KEY_ENTER && d->view == STOPWATCH)
        d->running = !d->running;
    else if ((key == 'r' || key == 'R') && d->view == STOPWATCH) {
        d->running = false;
        d->elapsed = 0;
    } else if (d->view == HOME && (key == S3_KEY_LEFT || key == S3_KEY_UP))
        s3_select(d, d->selection == COUNTDOWN ? last() : d->selection - 1);
    else if (d->view == HOME && (key == S3_KEY_RIGHT || key == S3_KEY_DOWN))
        s3_select(d, d->selection >= last() ? COUNTDOWN : d->selection + 1);
    else
        return false;
    return true;
}

#ifdef S3_BOOT_APPS
/* ---- In front of all that ---- */

static bool route(desktop_t *d, const os_key_t *event);
#endif

#if defined S3_BOOT_APPS && defined S3_CARD

void s3_leave(desktop_t *d)
{
    route(d, &(os_key_t){.code = GO_HOME, .kind = OS_PRESS});
}

static bool records(void)
{
    return s3_voice_capture() || s3_pcm_input();
}

bool s3_lock_waits(const desktop_t *d)
{
    unsigned link = s3_transfer()->state;
#ifdef S3_GUARD
    if (s3_home_storage_busy())
        return true;
#endif
    return records() || (link != LINK_CLOSED && link != LINK_LISTEN) ||
           d->card == CARD_BUSY || d->card == CARD_STAGED;
}

/* A card of the open app ends unseen while the lock is there, so it rings as
 * any other. The app hears of it when it draws again. */
void s3_lock_moved(desktop_t *d)
{
    const char *id = s3_app_id();
    if (s3_locked()) {
        d->layout_until = 0;
        s3_notice_focus(NULL);
        if (*id)
            s3_hid_close(); /* Nobody sees what it types, and a key that is down would repeat. */
        s3_open_locked();
        return;
    }
    if (!*id)
        return;
    s3_notice_focus(id);
    for (unsigned i = 0; i < S3_NOTICES; ++i)
        if (s3_notice_at(i)->expired && !strcmp(s3_notice_owner(i), id))
            s3_notice_dismiss(i);
}

/* Fn with L. */
static void lock_up(desktop_t *d)
{
    /* As G0, past anything that takes the first of them. */
    for (unsigned i = 0; i < 3 && records(); ++i)
        s3_leave(d);
    if (s3_lock_waits(d))
        s3_lock_later();
    else
        s3_lock_now(d->now);
    s3_lock_moved(d);
}

/* The keys of the volume, as the shell has them with Fn. */
static bool volume_key(desktop_t *d, const os_key_t *event)
{
    int key = event->code;
    int by = key == '-' || key == '_' ? -1 : key == '=' || key == '+' ? 1 : 0;
    bool mute = key == 'm' || key == 'M';
    if (!(event->held & OS_FN) || event->kind == OS_RELEASE || !(by || (mute && event->kind == OS_PRESS)))
        return false;
    s3_preferences_t p = *s3_preferences();
    if (mute) {
        uint8_t loud = d->loud ? d->loud : 5;
        d->loud = p.volume ? p.volume : loud;
        p.volume = p.volume ? 0 : loud;
        d->unsaved = !s3_preferences_apply(p);
    } else {
        d->unsaved = !s3_adjust(PREF_VOLUME, by);
    }
    s3_lock_swallow(event->code);
    s3_home_changed();
    return true;
}

/* 0 for a key that goes on, else what dispatch_event answers, plus one. */
static int lock_key(desktop_t *d, const os_key_t *event)
{
    int key = event->code;
    if (!key) /* No key means this, so nobody hears of it. */
        return s3_locked() ? 1 + false : 0;
    if (s3_locked() && event->kind == OS_PRESS) {
        if (key == GO_HOME) {
            s3_lock_now(d->now);
            return 1 + true;
        }
        if (key == S3_KEY_ENTER && s3_notice()->expired &&
            s3_lock_view(d->now).shows == S3_LOCK_CLOCK) {
            s3_lock_swallow(event->code);
            s3_notice_ack();
            s3_home_acked();
            return 1 + true;
        }
    }
    if (s3_locked() && volume_key(d, event))
        return 1 + true;
    if (key == GO_HOME) {
        s3_lock_drop(); /* Settings asked for a PIN. */
        return 0;
    }
    int answer = s3_lock_key(event, d->now);
    d->erase |= s3_lock_erases();
    return answer == S3_LOCK_PASS ? 0 : 1 + (answer == S3_LOCK_DID);
}
#endif

#ifdef S3_BOOT_APPS
/* Over an app, or a view that Settings opened, first as G0 does. The small
 * launcher has no such screen. */
static bool open_notices(desktop_t *d)
{
    if (!d->shell)
        return false;
#ifdef S3_CARD
    s3_lock_drop(); /* Settings asked for a PIN. */
#endif
    for (unsigned i = 0; i < 4 && d->view != HOME; ++i) /* A message in front takes a key. */
        dispatch(d, GO_HOME);
    if (d->view == HOME)
        s3_home_open_notices(d);
    return true;
}

/* What Fn with a letter does, before any screen or app. False when it is
 * nothing now, and the key goes on as every other. */
static bool shortcut(desktop_t *d, char letter)
{
#ifdef S3_CARD
    if (s3_locked())
        return false; /* None of them works behind the PIN. */
#endif
    switch (letter) {
    case 'p':
        d->shoot = true;
        return true;
#ifdef S3_CARD
    case 'l':
        if (!s3_lock_set())
            return false;
        lock_up(d);
        return true;
#endif
    case 'n':
        return open_notices(d);
    }
    return false;
}

enum { OTHER, HERE, DONE };
/* The one place for the shortcuts of the system. A press is one with Fn and
 * without Ctrl, Alt or Opt. Its repeats and its release go nowhere (HERE),
 * also when Fn is up before the letter. */
static int system_key(desktop_t *d, const os_key_t *event)
{
    unsigned code = event->code >= 'A' && event->code <= 'Z' ? event->code + 32u : event->code;
    if (code < 'a' || code > 'z')
        return OTHER;
    char *down = memchr(d->shortcuts, (int)code, sizeof d->shortcuts);
    if (event->kind != OS_PRESS) {
        if (down && event->kind == OS_RELEASE)
            *down = 0;
        return down ? HERE : OTHER;
    }
    if (down)
        *down = 0; /* Its release was lost. */
    char *place = memchr(d->shortcuts, 0, sizeof d->shortcuts);
    if (!place || !(event->held & OS_FN) || event->held & (OS_CTRL | OS_ALT | OS_OPT) ||
        !shortcut(d, (char)code))
        return OTHER;
    *place = (char)code;
    return DONE;
}
#endif

bool dispatch_event(desktop_t *d, const os_key_t *event)
{
#ifdef S3_GUARD
    if (s3_home_formatting())
        return false;
#endif
#ifdef S3_BOOT_APPS
    int system = system_key(d, event);
    if (system != OTHER)
        return system == DONE;
#ifdef S3_CARD
    int answer = lock_key(d, event);
    if (answer)
        return answer - 1;
#endif
    return route(d, event);
}

static bool route(desktop_t *d, const os_key_t *event)
{
    /* Esc reveals the launcher or Settings behind the view. G0 leaves
     * that screen too, even if the app was still waiting for memory. */
    bool opened = d->shell && (d->view == SYSTEM || d->view == APPS || d->view == OPENING);
    bool taken = take(d, event);
    if (d->shell && system_page(d))
        d->view = HOME;
    if (opened && d->view == HOME && event->code == GO_HOME)
        s3_home_leave();
    if (d->view == HOME)
        s3_open_forget();
    return taken;
#else
    return take(d, event);
#endif
}

#ifdef HOST
#include <stdio.h>
#include <stdlib.h>

/* The last picture composed, row after row, as the files have it. */
static uint16_t shown[GFX_W * GFX_H];
/* tests/show_panel.c */
const char *s3_panel_check(const desktop_t *d, const uint16_t *want, bool failures);

/* The whole picture in strips of `piece` columns, from either side. Memory
 * that a strip leaves unwritten shows as `poison`. */
static void by_strips(const desktop_t *d, uint16_t *out, unsigned piece, bool backwards, int poison)
{
    static _Alignas(16) uint16_t strip[16 * GFX_ROWS];
    for (unsigned i = 0; i < GFX_W / piece; ++i) {
        unsigned x = (backwards ? GFX_W / piece - 1 - i : i) * piece;
        /* What a strip leaves unpainted must show. */
        memset(strip, poison, sizeof strip);
        memset(window, poison, sizeof window);
        s3_strip(d, x, piece, strip);
        for (unsigned column = 0; column < piece; ++column)
            for (unsigned y = 0; y < GFX_H; ++y)
                out[y * GFX_W + x + column] = strip[column * GFX_ROWS + y];
    }
}

static void expect(bool same, const char *name, const char *what)
{
    if (same)
        return;
    fprintf(stderr, "Picture %s: %s\n", name, what);
    exit(1);
}

/* Composes the prepared picture into `shown`: twice by strips and, for a view,
 * once whole by the same code. All must agree, and the strips may change
 * nothing. Then the picture goes through the model panel. */
static void compose(const desktop_t *d, const char *name)
{
    if (!s3_strip_piece())
        return; /* The panel keeps its picture. */
    static uint16_t again[GFX_W * GFX_H], before[GFX_W * PIXEL_ROWS], strip[16 * GFX_ROWS];
    static desktop_t state;
    memcpy(before, pixels, sizeof pixels);
    memcpy(&state, d, sizeof state);
    by_strips(d, shown, s3_strip_piece(), false, 0xa5);
    by_strips(d, again, 16, true, 0x5a);
    expect(!memcmp(shown, again, sizeof shown), name, "two compositions differ");
    expect(!memcmp(before, pixels, sizeof pixels), name, "a strip wrote to the app's frame");
    expect(s3_picture_crc(d, strip) == s3_frame_crc(shown), name, "the CRC differs");
    if (prepared.kind == SHOWS_APP) {
        expect(!memcmp(shown, pixels, sizeof shown), name, "not the app's frame");
        /* CPU1 sends the frame alone (send.c). So whatever lies over it has to
         * be known to s3_plain. */
        expect(s3_plain(d), name, "the app's frame alone, and s3_plain says no");
#ifdef S3_BOOT_APPS
        state.layout_until = d->now + 1;
        by_strips(&state, again, 16, false, 0xa5);
        expect(memcmp(again, pixels, sizeof again) && !s3_plain(&state), name, "s3_plain does not know the badge");
        state.layout_until = d->layout_until;
        state.banner.until = d->now + 1;
        expect(!s3_plain(&state), name, "s3_plain does not know the banner");
        state.banner.until = d->banner.until;
#endif
    } else if (prepared.kind == SHOWS_VIEW) {
        s3_whole(d);
        expect(!memcmp(shown, pixels, sizeof shown), name, "strips differ from the whole picture");
        /* The layer of the small launcher may lie in `pixels`. */
        memcpy(pixels, before, sizeof pixels);
    }
    expect(!memcmp(&state, d, sizeof state), name, "composing changed the desktop");
    /* The failures once for each way a picture is made. */
    static unsigned failed;
    unsigned kind = prepared.kind == SHOWS_VIEW && d->view == HOME && !d->stopped ? 1u : 2u << prepared.kind;
    const char *why = s3_panel_check(d, shown, !(failed & kind));
    failed |= kind;
    expect(!why, name, why);
}

static bool preview(const char *path, desktop_t *d, const char *status)
{
    FILE *out = fopen(path, "wb");
    if (status) {
        prepared.kind = SHOWS_NOTHING;
        prepare_launcher(d, 0, status, d->battery);
#ifdef S3_BOOT_APPS
        int64_t due = status_due(d);
        if (due != INT64_MAX)
            d->next_draw = due;
#endif
    }
    compose(d, path);
    return out && fwrite(shown, VISIBLE_BYTES, 1, out) == 1 && !fclose(out);
}

#ifdef S3_LIBRARY
#include "boot/catalog/xip.h"
static void note(const char *line)
{
    fputs(line, stderr);
}
#endif

#ifdef S3_CARD
#include "tests/audio_preview.h"
#include "tests/transfer_preview.h"
#include "tests/recovery_preview.h"
#include "tests/large_preview.h"
#include "tests/account_preview.h"
#include "tests/portal_preview.h"
#include "tests/settings_preview.h"
#include "tests/start_preview.h"
#include "tests/shortcut_preview.h"
#include "tests/shot_preview.h"
#include "tests/lock_preview.h"
#include "tests/open_preview.h"
#include "tests/become_preview.h"
#endif

static bool preview_language(desktop_t *d, const char *code)
{
    for (unsigned i = 0; i < TEXT_LANGUAGES; ++i) {
        if (!strcmp(s3_preferences()->language, code))
            return true;
        if (!(d ? dispatch(d, S3_KEY_RIGHT) : s3_adjust(PREF_LANGUAGE, 1)))
            return false;
    }
    return false;
}

int main(int argc, char **argv)
{
    desktop_t d = {.battery = -1, .selection = START, .keyboard = true, .panel = true};
#ifdef S3_LIBRARY
    s3_library_start(note);
    s3_notify_start();
#endif
    if (argc > 1 && !preview(argv[1], &d, "Flash"))
        return 1;
#ifndef S3_CARD
    if (argc > 2 && !preview(argv[2], &d, "Rescue RAM"))
        return 1;
    if (argc > 5) {
        /* The rescue after three stops. Any key clears it and does nothing else. */
        d.stopped = true;
        render(&d, 0);
        if (!preview(argv[5], &d, NULL) || !dispatch(&d, S3_KEY_ENTER) || d.stopped ||
            d.view != HOME)
            return 1;
    }
#else
    if (argc != 17 || !preview(argv[11], &d, s3_text(TEXT_RAM_ONLY)))
        return 1;
#endif
    for (unsigned i = 0; i < FRAME_COUNT; ++i) {
        if (!exercise(&d, i)) {
            fprintf(stderr, "Desktop test failed at frame %u\n", i);
            return 1;
        }
        render(&d, 0);
        char name[32];
        snprintf(name, sizeof name, "frame %u", i);
        compose(&d, name);
        if (fwrite(shown, VISIBLE_BYTES, 1, stdout) != 1)
            return 1;
#ifdef S3_BOOT_APPS
        if (s3_home_idle(&d)) {
            s3_home_clock(d.now);
            snprintf(name, sizeof name, "idle clock %u", i);
            compose(&d, name);
        }
#endif
    }
    for (unsigned i = COUNTDOWN; i <= last(); ++i) {
        if (!dispatch(&d, S3_KEY_UP))
            return 1;
        static const int offsets[] = {-38, -10, 0};
        for (unsigned k = 0; k < 3; ++k) {
            render(&d, offsets[k]);
            char name[40];
            snprintf(name, sizeof name, "launcher %u offset %d", i, offsets[k]);
            compose(&d, name);
        }
    }
    s3_tools_test();
#ifdef S3_CARD
    d.motion = MOTION_IDLE;
    d.battery = 65;
    if (!preview(argv[6], &d, "Flash") || !dispatch(&d, S3_KEY_ENTER))
        return 1;
    render(&d, 0);
    if (!preview(argv[2], &d, NULL) || !dispatch(&d, 'C'))
        return 1;
    render(&d, 0);
    if (!preview(argv[3], &d, NULL) || !dispatch(&d, S3_KEY_RIGHT) ||
        !dispatch(&d, S3_KEY_ENTER) || d.card != CARD_BUSY || dispatch(&d, S3_KEY_LEFT) ||
        !preview_language(NULL, "pl"))
        return 1;
    d.card = CARD_NO_UPDATE;
    render(&d, 0);
    if (!preview(argv[4], &d, NULL) || !transfer_preview(&d, argv[10]))
        return 1;
    if (!dispatch(&d, S3_KEY_RIGHT) || d.package != S3_CARD_NATIVE || dispatch(&d, 'I') || !dispatch(&d, S3_KEY_ENTER))
        return 1;
    memcpy(d.checked, "1.2.3-rc.7", sizeof "1.2.3-rc.7");
    d.card = CARD_APPROVE;
    render(&d, 0);
    if (!preview(argv[12], &d, NULL))
        return 1;
    d.battery = 19;
    if (!dispatch(&d, 'I') || d.card != CARD_POWER || d.installing)
        return 1;
    d.battery = 20;
    d.card = CARD_APPROVE;
    if (!dispatch(&d, 'I') || d.card != CARD_BUSY || !d.installing)
        return 1;
    d.progress = 12;
    render(&d, 0);
    if (!preview(argv[13], &d, NULL) || !dispatch(&d, S3_KEY_ESC) || d.installing ||
        !dispatch(&d, 'C') || !dispatch(&d, S3_KEY_RIGHT) || d.package != S3_CARD_RELEASE)
        return 1;
    d.battery = 65;
    d.card = CARD_SIGNED;
    render(&d, 0);
    if (!preview(argv[5], &d, NULL) || !dispatch(&d, S3_KEY_ESC) ||
        d.card != CARD_CLOSED || !audio_preview(&d, argv + 7) ||
        !dispatch(&d, GO_HOME))
        return 1;
    d.battery = -1;
    if (!preview(argv[14], &d, "Flash") || !recovery_preview(&d) ||
        !consent_preview(&d) || !account_preview(&d) || !large_preview(&d) || !portal_preview(&d) ||
        !settings_preview(&d) || !start_preview(&d, argv[15]) ||
        !preview_language(NULL, "en") || !start_preview(&d, argv[16]) ||
        !recovery_preview(&d) || !consent_preview(&d) || !account_preview(&d) || !large_preview(&d) ||
        !portal_preview(&d) || !settings_preview(&d) || !drive_preview(&d) ||
        !shortcut_preview(&d) || !shot_preview(&d) || !lock_preview(&d) ||
        !open_preview(&d) || !become_preview(&d) || !preview_language(NULL, "pl") || !lock_preview(&d) ||
        !open_preview(&d) || !become_preview(&d) || !preview_language(NULL, "en"))
        return 1;
#else
    if (argc > 3) {
        if (!dispatch(&d, S3_KEY_RIGHT) || !dispatch(&d, S3_KEY_ENTER) ||
            !dispatch(&d, 's') || !preview_language(&d, "pl") ||
            !dispatch(&d, S3_KEY_DOWN) || !dispatch(&d, S3_KEY_RIGHT) ||
            !dispatch(&d, S3_KEY_DOWN) || !dispatch(&d, S3_KEY_RIGHT) ||
            !d.settings || d.unsaved || s3_preferences()->brightness != 8 ||
            s3_off_time() != 120000000 || s3_preferences()->language[0] != 'p')
            return 1;
        render(&d, 0);
        if ((argc > 4 && !preview(argv[4], &d, NULL)) ||
            !dispatch(&d, S3_KEY_ESC) || d.settings || !dispatch(&d, GO_HOME) ||
            !dispatch(&d, S3_KEY_LEFT) || !preview(argv[3], &d, "Flash"))
            return 1;
    }
#endif
    return !(d.selection == START && dispatch(&d, S3_KEY_LEFT) &&
             dispatch(&d, S3_KEY_ENTER) && dispatch(&d, S3_KEY_ENTER) && d.running &&
             dispatch(&d, 'r') && !d.running);
}
#endif
