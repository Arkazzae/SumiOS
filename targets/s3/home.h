#pragma once
#include "desktop.h"
#include "guest/choose.h"
#include "preferences.h"
#include "shell/shell.h"

/* The shell, a running package and a package transfer never draw on
 * the same desktop view. The complete shell frame fits in their page. */
typedef struct {
    _Alignas(16) uint8_t white[GFX_W * GFX_ROWS / 2];
    _Alignas(16) uint16_t pictures[2 * SHELL_PICTURE + SHELL_EDGE];
} s3_home_frame_t;

s3_home_frame_t *s3_home_frame(void);
void s3_home_app(int index, const char *language, shell_app_t *out);
const uint8_t *s3_home_cover(int index, uint8_t *room);

/* With d->no_launcher the shell always starts: in its first setup, or on the
 * home screen once that was done, and also with a damaged record. */
void s3_home_start(desktop_t *d, bool requested);
bool s3_home_key(desktop_t *d, os_key_t key);
void s3_home_refuse(const desktop_t *d);
/* What has to wait for the Portal's end says so with these two. */
const char *s3_home_portal(void);
text_t s3_home_end_first(void);
/* Continue the loader bar. Older loaders leave the shortcut to guest/window.h. */
void s3_home_boot(ui_frac_t progress, bool choice);
#ifdef S3_GUARD
/* The choice of system (guest/page.h) in place of the first picture, or with
 * `back` why the other one ended. Behind the PIN it waits until that is right. */
void s3_home_choose(desktop_t *d, bool back);
void s3_home_route(desktop_t *d, s3_next_t next);
/* The system is confirmed: goes on with a file for which it moved to slot A. */
void s3_home_moved(desktop_t *d);
/* One step of the boot menu, a space count or a format. True to redraw. */
bool s3_home_storage_step(desktop_t *d, uint32_t now);
/* Only the count can be abandoned on leaving the page. */
bool s3_home_storage_busy(void);
bool s3_home_storage_pending(void);
bool s3_home_formatting(void);
#endif
void s3_home_changed(void); /* By the Portal: settings or the apps. */
/* After a start that a crash or a hang caused: what stopped, in the shell's
 * dialog or as a line over the small launcher. Nothing is opened again. */
void s3_home_stopped(desktop_t *d, const char *app);
const char *s3_home_name(const char *id); /* As the launcher has it, or `id`. */
void s3_home_erase_failed(void);
/* For lock_view.c. The first is for a picture of the lock, before any of its
 * windows: the time and the status of now. The second draws quiet home. */
void s3_home_quiet_facts(desktop_t *d);
void s3_home_quiet(gfx_surface_t *s, int64_t now);
/* For the status bar of the PIN, or NULL while the clock is not set. */
const char *s3_home_hour(char out[9], int64_t now);
/* An alert was turned off without the shell. */
void s3_home_acked(void);
void s3_home_played(void);
/* For the Portal, with the clock look, its format, the always-on clock and
 * the icon style. NULL without the shell. */
const shell_settings_t *s3_home_settings(void);
bool s3_home_change(const shell_settings_t *next); /* Those four. */
#ifdef S3_WIFI
/* Start Wi-Fi on the shell's lists, once the store and the services run. */
void s3_home_wifi(uint32_t now);
/* After its turn: pass on what changed. True if the shell has to be drawn. */
bool s3_home_wifi_step(int64_t now);
/* The same for Bluetooth, in a build that has it. A message shows as a dialog
 * where `shell` says that no app is in front: over one, app_host.c draws it. */
void s3_home_ble(void);
bool s3_home_ble_step(bool shell);
uint8_t s3_home_bars(void); /* For the status bar: 1 to 3, or 0. */
#endif
/* Notifications, as Fn+N opens them. An app or a view of the system has been
 * closed before. */
void s3_home_open_notices(desktop_t *d);
/* The page of an app in the Store, which reads its list first. An app has been
 * closed before. A build without the Store says that the app is missing. */
void s3_home_open_store(desktop_t *d, const char *id);
bool s3_home_notices_shown(void);
void s3_home_notices(void); /* They have changed. */
/* Tells the shell what the drive says. True when that changed. */
bool s3_home_drive(void);
/* After a turn of the services: passes on what the Store has done and answers
 * what the shell asks for next. True if the shell has to be drawn. */
bool s3_home_store(desktop_t *d);
/* The shell on its first screen, after a view that Settings opened. */
void s3_home_leave(void);
/* The page of the last error is open in Settings. */
bool s3_home_error(void);
unsigned s3_home_place(void); /* For the keyboard, see layout.h. */
bool s3_home_typing(bool cyrillic);
bool s3_home_editing(void);
bool s3_home_secret(void); /* See shell_secret. */
void s3_home_render(desktop_t *d);
bool s3_home_idle(const desktop_t *d);
int64_t s3_home_clock(int64_t now);
