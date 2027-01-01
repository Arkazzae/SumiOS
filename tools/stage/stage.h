/* A stand-in for the system that runs an app on a computer, for tests. It implements sumios.h.
 *
 * Time stands still except in the calls below, so a test always gives the same pictures. The app
 * gets exactly the memory it asks for, and the sanitizers notice when it goes beyond. The card is
 * empty when the test starts. Saved values stay until stage_forget(). */
#pragma once

#include "sumios.h"

/* The app's id, which decides about the services reserved for official apps, as on a device. At
 * first it is the name of the app's folder. */
void stage_id(const char *id);

void stage_open(const os_app_t *app);
void stage_close(void);
/* Pin an offline VPN snapshot, or reset the simulated node with NULL. */
void stage_vpn(const os_vpn_status_t *status);
void stage_vpn_mode(os_vpn_mode_t mode, const os_vpn_status_t *status);
void stage_weather(const os_forecast_t *forecast, os_weather_state_t state);
bool stage_is_open(void); /* Esc closes an app that has no use for it. */
/* The table that is open, NULL when none is. os_become in key() changes it at once, in draw() before
 * the next picture or key. */
const os_app_t *stage_app(void);
void *stage_state(void); /* Its memory, NULL when none is open. */

/* What os_become finds for a table with OS_LARGE. */
typedef enum {
    STAGE_ROOM,    /* The memory is free, as at first. */
    STAGE_NO_ROOM, /* It turns out not to be, and the table before opens again with OS_BECAME_BACK. */
    STAGE_PORTAL,  /* The Portal has it: os_become gives false. */
} stage_room_t;
void stage_room(stage_room_t is);

/* Lets time pass. The app draws when it has asked to, at most once per refresh of the panel. */
void stage_wait(int ms);

/* Presses and releases a key, and draws. `held` are keys like OS_SHIFT that are down as well. */
void stage_press(unsigned code, unsigned held);
void stage_hold(unsigned code, int ms); /* Repeats like the real keyboard. */
void stage_type(const char *text); /* One key per character, \n for Enter. Polish and Russian too. */

/* True when the screen looks exactly like <folder of the app>/pictures/<name>.png. If not, the new
 * picture is in build/pictures. */
bool stage_picture(const char *name);

/* The world around the app. At first it is 14:05 on Thursday, 17 December 2026, in Warsaw, and the
 * device lies flat on a table. NULL: the time is not known, the sensor does not answer.
 * os_zone_offset is the zone of `time` now and changes with Warsaw's summer time. */
void stage_time(const os_time_t *time);
void stage_tilt(const os_tilt_t *tilt);
void stage_random(uint32_t seed); /* Of os_random, and of os_entropy, which Sushi alone gets. */
void stage_card_in(bool in);
void stage_card_space(uint32_t free_kb);
void stage_forget(void); /* Saved values, the card on the home screen, notifications, what plays. */
void stage_values_full(bool full); /* While it is, os_save says false and keeps nothing. */

/* How many bytes os_flash_room gives when nothing has been added, and the most that one piece can have.
 * At first both are what a device without apps has. 0 and 0: flash is full of apps. */
void stage_flash(size_t room, size_t longest);
void stage_flash_fails(bool fails); /* While it does, os_flash_add gives NULL. */

/* The language os_language gives, such as "pl". At first "en". Not while an app is open. */
void stage_language(const char *code);

/* Puts a file on the card, with its folders. Its date is the time on the stage. */
void stage_file(const char *path, const char *text);
void stage_bytes(const char *path, const void *data, size_t size);

/* The player, which goes on after the app is closed. A stream answers 0.4 s after it is opened and
 * plays until the network goes. A file opens in 20 ms and lasts STAGE_FILE_SECONDS. */
enum { STAGE_FILE_SECONDS = 180 };
void stage_network(bool up);        /* Up at first. Down, every stream is lost. */
/* Offline fixture for one exact title and station. NULL clears it. */
bool stage_compact(void); /* The current list asked for the smaller ring. */
void stage_album(int track, const char *says, const uint16_t *pixels);
void stage_says(const char *text);  /* What the stream plays now, "" for nothing. */
int stage_tracks(const os_track_t **list); /* The list that plays, its length, 0 for none. */
bool stage_playing(os_playing_t *out); /* As os_playing, for whichever app it is. */

/* What the app did. */
const char *stage_file_text(const char *path); /* NULL when there is no such file. */
const os_card_t *stage_home_card(void);        /* NULL when there is none. */
/* What it posted with os_notify, the texts as they are kept. From 0 the ones that wait, soonest
 * first, then the ones that came, newest first. NULL after the last. `at` is always the time in UTC,
 * and `*waits` (or NULL) tells the two apart. Good until the next call. */
const os_notice_t *stage_notice(int i, bool *waits);
unsigned stage_notice_writes(void); /* How often what waits was written, to flash on a device. */
void stage_mute(bool mute); /* As when the owner has muted the app. */
unsigned stage_tone(void);  /* The last tone in Hz, 0 for none. Asking clears it. */
unsigned stage_drawn(void); /* How often it has drawn since it opened. */
bool stage_typing(void);
/* The bytes of a file and their number, NULL when there is no such file. They stay until the file
 * changes. */
const void *stage_file_bytes(const char *path, size_t *size);

/* For the simulator, which runs an app in real time and keeps the card and the saved values in
 * files. stage_run lets time pass until `until` and returns when the app draws next. */
int64_t stage_now(void);
int64_t stage_run(int64_t until);
void stage_key(unsigned code, unsigned held, os_key_kind_t kind); /* One event, as it comes. */
const uint16_t *stage_pixels(void); /* 240 x 136, NULL while no app is open. */
unsigned stage_tone_ms(void);       /* How long the last tone lasts. */
unsigned stage_changes(void);       /* Grows with every change to the card or the saved values. */
void *stage_values(size_t *size);
/* The files and folders on the card, one per call from *at = 0, NULL after the last. */
const char *stage_card_next(int *at, bool *folder, const void **data, size_t *size);

/* Offline answer for the next send, or update the one still loading. */
void stage_chat(const char *answer, os_chat_state_t state);
/* Last accepted send. Room for OS_CHAT_MESSAGES entries, or NULL for just the count. */
unsigned stage_chat_sent(os_chat_message_t *out);
void stage_chat_profile(unsigned profile, const char *url, const char *model, bool key);

/* One answer per request. A negative length simulates an error. */
void stage_reply(const void *data, int length);
void stage_services(bool connected); /* Wait for the next fixture if none is queued. */
void stage_reply_text(const char *data);
void stage_account_form(bool there); /* As a system that has one, or none at first. */
const char *stage_request(const char **action, size_t *length);

/* os_http, for an app that declares `network` in app.json. The checks are the device's own, but
 * nothing leaves the computer: each request gets the answer queued here, or OS_OFFLINE when there is
 * none and stage_services(true) does not say to wait for one. Redirects are not followed.
 *
 * The section comes from `python3 tools/apps/network.py <folder>`, which prints it as app_network. */
void stage_declares(const char *section, size_t size); /* NULL for an app without it, as at first. */
void stage_account(const char *values); /* "server=nas.example.org\ntoken=secret\n", at first "". */
void stage_agrees(bool yes);            /* The owner to the hosts. At first they do. */
/* A negative length simulates an error such as OS_FAILED_REQUEST. */
void stage_http(int status, const char *type, const void *body, int length);
void stage_http_text(int status, const char *type, const char *body);
/* The Set-Cookie values of the next answer, each ended by \n. Only a request with OS_HTTP_COOKIES
 * gets them. */
void stage_http_cookies(const char *lines);
/* The last request that passed, NULL when there was none, and the header line the system added. */
const os_http_t *stage_http_sent(const char **auth);

/* The apps that os_opener gives for an ending, in the order of these calls, 16 at most in all. None at
 * first, and none again after stage_opener(NULL, NULL). */
void stage_opener(const char *ending, const os_opener_t *opener);
/* The file the next app is opened with, for os_opened. NULL for none, as at first. */
void stage_opened(const char *path);
/* The file the app handed over with os_open_with, and the app it is for. The app is closed then, as on
 * a device. NULL when there was none. Asking clears it. */
const char *stage_asked(const char **id);

/* The notes of os_notes that are down now, in the order the app gave them, and their wave. Returns
 * how many. They end when music or the microphone starts and when the app closes. */
int stage_notes(uint8_t out[OS_NOTES_MAX], os_wave_t *wave);
void stage_mic(const int16_t *samples, size_t count);
size_t stage_replayed(void);
int stage_voice(void);
unsigned stage_ir(void);
void stage_peer(const char *name); /* The computer that is there, "" for none, as at first. */
void stage_turn(int16_t x, int16_t y, int16_t z);
/* The last report that os_hid_send took, and its number, 1 for the keyboard and 2 for the mouse. */
unsigned stage_report(uint8_t bytes[8]);
/* The oldest keyboard report that this has not given yet. False when there is none. With them are the
 * releases that the system sends itself when os_hid changes the way or the app closes. They stay until
 * they are read, also after the app has closed. Of more than 65,536 the oldest are lost. */
bool stage_hid_next(uint8_t bytes[8]);
/* The next `n` reports are refused, as by a full queue. What was taken before still arrives. */
void stage_hid_refuse(int n);
/* Which ways os_hid may open. At first both. Without Bluetooth it is off in Settings, without USB the
 * Portal has the port. */
void stage_hid_ways(bool bluetooth, bool usb);
/* False: a system from before Sushi, which gives it neither os_hid nor os_entropy. At first true. */
void stage_sushi(bool allowed);
