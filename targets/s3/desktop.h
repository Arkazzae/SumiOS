#pragma once
#include "gfx/stream.h"
#include "sumios/system.h"
#include "sumios/key.h"
#include "flash_speed.h"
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
    ASKING,  /* The page before an app that declares hosts, see consent.h. */
    OPENING, /* A large app waits for its memory, see s3_launch_step. */
    FILLING, /* The form for an app's account, see account.h. */
    ALLOWING, /* The page before an app from outside, see sideload.h. */
};
enum motion_view { MOTION_OFF, MOTION_IDLE, MOTION_LOADING, MOTION_READING, MOTION_FAILED };
#ifdef S3_BOOT_APPS
/* What s3_banner shows, see banner.h. */
enum { S3_BANNER_TEXT = 48 };
typedef struct {
    int64_t until; /* As `now` below, 0 for never. */
    const uint8_t *icon;
    char title[S3_BANNER_TEXT], line[S3_BANNER_TEXT];
} s3_banner_t;
#endif
typedef struct {
    unsigned view, selection, elapsed, mhz;
    bool running, keyboard, panel;
    bool settings, unsaved;
    bool lost;    /* The last app could not save as it closed. */
    bool stopped; /* Says what stopped before this start, until a key. */
    unsigned row;
#ifdef S3_BOOT_APPS
    bool setting_time, time_error, shell;
    bool no_launcher; /* The home screen has no way to the small launcher, see s3_home_first. */
    uint8_t city, digit_count;
    char digits[12];
    char app[16]; /* The id of the selected app of the library. */
    int refused;  /* Why it did not open, an s3_apps_open_t. */
    int64_t since; /* When OPENING began. */
    bool held;    /* The app gets no key before the next press. */
    bool erase;   /* Everything stored goes at the end of this pass, see runtime.c. */
    bool crash;   /* The page with the last error, under System. */
    bool cyrillic; /* The layout the keyboard was switched to. */
    int64_t layout_until; /* It shows over the picture until then, 0 for not at all. */
    char stopped_app[16]; /* Its id, empty for the system. */
    s3_banner_t banner;
    char shortcuts[4]; /* Letters whose press with Fn was the system's, until they are up. */
    uint8_t loud; /* The volume before Fn and M behind the lock, 0 for none yet. */
    bool shoot; /* Fn and P: a picture of the screen is wanted. */
#endif
    int battery; /* -1 until the first calibrated sample. */
#ifdef S3_CARD
    bool music, installing;
    bool portal; /* The Portal's page, with the pairing code, is in front. */
    bool denied; /* Says that something has to wait for the Portal's end, until a key. */
    bool told;   /* The app gets no such picture again before the next press. */
    enum { AUDIO_OK, AUDIO_FAILED, AUDIO_MUTED } audio_error;
    enum card_status card;
    unsigned package, progress;
    char checked[UPDATE_VERSION_MAX + 1];
#endif
    enum motion_view motion;
    os_tilt_t tilt;
    int64_t now, next_draw;
    s3_flash_speed_t flash; /* For the lines that a start sends. */
} desktop_t;

/* Packages may write the SDK's padded row directly. Only visible rows
 * go to the panel, PNG previews and the UART checksum. */
enum { VISIBLE_BYTES = GFX_W * GFX_H * sizeof(uint16_t) };
#ifdef S3_BOOT_APPS
enum { BUFFER_ROWS = GFX_ROWS };
#else
enum { BUFFER_ROWS = GFX_H };
#endif
/* The open app's frame. gfx_stream reads GFX_ROWS rows of it, so only the
 * rescue, which keeps its whole frame, does without the last one. */
#ifdef S3_RECOVERY
enum { PIXEL_ROWS = BUFFER_ROWS };
#else
enum { PIXEL_ROWS = GFX_ROWS };
#endif
extern uint16_t pixels[GFX_W * PIXEL_ROWS];
enum { GO_HOME = 0xffff };
bool dispatch_event(desktop_t *d, const os_key_t *event);
bool dispatch(desktop_t *d, int key);
#ifdef S3_CARD
/* A step of the Portal over USB, in front or behind. True if there is
 * something new to draw. */
bool s3_portal_turn(desktop_t *d, uint32_t now);
#endif
bool s3_launch(desktop_t *d);
#if defined S3_BOOT_APPS && defined S3_CARD
/* G0 for what is in front, also behind the lock, where nothing else can close it. */
void s3_leave(desktop_t *d);
/* Something here has to end before the device may lock. */
bool s3_lock_waits(const desktop_t *d);
/* After any call that may have locked or opened the device. */
void s3_lock_moved(desktop_t *d);
#endif
#ifdef S3_BOOT_APPS
/* What becomes of an answer of s3_app_open, s3_app_run or s3_app_opening:
 * the app, a page before it, the wait, or home with the reason. False for
 * a refusal. */
bool s3_launched(desktop_t *d, int answer);
/* Once a turn: starts the change that the app has asked for with os_become,
 * and goes on with an app that waits. True if there is something new to draw.
 * The change lets go of the sensor. */
bool s3_launch_step(desktop_t *d);
/* Selects a view or an app. Then, whenever the library may have changed,
 * finds the selected app again by its id, or System if it is gone. */
void s3_select(desktop_t *d, unsigned selection);
void s3_reselect(desktop_t *d);
#endif

/* A picture is made in two steps. render does what changes state, once a
 * picture: the open app draws, the shell composes its scene and the small
 * launcher draws its layer. Then s3_strip makes any columns of it any number
 * of times, and reads state only. Nothing may run in between that changes what
 * the picture shows, or takes the app page. */
void render(desktop_t *d, int offset);
/* `columns` columns from `x`, both multiples of 8, at most 16 columns: GFX_ROWS
 * pixels from the top of each, as gfx_stream writes them. */
void s3_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *out);
/* The prepared picture is the open app's frame, `pixels`, and nothing lies over
 * it. Whatever s3_strip learns to put on top has to be asked for here too. */
bool s3_plain(const desktop_t *d);
/* The columns s3_strip does best in one call, or 0 with nothing to show. */
unsigned s3_strip_piece(void);
#ifdef S3_BOOT_APPS
/* s3_strip without what lies over the picture: the banner and the badge. */
void s3_bare_strip(const desktop_t *d, unsigned x, unsigned columns, uint16_t *out);
/* The prepared picture is the open app's frame, all of it in `pixels`. */
bool s3_shows_frame(void);
/* A password or a code is on the screen, or may be. No picture is taken of it. */
bool s3_private(const desktop_t *d);
#endif
/* The whole picture on `pixels`, for an image that keeps a frame. */
void s3_whole(const desktop_t *d);
/* The next picture is this scene, which stays until the next render. NULL for
 * no picture. */
void s3_prepare_scene(const gfx_scene_t *scene);
/* CRC-32 of the 240 x 135 pixels column after column, two bytes each, low byte
 * first. Of a prepared picture, composed into `strip` of 16 columns, or of a
 * whole frame. */
uint32_t s3_picture_crc(const desktop_t *d, uint16_t *strip);
uint32_t s3_frame_crc(const uint16_t *frame);
bool exercise(desktop_t *d, unsigned step);
#ifdef S3_BOOT_APPS
enum { FRAME_COUNT = 122 };
#else
enum { FRAME_COUNT = 12 };
#endif
