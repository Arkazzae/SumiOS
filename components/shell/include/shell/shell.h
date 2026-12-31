/* The system screens as one state machine: home, launcher, search, settings, the store, the first
 * start and a dialog.
 *
 * Nothing here knows the device, so the same code runs on a computer. The caller owns the memory,
 * passes the time in microseconds into every call, draws when shell_due says so, and carries out
 * what the shell asks for: apps to open, settings to store and apply, and requests for the radios
 * and the clock. */
#pragma once

#include "gfx/stream.h"
#include "inbox/inbox.h"
#include "shell/link.h"
#include "shell/live.h"
#include "sumios/key.h"
#include "sumios/system.h"
#include "sumios/weather.h"
#include "ui/dialog.h"
#include "ui/games.h"
#include "ui/home.h"
#include "ui/launcher.h"
#include "ui/spring.h"
#include "ui/store.h"

enum {
    SHELL_WEATHER = 7, SHELL_AGENDA, SHELL_LOOKS,
    SHELL_APPS_MAX = 200,
    SHELL_FOUND_MAX = 222, /* Apps, the four tiles, the main page of settings and one row more. */
    /* Bytes of typed text, where a letter of Cyrillic counts as one. More do not fit the field. */
    SHELL_TYPED_MAX = 20,
    SHELL_DEPTH = 3,       /* Pages of settings open at once. */
    SHELL_ASKED_MAX = 4,   /* Requests waiting for shell_request. One key makes two at most. */
    SHELL_CARDS = 4,       /* Apps with a card on home. A fifth takes the place of the oldest. */
    SHELL_CARD_TEXT = 47,  /* Bytes of each text of a card, cut at a whole character. */
    SHELL_THINGS = SHELL_CARDS + 1, /* What runs: the cards and the list that plays. */
    SHELL_TOLD_MAX = 4,             /* Requests waiting for shell_told. */
    SHELL_KEYS_DOWN = 4,            /* Keys held down at once that the shell remembers. */
    /* Pixels of picture memory, see shell_wants: a picture, and the left edge of one. */
    SHELL_PICTURE = 96 * 96,
    SHELL_EDGE = 8 * 96,
    SHELL_REPORT = 180, /* Bytes of the report of an error. */
    /* A game's cover as in sdk/package.h: 16 colours, the picture and the small one. */
    SHELL_COVER_PICTURE = 16 * 2,
    SHELL_COVER_SMALL = SHELL_COVER_PICTURE + 240 / 2 * 135,
    SHELL_COVER_BYTES = SHELL_COVER_SMALL + UI_GAMES_SMALL_W * UI_GAMES_SMALL_H * 2,
};

/* What search finds: an app by the caller's number, the shell's own tiles, or a row of the main
 * page of settings from SHELL_ROWS on. */
enum {
    SHELL_TILE_GAMES = SHELL_APPS_MAX, SHELL_TILE_EMULATORS, SHELL_TILE_STORE,
    SHELL_TILE_SETTINGS, SHELL_ROWS
};

/* Games share a tile from the second game on. Emulators always have one. */
enum { SHELL_GAMES = 1, SHELL_EMULATORS, SHELL_GROUPS };
typedef struct {
    uint8_t first, count; /* Contiguous range in order[], empty without a tile. */
    uint8_t tile, search; /* The tile's place in the launcher and in search. */
} shell_group_t;

#define SHELL_TIME_UNKNOWN INT64_MIN

/* An app as the caller knows it. */
typedef struct {
    const char *name;    /* In the language asked for. */
    const char *english; /* Found in search as well. */
    const uint8_t *icon; /* A path, see gfx/path.h, or NULL. */
    uint8_t group;       /* 0, SHELL_GAMES or SHELL_EMULATORS. */
    const char *id;      /* LIVE_ID bytes, or NULL. Cards and the list that plays go by it. */
} shell_app_t;

typedef struct {
    /* Fills in app `i` of `count`. The strings and the icon stay valid until shell_apps. */
    void (*app)(int i, const char *language, shell_app_t *out);
    uint8_t count; /* At most SHELL_APPS_MAX. */
    /* What the build can do. Without them their rows, steps and tiles do not appear. */
    bool wifi, bluetooth;
    bool store;  /* The store of apps on the network. */
    bool portal; /* The portal over Wi-Fi. link_t has the one over USB. */
    const char *version;
    const link_t *link;
    const live_play_t *play; /* Or NULL. */
    /* The cover of app `i`, SHELL_COVER_BYTES: where it lies, or read into `room` when that is not
     * NULL. NULL when it has none or cannot be had. Asked when the chosen game changes, with
     * `room`, and for the small covers of the others on every frame, without. Or NULL. */
    const uint8_t *(*cover)(int i, uint8_t *room);
    /* Seconds app `i` was played, 0 before the first time. Asked when the chosen game changes. Or
     * NULL. */
    uint32_t (*played)(int i);
    /* The last error: what stopped, an app's id or nothing for the system, and its report in short
     * lines. False when there is none. Asked while its row or its page shows. Or NULL, and there is
     * no row. */
    bool (*error)(char id[LIVE_ID], char report[SHELL_REPORT]);
    /* The notifications, which the shell shows, marks as read, takes away and mutes. Or NULL,
     * and there are none. */
    inbox_t *inbox;
    /* The cover that the Store shows for an app by its id, or NULL. Or NULL, and none has one. */
    const ui_store_cover_t *(*store_cover)(const char *id);
} shell_config_t;

/* The tags of the system's own notifications, which decide about the icon and where Enter leads. */
enum { SHELL_SAYS_BATTERY = 1, SHELL_SAYS_EMPTY, SHELL_SAYS_STOPPED };

/* Launcher styles, in the order stored in settings. */
enum { SHELL_ICONS_CLASSIC, SHELL_ICONS_DARK, SHELL_ICONS_LIGHT, SHELL_ICON_STYLES };

/* What the system keeps for the shell. */
typedef struct {
    char language[3];   /* A code such as "pl". */
    uint8_t brightness; /* 1 to 10. */
    uint8_t volume;     /* 0 to 10. */
    uint8_t screen_off; /* 0 to 4: after 30 s, 1, 2 or 5 min, or never. */
    uint8_t city;       /* The time zone, see cities.h. */
    bool clock_24;
    bool automatic; /* The network or a computer keeps the clock right. */
    bool done;      /* The first start is over. */
    /* The switches of the radios. The shell shows those in link_t, and the caller changes both when
     * it carries out LINK_WIFI and LINK_BLUETOOTH. */
    bool wifi, bluetooth;
    uint8_t face; /* The look of quiet home, a ui_look_t, SHELL_WEATHER or SHELL_AGENDA. */
    bool always_on; /* A dim clock instead of a black screen after the timeout. */
    uint8_t icon_style; /* SHELL_ICONS_CLASSIC, SHELL_ICONS_DARK or SHELL_ICONS_LIGHT. */
} shell_settings_t;

/* A request as it was asked. The password is not in it: it stays in the field until it is taken. */
typedef struct {
    uint8_t ask; /* A link_ask_t. */
    bool on;
    link_name_t name;
    uint8_t device, app;
    union {
        int64_t utc;
        link_store_request_t store;
    };
} shell_asked_t;

/* What the shell asks of the list that plays and of the sound, through shell_told. */
typedef enum {
    SHELL_PAUSE,
    SHELL_RESUME,
    SHELL_PREVIOUS,
    SHELL_NEXT,
    SHELL_ALERT, /* A card has ended with an alert: a sound to hear. */
} shell_told_t;

/* A card an app left, as the shell keeps it. */
typedef struct {
    char id[LIVE_ID]; /* Of the app. Zeros for a free place. */
    char title[SHELL_CARD_TEXT + 1], line[SHELL_CARD_TEXT + 1], alert[SHELL_CARD_TEXT + 1];
    const uint16_t *picture; /* 96 x 96, readable while the card is kept, or NULL. */
    uint16_t colour;
    bool done;          /* It ended with an alert, which it shows until it is dismissed. */
    int64_t start, end; /* As `now`. 0 for both: it stays. */
} shell_card_t;

/* Which picture a place of the picture memory holds. */
typedef struct {
    const void *source; /* The picture, or NULL for one the system draws. */
    int32_t value;      /* The seconds left on a ring, or the letter that stands for the picture. */
    uint16_t colour;
    bool ring;
} shell_shown_t;

typedef enum {
    SHELL_HOME,
    SHELL_LAUNCHER,
    SHELL_SEARCH,
    SHELL_SETTINGS,
    SHELL_SETUP,
    SHELL_STORE,
    SHELL_NOTICES,
} shell_screen_t;

/* The shelves of the Store: featured apps, updates and new apps, then one for each category. */
enum { SHELL_SHELVES = 3 + LINK_CATEGORIES };

/* The Store, see store.c. */
typedef struct {
    link_store_request_t request;
    uint8_t view, app, button;              /* What shows, the app it is about, its button. */
    uint8_t order[LINK_APPS_MAX], count;    /* Every app, by name. */
    uint8_t shelf, chosen[SHELL_SHELVES];   /* The shelf that shows, and the place kept on each. */
    uint8_t row;                            /* Of a list: what search found, or what can go. */
    uint8_t queue[(LINK_APPS_MAX + 7) / 8]; /* The updates of a run, as places in `order`. */
    uint8_t turn, cut;   /* The one of them installed now, and downloads cut in a row before it. */
    uint8_t why, lacks;  /* Why one was not updated, and which. */
    bool menu : 1;       /* The list of shelves is open. */
    bool failed : 1;     /* One of a run was not updated. */
    bool lacks_card : 1; /* The room it needs is on the card. */
    bool removing : 1, room : 1; /* An app goes, and it goes to make room. */
    bool freed : 1;              /* One has gone, and more has to. */
    bool lift : 1;               /* The result of a run has not been drawn yet. */
    uint8_t menu_from;           /* The shelf that showed when it opened. */
    int8_t rise, slide; /* Where the row and the artwork began, in pixels, to come with the sky. */
    uint32_t need_kb, most_kb;
    /* Places on the shelf, pixels, 0 to 1, 0 to 1. */
    ui_spring_t focus, along, sky, menu_in;
    const gfx_backdrop_t *to; /* The backdrop goes there from store_sky.from. */
} shell_store_t;

typedef struct {
    const shell_config_t *config;
    shell_settings_t settings;
    os_forecast_t forecast; /* The last complete forecast. */
    uint8_t screen, back; /* `back` is where search returns to. */
    bool changed;         /* The settings, since shell_changed. */

    bool dialog_open;
    uint8_t asking; /* What the shell's own dialog is about, 0 for the caller's. */
    ui_dialog_t dialog;
    int8_t answer; /* See shell_answer. */
    int64_t again; /* Until then a dialog with `twice` asks for Enter again, else 0. */

    /* Sorted by the localized name of each app or its tile, then by name within a tile. */
    uint8_t order[SHELL_APPS_MAX];
    uint8_t apps, group; /* Zero in the main row, otherwise the group with its covers open. */
    shell_group_t groups[SHELL_GROUPS];
    uint32_t selected_id, found_id; /* Of what the launcher and search select, see launcher.c. */
    ui_spring_t launcher;           /* Its target is the place of the selected tile in the row. */
    /* The Games screen, while `group` is set: how far its row has moved in pixels, and the chosen
     * game's cover and time, or -2 in `cover_of` for none yet. */
    ui_spring_t games_row;
    int16_t cover_of;
    const uint8_t *cover;
    uint32_t played;
    union { /* Home and Games fill theirs for every frame. The Store clears its own as it opens. */
        ui_home_layers_t layers;
        ui_games_layers_t games_layers;
        ui_store_layers_t store_layers;
    };
    ui_spring_t scroll; /* Of the page on top, or the side of the card on the screen of the drive. */

    /* Settings and the first start: pages, the row selected on each, and an editor over them. */
    uint8_t depth, step, edit;
    uint8_t pages[SHELL_DEPTH], rows[SHELL_DEPTH];

    /* The network or device chosen, asked about or being joined, and how the list of networks
     * keeps it when the list changes. */
    link_name_t network;
    uint8_t device;   /* The paired device asked about. */
    link_name_t held; /* The network the list keeps selected, */
    uint8_t keep;     /* or how else it keeps its selection. */
    bool unlocked;    /* The network needs no password. */
    uint8_t joining;  /* 0, asked, or failed: 2 + a link_reason_t. */
#if S3_VENDOR_ON
    uint8_t refused;  /* The number with LINK_REFUSED. */
#endif
    bool pairing;     /* Pairing has begun while the code is shown. */
    bool clock_typed; /* The first start took the time by hand. */
    uint8_t guess;    /* The city the list of time zones starts with. */

    /* A password or a name of a network, or the date and time being set. */
    union {
        char field[LINK_PASSWORD_MAX + 1];
        char store_wanted[16]; /* App to open when the list arrives. */
        char muting[LIVE_ID];  /* The app the dialog about it is about. */
    };
    uint8_t field_len, cursor; /* In bytes. */
    union {
        int16_t clock[5]; /* Hours, minutes, day, month and year. */
        struct {
            uint32_t says; /* What the screen shows, to draw it again only when that changes. */
            uint8_t asked; /* A request the state does not show yet. */
            bool stop;     /* Enter stops the music too: the screen has said so. */
        } drive;           /* The card as a USB drive, see drive.c. */
        struct {
            uint32_t until;           /* At the start it goes on then, in ms of `now`. 0: it waits. */
            uint8_t row, top;         /* Of the list. */
            uint8_t state, view;      /* The state that the page has followed, and the question. */
            uint8_t about, pick : 1;  /* The dialog, and which of two choices is selected. */
            bool start : 1;           /* The desktop has not been shown yet. */
            bool update : 1;          /* It opened in place of the update's page. */
        } guest;           /* The choice of system, see guest.c. */
    };
    uint8_t part, digits;      /* Which of them, and how many digits are typed into it. */
    uint8_t trying;            /* The look of home being chosen. */
    bool touched;

    shell_store_t store;

    uint8_t notice;       /* The row selected in Notifications, */
    uint16_t notice_held; /* and the one there, 0 for the last row, that clears all. */

    char typed[2 * SHELL_TYPED_MAX + 1];
    uint8_t typed_len;
    uint8_t found[SHELL_FOUND_MAX]; /* See SHELL_ROWS, or cities. */
    uint8_t found_count, found_selected;
    bool suggestion : 1; /* The one found is a guess at a typo. */
    bool cities : 1;     /* What search looks for. */
    uint8_t boot : 2;    /* Page opened from the boot menu, until leaving Settings. */

    uint8_t battery, wifi;
    int64_t utc; /* Microseconds since 1970 in UTC when `now` was 0. */
    bool clock_known;

    int open; /* An app to open, or -1. */
    shell_asked_t asked[SHELL_ASKED_MAX];
    uint8_t asked_count;
    bool ask_on;     /* For the next request. */
    int64_t ask_utc; /* For the next request. */
    int64_t due;     /* When the next frame is needed. */
    int16_t drawn_x0, drawn_x1;

    /* What runs, newest first: the place of a card, or SHELL_CARDS for the list that plays. */
    shell_card_t cards[SHELL_CARDS];
    uint8_t things[SHELL_THINGS], thing_count, front;
    bool playing;            /* The list is among the things. */
    uint32_t list_seen;      /* What of it shows, to draw it again only when that changes. */
    bool controls;           /* Beside the front card instead of the clock. */
    int8_t pressed;          /* The key of the controls just pressed, -1 or 1, 0 for none. */
    int64_t pressed_until;   /* Its grey disc shows until then. */
    uint8_t from;            /* While cards switch, the one that goes, else SHELL_THINGS. */
    bool backwards;          /* It slides away to the right. */
    int64_t switched_at;     /* When the switch began. */
    int16_t over;            /* The app in front, -1 for none. */
    uint8_t strip;           /* The thing in the strip over it, else SHELL_THINGS. */
    uint8_t previous_volume; /* Last nonzero level before mute. */
    uint16_t volume_code;    /* The most recent press owns repeats even if Fn is released. */
    int64_t strip_at;        /* When the strip began to slide in. */
    int64_t volume_until;    /* The volume shows until then. */
    uint8_t told[SHELL_TOLD_MAX], told_count;
    /* Keys whose press the shell took, so that their release does not reach an app either. */
    uint16_t keys_down[SHELL_KEYS_DOWN];
    uint8_t down_count;

    /* Picture memory the caller lends, and what each place of it holds: two pictures and an edge
     * on home, or a small picture and a picture over an app. */
    uint16_t *lent;
    size_t lent_size;
    shell_shown_t shown[3];
    uint8_t shown_thing[3];
    union { /* The Store has its own there, and home makes both again after it. */
        gfx_backdrop_t backdrops[2];
        struct {
            gfx_backdrop_t from, now; /* What it goes from, and what shows. */
        } store_sky;
    };
    gfx_round_t sheet;
    gfx_picture_t above;
    bool coloured; /* The last frame had a background or pictures. */

    /* An app being copied from the memory card: how far, or -1, and what it is. */
    int8_t copying;
    const char *copying_name;
    const uint8_t *copying_icon;
} shell_t;

/* Home, or the first start until it is done. Without a time until shell_time gives one. */
void shell_start(shell_t *sh, const shell_config_t *config, const shell_settings_t *settings);

/* The list of apps has changed, and has `count` of them now. */
void shell_apps(shell_t *sh, int count);

/* Facts from outside. Nothing is drawn again when they do not change what is shown. */
void shell_status(shell_t *sh, uint8_t battery, uint8_t wifi_bars);
void shell_link(shell_t *sh);

/* Microseconds since 1970 in UTC at `now`, or SHELL_TIME_UNKNOWN. */
void shell_time(shell_t *sh, int64_t utc, int64_t now);

/* While the system asks about an unresponsive app, only these keys go to shell_key. */
bool shell_volume_shortcut(const shell_t *sh, os_key_t key);

/* Returns whether the shell took the key. Over an app it takes only the keys of the volume, Fn
 * with -, = or M, and every key pressed while the strip shows. A release or a repeat goes where its
 * press went, also when the app came or the strip went in between. */
bool shell_key(shell_t *sh, os_key_t key, int64_t now);

/* Shows Notifications, as Fn+N does. Not in the first start and not while a computer has the card.
 * An app in front has to be closed first. */
void shell_open_notices(shell_t *sh);
/* The Store at the page of this app, once its list has come. The list stays when it does not have the
 * app. */
void shell_open_store(shell_t *sh, const char *id);
bool shell_notices_shown(const shell_t *sh);
/* "3 new notifications", in the plural form the language has for it. */
const char *shell_unread_text(const char *language, char *out, size_t size, int count);

/* The name on the Portal switch and in requests to turn it off. */
const char *shell_portal_title(const char *language, bool wifi);

/* The notifications have changed. */
void shell_notices(shell_t *sh);

/* A short press of G0. Over an app it shows the strip with what runs in the background, then the
 * next thing, then hides it. */
void shell_button(shell_t *sh, int64_t now);

/* The app at `app` is in front now, or none with -1. Over an app, shell_draw draws only the strip
 * and the volume, and leaves `app` of the scene to the caller. */
void shell_over(shell_t *sh, int app);

/* The list that plays has changed. */
void shell_played(shell_t *sh);

/* The card of the app with the id `id`, or NULL to take it away. The shell copies the texts. The
 * picture has to stay readable while the card is kept. */
void shell_card(shell_t *sh, const char id[LIVE_ID], const os_card_t *card, int64_t now);

/* The flash of the app with the id `id` is about to change: its card stops reading its picture and
 * shows the ring or the letter instead. */
void shell_forget(shell_t *sh, const char id[LIVE_ID]);

/* A request about the list that plays or the sound, once each. False for nothing. */
bool shell_told(shell_t *sh, shell_told_t *out);

/* Pixels of picture memory the shell wants now: 0, UI_THUMB * UI_THUMB + SHELL_PICTURE for the
 * strip, 2 * SHELL_PICTURE + SHELL_EDGE on home with something running, or SHELL_COVER_BYTES / 2
 * on the Games screen. */
size_t shell_wants(const shell_t *sh);

/* Lends that memory, aligned to 4 bytes, or takes it back with NULL. Without it pictures are not
 * drawn. */
void shell_lend(shell_t *sh, uint16_t *pixels, size_t size);

/* The chosen game still missing its cover, or -1. A cover that arrives later is copied into the
 * picture memory only while the same game is chosen. */
int shell_cover_wanted(const shell_t *sh);
void shell_cover_ready(shell_t *sh, int i, const uint8_t *cover);

/* Where the keys of the shell type: nowhere, on a screen where a letter begins a search, in search,
 * or in a field, each with a number of its own from SHELL_TEXT_FIELD on. */
enum { SHELL_TEXT_NONE, SHELL_TEXT_BEGINS, SHELL_TEXT_SEARCH, SHELL_TEXT_FIELD };
unsigned shell_text(const shell_t *sh);

/* The shell wants characters from the keys that are arrows too, as an app does with os_typing. */
bool shell_typing(const shell_t *sh);
/* An editor for a password or a code is open: no picture of the screen is taken. */
bool shell_secret(const shell_t *sh);

/* The caller can refresh the storage counters when this page opens. */
bool shell_device_shown(const shell_t *sh);
bool shell_memory_shown(const shell_t *sh);
/* The motion sensor runs while its page shows, and an update from the card goes on. */
bool shell_motion_shown(const shell_t *sh);
bool shell_update_shown(const shell_t *sh);
bool shell_error_shown(const shell_t *sh);

/* Back to home from anywhere, as when G0 is held. The first start goes back to its beginning. */
void shell_go_home(shell_t *sh);

/* The app the user chose since the last call, or -1. The caller opens it or calls shell_refuse. */
int shell_open(shell_t *sh);

/* What the shell asks of the radios and the clock, once each, into `out`. False for nothing. The
 * caller wipes the password from `out` when it is done with it. The shell keeps it in the field
 * until the network is joined, another network is chosen, or settings or the first start are
 * left. */
bool shell_request(shell_t *sh, link_request_t *out);

/* An app chosen from the memory card is being copied to the device: `percent` of it, with its name
 * and icon, which stay the caller's. -1 once it is over. The caller draws, as the copy holds the
 * screen task. */
void shell_copying(shell_t *sh, const char *name, const uint8_t *icon, int percent);

/* Shows why the app cannot be opened. The strings stay the caller's and must stay valid. */
void shell_refuse(shell_t *sh, const ui_dialog_t *dialog);
/* The same instead of lending the card, once shell_request asked for that. */
void shell_refuse_drive(shell_t *sh, const ui_dialog_t *dialog);

/* At the start, before the first picture: the choice of system, or with `back` why the other one
 * ended. The choice goes on to home by itself after 10 seconds without a key. */
void shell_choose(shell_t *sh, bool back, int64_t now);
typedef enum { SHELL_BOOT_NONE, SHELL_BOOT_MENU, SHELL_BOOT_FILES, SHELL_BOOT_SETTINGS } shell_boot_t;
/* Resume a choice from the loader, after any unlock. Esc returns one level. */
void shell_boot(shell_t *sh, shell_boot_t page, int64_t now);
/* Those seconds have run out, and the page has asked to be closed. Before each shell_draw. */
bool shell_choice_over(shell_t *sh, int64_t now);
/* Instead of the page that LINK_GUEST_OPEN asked for. */
void shell_refuse_guest(shell_t *sh, const ui_dialog_t *dialog);

/* The choice taken in the last dialog of the caller, 0 or 1, once. -1 when there is none, or it
 * was left with Esc. */
int shell_answer(shell_t *sh);

/* How long a game was played, such as "2 h 10 min", into `out`. "1 min" for less than a minute,
 * and NULL for 0. */
const char *shell_played_text(const char *language, char *out, size_t size, uint32_t seconds);

/* Draws the whole screen again, as after an app had it. */
void shell_redraw(shell_t *sh);

/* True once after the settings changed. The caller applies and stores sh->settings. */
bool shell_changed(shell_t *sh);

/* 0 to 255. */
uint8_t shell_backlight(const shell_t *sh);

/* How long the screen stays on without a key, in microseconds. INT64_MAX for always. */
int64_t shell_screen_off(const shell_t *sh);

/* A clock with no app content. Returns the next minute, or INT64_MAX without a time. */
int64_t shell_idle_clock(const shell_t *sh, gfx_surface_t *s, int64_t now);

/* The quiet home for a locked screen, on a clear surface: its look, the clock and the battery with
 * a closed lock. Nothing of an app, a card or the list that plays. Changes nothing in `sh`. */
void shell_locked(const shell_t *sh, gfx_surface_t *s, int64_t now);
/* The time in the owner's city as the status bar has it, or NULL while it is not known. */
const char *shell_clock(const shell_t *sh, char out[9], int64_t now);
/* When the next frame is needed: at or before `now` for at once, INT64_MAX for never. */
int64_t shell_due(const shell_t *sh);

/* Draws the frame that will be visible at `at` into the white layer `s`, which holds the previous
 * frame. Clears what that frame drew, and leaves in the dirty columns of `s` what has to be sent,
 * in multiples of 8. The rest of the scene stays valid until the next call: the background and
 * the pictures of home, and the sheet under the volume or the strip. Over an app with nothing
 * over it, the scene has no white layer. Cards that have ended go away here. */
void shell_draw(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at);
