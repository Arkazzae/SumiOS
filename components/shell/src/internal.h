/* What the screens of the shell share. Each screen is in a file of its own. */
#pragma once

#include <string.h>

#include "find.h"
#include "shell/cities.h"
#include "shell/shell.h"
#include "text.h"
#include "ui/list.h"

#define MINUTE_US (60 * 1000000LL)

enum { VISIBLE_ROWS = 4 };

/* Pages of settings. The first start shows some of them too. */
enum {
    PAGE_MAIN,
    PAGE_WIFI,
    PAGE_BLUETOOTH,
    PAGE_TIME,
    PAGE_LANGUAGE,
    PAGE_DEVICE,
    PAGE_NETWORKS,
    PAGE_ZONES,
    PAGE_UPDATE,
    PAGE_PORTAL,
    PAGE_DISPLAY,
    PAGE_MOTION,
    PAGE_ERROR,
    PAGE_LOCK,
    PAGE_NOTICES,
    PAGE_MEMORY, PAGE_FLASH, PAGE_RAM, PAGE_SD,
};

/* What Enter, Left and Right do on a row. */
enum { KIND_PAGE, KIND_SWITCH, KIND_STEPS, KIND_ACTION, KIND_VALUE };

/* What a row is. The rows of the main page come first, in their order there. */
enum {
    ROW_WIFI,
    ROW_BLUETOOTH,
    ROW_INTERNET, /* Only where the system can show what apps may contact. */
    ROW_ACCOUNTS, /* And where it can ask for their accounts. */
    ROW_BRIGHTNESS,
    ROW_VOLUME,
    ROW_NOTICES,
    ROW_DISPLAY,
    ROW_LOCK, /* Only where the system can lock. */
    ROW_TIME,
    ROW_LANGUAGE,
    ROW_DEVICE,
    ROW_UPDATE,
    ROW_PORTAL, /* Hides without a portal, as the first two do without their radio. */
    ROW_DRIVE,  /* Only where the card can be given away. */
    ROW_GUEST,  /* And where another firmware can start. */
    ROW_MEMORY,
    ROWS_MAIN,
    ROW_WIFI_SWITCH = ROWS_MAIN,
    ROW_KNOWN,
    ROW_ADD,
    ROW_BLUETOOTH_SWITCH,
    ROW_PAIRED,
    ROW_PAIR,
    ROW_AUTOMATIC,
    ROW_SYNC,
    ROW_CLOCK,
    ROW_ZONE,
    ROW_CLOCK_24,
    ROW_FACE,
    ROW_SCREEN_OFF,
    ROW_ALWAYS_ON,
    ROW_ICON_STYLE,
    ROW_LANGUAGE_CODE,
    ROW_BATTERY,
    ROW_FREE,
    ROW_CARD,
    ROW_VERSION,
    ROW_TEST_VERSIONS,
    ROW_ERASE,
    ROW_MEMORY_VALUE, ROW_MEMORY_REFRESH, ROW_MEMORY_FORMAT,
    ROW_LOOKING,
    ROW_NETWORK,
    ROW_OTHER,
    ROW_WITHOUT,
    ROW_CITY,
    ROW_PORTAL_SWITCH,
    ROW_PORTAL_USB,
    ROW_PORTAL_SHOW, /* The address and the code. */
    ROW_PORTAL_WHY,  /* A note or a reason it turned itself off. */
    ROW_PORTAL_VIEW,
    ROW_SCRIPT,
    ROW_CHIP,
    ROW_SCREEN,
    ROW_KEYBOARD,
    ROW_MOTION,
    ROW_ERROR,
    ROW_AXIS,
    ROW_OUTSIDE, /* Only where apps from outside SumiOS may start. */
    ROW_PIN_SET,
    ROW_PIN_NOTE,
    ROW_LOCK_WHEN,
    ROW_PIN_CHANGE,
    ROW_PIN_OFF,
    ROW_QUIET,
    ROW_SOUND,
    ROW_MUTED,
};

/* Editors over a page. */
enum {
    EDIT_NONE,
    EDIT_PASSWORD,
    EDIT_NAME,
    EDIT_CLOCK,
    EDIT_PAIRING,
    EDIT_FACE,
    EDIT_PORTAL,
    EDIT_DRIVE,
    EDIT_GUEST,
    EDIT_BOOT,
};

/* Steps of the first start. */
enum { STEP_LANGUAGE, STEP_NETWORKS, STEP_PASSWORD, STEP_CLOCK, STEP_ZONE, STEP_KEYS };

/* The shell's own dialogs. */
enum { ASK_NONE, ASK_NETWORK, ASK_DEVICE, ASK_ERASE, ASK_DRIVE, ASK_MUTE, ASK_GUEST, ASK_REMOVE, ASK_STORE,
       ASK_FORMAT };

/* How the list of networks keeps its selection when it changes. */
enum { KEEP_FIRST, KEEP_NETWORK, KEEP_LAST };

typedef struct {
    ui_row_t row;
    uint8_t kind, what, arg; /* `arg`: a page to open, or which network, language or city. */
    char value[24];
    char name[LINK_NAME_MAX + 1];
} item_t;

/* shell.c */
int clamp(int v, int lo, int hi);
const char *say(const shell_t *sh, text_t id);
void redraw(shell_t *sh);
void go(shell_t *sh, shell_screen_t screen);
void ask(shell_t *sh, link_ask_t what);
void change(shell_t *sh);
ui_status_t status(const shell_t *sh, const char *left);
int32_t utc_minutes(const shell_t *sh, int64_t at);
int32_t local_minutes(const shell_t *sh, int64_t at);
const char *clock_text(const shell_t *sh, char out[9], int minutes);
const char *city_time(const shell_t *sh, char out[9], int city, int64_t at);
bool type_into(char *text, uint8_t *len, int max, os_key_t key);
void wipe(shell_t *sh);
bool same_name(const link_name_t *a, const link_name_t *b);
const char *name_text(char out[LINK_NAME_MAX + 1], const link_name_t *name);
/* A paired device by its name, or by its place when it has none. */
const char *device_text(const shell_t *sh, char out[LINK_NAME_MAX + 1], int device);

/* search.c */
void start_search(shell_t *sh, os_key_t key, bool cities);
/* After the list of apps changed under an open search. */
void search_again(shell_t *sh);
void search_key(shell_t *sh, os_key_t key, int64_t now);
void draw_search(const shell_t *sh, gfx_surface_t *s, int64_t at);
int item_count(const shell_t *sh);

/* settings.c */
text_t row_text(int what);
const gfx_icon_t *row_icon(int what);
bool item(const shell_t *sh, int page, int i, item_t *it, int64_t at);
int items(const shell_t *sh, int page);
void open_page(shell_t *sh, int page, int row);
void open_row(shell_t *sh, int what);
void page_back(shell_t *sh);
void page_key(shell_t *sh, os_key_t key, int64_t now);
void page_link(shell_t *sh);
void choose_city(shell_t *sh, int city, int64_t now);
/* A dialog of the shell's own, with `selected` chosen. `body` is a text_t or 0. */
void open_dialog(shell_t *sh, int asking, const char *title, text_t body, text_t first,
                 text_t second, int selected);
void answer_dialog(shell_t *sh, int choice);
void draw_page(const shell_t *sh, gfx_surface_t *s, int64_t at);

/* update.c: the page of a system update. */
void update_key(shell_t *sh, os_key_t key);
void draw_update(const shell_t *sh, gfx_surface_t *s);

/* error.c: the page of the last error, and the name of what stopped into `out` when no app has the
 * id. NULL without an error. */
void draw_error(const shell_t *sh, gfx_surface_t *s);
const char *error_name(const shell_t *sh, char out[LIVE_ID]);

/* settings.c, the web portal: "https://192.168.1.23" including a terminator. */
const char *portal_address(const link_portal_t *p, char out[24]);
/* Why the portal turned itself off, as a text_t. */
text_t portal_why(const link_t *link);

/* drive.c: the card as a USB drive. */
void open_drive(shell_t *sh);
void drive_key(shell_t *sh, os_key_t key);
void drive_link(shell_t *sh);
/* The computer has the card, or is about to: nothing leads out of the screen. */
bool drive_holds(const shell_t *sh);
/* The owner takes the card back, whatever the computer is doing. */
void drive_take(shell_t *sh);
void draw_drive(shell_t *sh, gfx_surface_t *s, int64_t at);

/* guest.c: the choice of system. `why` as with LINK_GUEST_OPEN. */
void open_guest(shell_t *sh, int why);
void guest_key(shell_t *sh, os_key_t key, int64_t now);
void guest_link(shell_t *sh);
void guest_answer(shell_t *sh, int choice);
/* The title of its dialogs, into `out`. */
void guest_dialog(const shell_t *sh, ui_dialog_t *d, char *out, size_t size);
/* Something is read or written, or it restarts: only Esc leads out, by stopping it. */
bool guest_holds(const shell_t *sh);
int64_t guest_due(const shell_t *sh, int64_t at);
void draw_guest(const shell_t *sh, gfx_surface_t *s, int64_t at);

/* store.c: the apps of the official source. */
void open_store(shell_t *sh);
/* Lets the list go, and stops what is being installed. */
void close_store(shell_t *sh);
void store_key(shell_t *sh, os_key_t key, int64_t now);
void store_link(shell_t *sh);
void store_remove_app(shell_t *sh);
unsigned store_text(const shell_t *sh);
void draw_store(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at);
bool store_settled(const shell_t *sh, int64_t at);
/* The title and the body of the store's own dialogs, into `out` of 192 bytes. */
void store_dialog(const shell_t *sh, ui_dialog_t *d, char *out);

/* editors.c */
void open_editor(shell_t *sh, int edit, int64_t now);
void set_clock(shell_t *sh, int32_t local, int64_t now);
void editor_key(shell_t *sh, os_key_t key, int64_t now);
void editor_link(shell_t *sh);
text_t wifi_why(uint8_t reason); /* Of a link_reason_t about Wi-Fi. */
void draw_editor(const shell_t *sh, gfx_surface_t *s);

/* setup.c */
void setup_start(shell_t *sh);
void setup_next(shell_t *sh);
void setup_back(shell_t *sh);
void setup_key(shell_t *sh, os_key_t key, int64_t now);
void draw_step_page(const shell_t *sh, gfx_surface_t *s, ui_list_t *list, ui_row_t *selected,
                    int64_t at);
void draw_setup(const shell_t *sh, gfx_surface_t *s, int64_t at);

/* home.c */
bool home_key(shell_t *sh, os_key_t key, int64_t now);
void draw_home(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at);
/* The look `face` of quiet home, with `notice` where that look puts one. */
void draw_quiet(const shell_t *sh, gfx_surface_t *s, int64_t at, int face, const char *notice);
/* How many notifications are unread, 0 without them. */
int unread(const shell_t *sh);
/* The cities of the Cities look, by their numbers in cities.h. */
enum { HOME_WORLD = 4 };
extern const uint8_t home_world[HOME_WORLD];

/* Choosing the look in settings, with the look itself on the screen. */
void face_key(shell_t *sh, os_key_t key);
/* The short date for the status bar, such as "Thu 17 Dec", or NULL while the clock is not known. */
const char *short_date(const shell_t *sh, char out[32], int64_t at);

/* The day and the month in three letters, such as "17 Dec". */
const char *short_day(const shell_t *sh, char out[32], int32_t days);

/* notices.c: the notifications. */
void notices_key(shell_t *sh, os_key_t key, int64_t now);
void draw_notices(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at);
/* The name of the app with the id, or the id while the app is not there. */
const char *notices_app(const shell_t *sh, const char *id);
void notices_mute(shell_t *sh);

/* live.c: what runs in the background. A thing is the place of a card, or THING_LIST. */
enum { THING_LIST = SHELL_CARDS, THING_NONE = SHELL_THINGS };
/* Cards that have ended go away, or show their alert. */
void live_expire(shell_t *sh, int64_t now);
/* The keys of the volume. */
bool volume_key(shell_t *sh, os_key_t key, int64_t now);
void mute_volume(shell_t *sh, int64_t now);
/* Keys on home with something running: the controls, switching cards and pausing. */
bool live_key(shell_t *sh, os_key_t key, int64_t now);
/* Over an app. False when the app gets the key. */
bool over_key(shell_t *sh, os_key_t key, int64_t now);
/* Home beside what runs, its pictures and its background. */
void draw_live(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, const char *time, int64_t at);
/* The strip over an app. */
void draw_over(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at);
/* The next time something that runs changes the screen, INT64_MAX for never. */
int64_t live_due(const shell_t *sh, int64_t at);

/* launcher.c. An entry is one of the caller's apps or a tile, as in found[]. */
shell_app_t app_of(const shell_t *sh, int app);
uint32_t entry_id(const shell_t *sh, int entry);
/* `icon` holds the icon of an app while the result is used. */
ui_app_t entry_tile(const shell_t *sh, int entry, gfx_icon_t *icon, const char **color_id);
/* The place among `n` of the row, or of `found` when it is not NULL, whose id is `held`: the
 * nearest to `old` when there are more, and else `old` within them. */
int recognise(const shell_t *sh, uint32_t held, int old, int n, const uint8_t *found);
void launcher_start(shell_t *sh);
/* Sorts again, after the language or the list changed, and keeps what is selected. */
void list_apps(shell_t *sh);
void choose_entry(shell_t *sh, int entry);
void launcher_key(shell_t *sh, os_key_t key, int64_t now);
/* The row of tiles. The Games screen is drawn by draw_games. */
void draw_launcher(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at);
/* The places of the row that shows, the Games screen's included, and what is at each. */
int row_count(const shell_t *sh);
int row_entry(const shell_t *sh, int place);
/* Keeps the id of what the row selects. */
void hold(shell_t *sh);
/* From the Games screen back to its tile. */
void leave_games(shell_t *sh);

/* games.c: the Games screen, while sh->group is set. Its places are those of the row. */
enum { GAMES_NONE = -2 }; /* In sh->cover_of: nothing asked of the caller yet. */
/* The row moves to show the selected place whole, or is there at once for a negative `now`. */
void games_follow(shell_t *sh, int64_t now);
void games_key(shell_t *sh, os_key_t key, int64_t now);
/* Asks the caller for the cover and the time of the chosen game, when it has changed. */
void games_load(shell_t *sh);
void draw_games(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at);
bool games_settled(const shell_t *sh, int64_t at);
