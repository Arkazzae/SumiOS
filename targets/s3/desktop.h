#pragma once
#include "gfx/types.h"
#include "sumios/system.h"
#include "sumios/key.h"
#ifdef S3_CARD
#include "card/read.h"
#endif

enum {
    HOME, COUNTDOWN, STOPWATCH, QR, SYSTEM, PAD,
#ifdef S3_BOOT_APPS
#define S3_PACKAGE(name, key) key,
#include "boot/catalog/apps.inc"
#undef S3_PACKAGE
#endif
    VIEW_END, LAST_VIEW = VIEW_END - 1,
    CARD_VIEW = VIEW_END, /* An app of the library on the card, see desktop_t.entry. */
};
enum motion_view { MOTION_OFF, MOTION_IDLE, MOTION_LOADING, MOTION_READING, MOTION_FAILED };
typedef struct {
    unsigned view, selection, elapsed, mhz;
    bool running, keyboard, panel;
    bool settings, unsaved;
    unsigned row;
#ifdef S3_BOOT_APPS
    bool setting_time, time_error, shell;
    uint8_t city, digit_count;
    char digits[12];
    int entry;   /* The app of the library in CARD_VIEW. */
    int refused; /* Why it did not open, an s3_apps_open_t. */
#endif
    int battery; /* -1 until the first calibrated sample. */
#ifdef S3_CARD
    bool music, installing;
    enum { AUDIO_OK, AUDIO_FAILED, AUDIO_MUTED } audio_error;
    enum card_status card;
    unsigned package, progress;
    char checked[UPDATE_VERSION_MAX + 1];
#endif
    enum motion_view motion;
    os_tilt_t tilt;
    int64_t now, next_draw;
} desktop_t;

/* Packages may write the SDK's padded row directly. Only visible rows
 * go to the panel, PNG previews and the UART checksum. */
enum { VISIBLE_BYTES = GFX_W * GFX_H * sizeof(uint16_t) };
#ifdef S3_BOOT_APPS
enum { BUFFER_ROWS = GFX_ROWS };
#else
enum { BUFFER_ROWS = GFX_H };
#endif
extern uint16_t pixels[GFX_W * BUFFER_ROWS];
enum { GO_HOME = 0xffff };
bool dispatch_event(desktop_t *d, const os_key_t *event);
bool dispatch(desktop_t *d, int key);
bool s3_launch(desktop_t *d);
void render(desktop_t *d, int offset);
bool exercise(desktop_t *d, unsigned step);
#ifdef S3_BOOT_APPS
unsigned s3_app_view(unsigned index);
enum { FRAME_COUNT = 120 };
#else
enum { FRAME_COUNT = 12 };
#endif
