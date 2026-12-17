/* The system screens as one state machine: home, launcher, search, settings and a dialog.
 *
 * Nothing here knows the device, so the same code runs on a computer. The caller owns the memory,
 * passes the time in microseconds into every call, draws when shell_due says so, and carries out
 * what the shell asks for: apps to open, the backlight and settings to store. */
#pragma once

#include "cardos/key.h"
#include "gfx/stream.h"
#include "ui/dialog.h"
#include "ui/launcher.h"
#include "ui/spring.h"

enum {
    SHELL_APPS_MAX = 64,  /* More than the pages for apps in flash. */
    SHELL_ROWS = 4,       /* Brightness, time, battery, version. */
    SHELL_TYPED_MAX = 20, /* Bytes of typed text. More do not fit the field. */
    SHELL_TIME_UNKNOWN = -1,
};

/* What shell_changes reports. */
enum { SHELL_BRIGHTNESS = 1, SHELL_CLOCK = 2 };

typedef struct {
    const ui_app_t *apps; /* The launcher's row, at most SHELL_APPS_MAX. */
    int count;
    int settings; /* The app that is the settings screen. */
    const char *version;
} shell_config_t;

typedef enum { SHELL_HOME, SHELL_LAUNCHER, SHELL_SEARCH, SHELL_SETTINGS } shell_screen_t;

typedef struct {
    const shell_config_t *config;
    const char *language; /* A code such as "pl", NULL for English. */
    uint8_t screen, back; /* `back` is where search returns to. */
    bool dialog_open;
    ui_dialog_t dialog;
    int8_t answer; /* See shell_answer. */

    ui_spring_t launcher; /* Its target is the selected app. */

    ui_spring_t scroll;
    int8_t row;
    uint8_t editing;    /* 0, or 1 + which part of the time: hours, minutes. */
    int16_t edit;       /* The time being set, in minutes. */
    uint8_t brightness; /* 1 to 10. */

    char typed[SHELL_TYPED_MAX + 1];
    uint8_t typed_len;
    uint8_t found[SHELL_APPS_MAX + SHELL_ROWS]; /* Apps, then rows from SHELL_APPS_MAX on. */
    uint8_t found_count, found_selected;
    bool suggestion; /* The one found is a guess at a typo. */

    uint8_t battery, wifi;
    bool clock_known;
    int64_t midnight; /* When the clock showed 0:00. */

    int open;        /* An app to open, or -1. */
    uint8_t changes; /* SHELL_BRIGHTNESS and SHELL_CLOCK since shell_changes. */
    int64_t due;     /* When the next frame is needed. */
    int16_t drawn_x0, drawn_x1;
} shell_t;

/* Home, without a time until shell_time gives one. */
void shell_start(shell_t *sh, const shell_config_t *config, uint8_t brightness);

/* The language of the texts from now on: a code such as "pl", NULL for English. The string stays
 * the caller's and must stay valid. */
void shell_language(shell_t *sh, const char *language);

/* Facts from outside. Nothing is drawn again when they do not change what is shown. */
void shell_status(shell_t *sh, uint8_t battery, uint8_t wifi_bars);

/* Seconds since midnight at `now`, or SHELL_TIME_UNKNOWN. */
void shell_time(shell_t *sh, int32_t seconds, int64_t now);
int32_t shell_seconds(const shell_t *sh, int64_t now);

void shell_key(shell_t *sh, os_key_t key, int64_t now);

/* Back to home from anywhere, as when G0 is held. */
void shell_go_home(shell_t *sh);

/* The app the user chose since the last call, or -1. The caller opens it or calls shell_refuse. */
int shell_open(shell_t *sh);

/* Shows why the app cannot be opened. The strings stay the caller's and must stay valid. */
void shell_refuse(shell_t *sh, const ui_dialog_t *dialog);

/* The choice taken in the last dialog, 0 or 1, once. -1 when there is none, or it was left with
 * Esc. */
int shell_answer(shell_t *sh);

/* Draws the whole screen again, as after an app had it. */
void shell_redraw(shell_t *sh);

/* SHELL_BRIGHTNESS and SHELL_CLOCK for what changed since the last call. */
unsigned shell_changes(shell_t *sh);

/* 0 to 255. */
uint8_t shell_backlight(const shell_t *sh);

/* When the next frame is needed: at or before `now` for at once, INT64_MAX for never. */
int64_t shell_due(const shell_t *sh);

/* Draws the frame that will be visible at `at` into the white layer `s`, which holds the previous
 * frame. Clears what that frame drew, and leaves in the dirty columns of `s` what has to be sent,
 * in multiples of 8. */
void shell_draw(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at);
