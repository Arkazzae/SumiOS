#pragma once
#include "gfx/types.h"
#include "sumios/system.h"
#include "sumios/key.h"
#ifdef S3_CARD
#include "card/read.h"
#endif

/* The built-in views. The launcher shows them first, then the apps of the
 * library: `selection` is APPS + k for app `k`, and `view` is APPS for any
 * open app. Only the RAM and rescue builds have QR as a view. */
enum {
    HOME, COUNTDOWN, STOPWATCH,
#ifndef S3_BOOT_APPS
    QR, SYSTEM, PAD, VIEW_END, START = QR,
#else
    SYSTEM, PAD, VIEW_END, START = SYSTEM,
#endif
    APPS = VIEW_END,
};
enum motion_view { MOTION_OFF, MOTION_IDLE, MOTION_LOADING, MOTION_READING, MOTION_FAILED };
typedef struct {
    unsigned view, selection, elapsed, mhz;
    bool running, keyboard, panel;
    bool settings, unsaved;
    bool stopped; /* Says what stopped before this start, until a key. */
    unsigned row;
#ifdef S3_BOOT_APPS
    bool setting_time, time_error, shell;
    uint8_t city, digit_count;
    char digits[12];
    char app[16]; /* The id of the selected app of the library. */
    int refused;  /* Why it did not open, an s3_apps_open_t. */
    bool erase;   /* Everything stored goes at the end of this pass, see runtime.c. */
    bool crash;   /* The page with the last error, under System. */
    char stopped_app[16]; /* Its id, empty for the system. */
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
#ifdef S3_BOOT_APPS
/* Selects a view or an app. Then, whenever the library may have changed,
 * finds the selected app again by its id, or System if it is gone. */
void s3_select(desktop_t *d, unsigned selection);
void s3_reselect(desktop_t *d);
#endif
void render(desktop_t *d, int offset);
bool exercise(desktop_t *d, unsigned step);
#ifdef S3_BOOT_APPS
enum { FRAME_COUNT = 120 };
#else
enum { FRAME_COUNT = 12 };
#endif
