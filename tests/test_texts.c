/* The texts of the shell in every language there is: each fits where it is shown. */
#include <limits.h>
#include <string.h>

#include "gfx/assets.h"
#include "gfx/font.h"
#include "gfx/number.h"
#include "shell/cities.h"
#include "shell/shell.h"
#include "test.h"
#include "text.h"
#include "ui/theme.h"

/* Where a text is shown, with the room in pixels from components/ui/src. */
typedef enum {
    TITLE,  /* list.c and setup.c, the title of a screen. */
    MAIN,   /* list.c, a row with an icon and its value at the right. */
    FOUND,  /* A row of the main page that is also a result in search.c. */
    ROW,    /* list.c, a row without an icon. */
    VALUE,  /* list.c, the value of a row. */
    KIND,   /* search.c, what a result is. */
    LINE,   /* search.c and setup.c, a line of text across the screen. */
    NOTICE, /* home.c, the line below the clock. */
    QR,     /* setup.c, beside the code of the portal. */
    HINT,   /* setup.c, in an empty field. */
    KEY,    /* setup.c, what a key does. */
    LAYOUT, /* setup.c, the same beside two keys. */
    BUTTON, /* setup.c, the button at the bottom. */
    CHOICE, /* dialog.c, a button of a dialog with two. */
    MONTH,  /* setup.c, the month in the row of the date. */
    HELLO,  /* list.c, the big word of the first start. */
    TILE,   /* launcher.c, the name of a tile, also at the top left of its group and in search.c. */
    DAY,    /* face.c, the name of the day in the Big look. */
    CARD,   /* home.c and strip.c, the line of a card beside its picture or in the strip. */
    PRESS,  /* controls.c and strip.c, the button of a card. */
    HALF,   /* drive.c, the name of a half. */
    DRIVE,  /* drive.c, what happens to the card. */
    UNDER,  /* drive.c, a line under it. */
    TEXT,   /* Not shown on its own: a dialog's title or body, checked in test_dialogs. */
} place_t;

enum { NONE = -1, SWITCH = -2, TIME = -3, NOT_SET_OR_TIME = -4, PERCENT = -5, CHOSEN = -6, AMOUNT = -7 };

/* Values: a text_t, or one of the kinds above. */
static const struct {
    text_t id;
    place_t place;
    int value;
} places[] = {
    {TEXT_LANGUAGE, ROW, NONE},
    {TEXT_HELLO, HELLO, NONE},
    {TEXT_COUNTRY, TEXT, NONE},
    {TEXT_SETTINGS, TITLE, NONE},
    {TEXT_GAMES, TILE, NONE},
    {TEXT_EMULATORS, TILE, NONE},
    {TEXT_PLAY, TEXT, NONE}, /* In test_games. */
    {TEXT_WIFI, MAIN, CHOSEN},
    {TEXT_BLUETOOTH, MAIN, CHOSEN},
    {TEXT_INTERNET, MAIN, NONE}, /* A result too, without the word for a setting. */
    {TEXT_ACCOUNTS, MAIN, NONE},
    {TEXT_BRIGHTNESS, FOUND, PERCENT},
    {TEXT_LOCK, MAIN, TEXT_LOCK_OFF}, /* As above. */
    {TEXT_LOCK, TITLE, NONE},
    {TEXT_LOCK_OFF, VALUE, NONE},
    {TEXT_LOCK_PIN, VALUE, NONE},
    {TEXT_PIN_SET, ROW, NONE},
    {TEXT_PIN_NOTE, ROW, NONE},
    {TEXT_LOCK_WHEN, TEXT, NONE}, /* With what follows, in test_fit. */
    {TEXT_LOCK_DARK, TEXT, NONE},
    {TEXT_LOCK_MINUTE, TEXT, NONE},
    {TEXT_LOCK_FIVE, TEXT, NONE},
    {TEXT_LOCK_START, TEXT, NONE},
    {TEXT_PIN_CHANGE, ROW, NONE},
    {TEXT_PIN_OFF, ROW, NONE},
    {TEXT_NOTICES, MAIN, TEXT_NOTICES_QUIET}, /* As TEXT_INTERNET. */
    {TEXT_NOTICES, TITLE, NONE},
    {TEXT_NOTICES_QUIET, VALUE, NONE},
    {TEXT_NOT_DISTURB, ROW, SWITCH},
    {TEXT_NOTICES_SOUND, ROW, SWITCH},
    {TEXT_NOTICES_EMPTY, TEXT, NONE}, /* In test_notices, with the rest of that screen. */
    {TEXT_NOTICES_EMPTY_LINE, TEXT, NONE},
    {TEXT_NOTICES_CLEAR, TEXT, NONE},
    {TEXT_MUTE, CHOICE, NONE},
    {TEXT_UNMUTE, CHOICE, NONE},
    {TEXT_UNMUTE, VALUE, NONE},
    {TEXT_MUTE_BODY, TEXT, NONE},
    {TEXT_UNMUTE_BODY, TEXT, NONE},
    {TEXT_MUTE_SYSTEM, TEXT, NONE},
    {TEXT_MUTE_FULL, TEXT, NONE},
    {TEXT_NOTICES_APP_GONE, TEXT, NONE},
    {TEXT_VOLUME, FOUND, PERCENT},
    {TEXT_SCREEN_OFF, ROW, CHOSEN},
    {TEXT_DISPLAY, FOUND, CHOSEN},
    {TEXT_HOME_SCREEN, ROW, CHOSEN},
    {TEXT_ALWAYS_ON, ROW, SWITCH},
    {TEXT_ICON_STYLE, ROW, CHOSEN},
    {TEXT_ICONS_CLASSIC, VALUE, NONE},
    {TEXT_ICONS_DARK, VALUE, NONE},
    {TEXT_ICONS_LIGHT, VALUE, NONE},
    {TEXT_TIME, FOUND, NOT_SET_OR_TIME},
    {TEXT_LANGUAGE_TITLE, FOUND, CHOSEN},
    {TEXT_THIS_DEVICE, FOUND, PERCENT},
    {TEXT_WIFI_ON, VALUE, NONE},
    {TEXT_WIFI_OFF, VALUE, NONE},
    {TEXT_BLUETOOTH_OFF, VALUE, NONE},
    {TEXT_NEVER, VALUE, NONE},
    {TEXT_NOT_SET, VALUE, NONE},
    {TEXT_CONNECTED, VALUE, NONE},
    {TEXT_SAVED, VALUE, NONE},
    {TEXT_PAIRED, VALUE, NONE},
    {TEXT_ADD_NETWORK, TITLE, NONE},
    {TEXT_OTHER_NETWORK, TITLE, NONE},
    {TEXT_LOOKING, ROW, NONE},
    {TEXT_WITHOUT_WIFI, ROW, NONE},
    {TEXT_FORGET, CHOICE, NONE},
    {TEXT_CONNECT, CHOICE, NONE},
    {TEXT_PASSWORD, HINT, NONE},
    {TEXT_NETWORK_NAME, HINT, NONE},
    {TEXT_ENTER_CONNECTS, LINE, NONE},
    {TEXT_ENTER_GOES_ON, LINE, NONE},
    {TEXT_ESC_TO_LIST, LINE, NONE},
    {TEXT_CONNECTING, LINE, NONE},
    {TEXT_ESC_STOPS, LINE, NONE},
    {TEXT_WRONG_PASSWORD, LINE, NONE},
    {TEXT_FIX_IT, LINE, NONE},
    {TEXT_OUT_OF_REACH, LINE, NONE},
    {TEXT_NO_ADDRESS, LINE, NONE},
    {TEXT_NO_MEMORY, ROW, NONE},
    {TEXT_NOT_STARTED, ROW, NONE},
    {TEXT_RADIO_BUSY, ROW, NONE},
    {TEXT_SLOW_CLOCK, ROW, NONE},
    {TEXT_WIFI_IS_OFF, ROW, NONE},
    {TEXT_TRY_AGAIN, LINE, NONE},
    {TEXT_ZONE, ROW, CHOSEN},
    {TEXT_ZONE_TITLE, TITLE, NONE},
    {TEXT_SET_TIME, TITLE, NONE},
    {TEXT_DATE_AND_TIME, ROW, NOT_SET_OR_TIME},
    {TEXT_AUTOMATIC, ROW, SWITCH},
    {TEXT_SYNC_NOW, ROW, CHOSEN},
    {TEXT_SYNCED_YESTERDAY, VALUE, NONE},
    {TEXT_CLOCK_24, ROW, SWITCH},
    {TEXT_MONTH_1, MONTH, NONE},
    {TEXT_MONTH_2, MONTH, NONE},
    {TEXT_MONTH_3, MONTH, NONE},
    {TEXT_MONTH_4, MONTH, NONE},
    {TEXT_MONTH_5, MONTH, NONE},
    {TEXT_MONTH_6, MONTH, NONE},
    {TEXT_MONTH_7, MONTH, NONE},
    {TEXT_MONTH_8, MONTH, NONE},
    {TEXT_MONTH_9, MONTH, NONE},
    {TEXT_MONTH_10, MONTH, NONE},
    {TEXT_MONTH_11, MONTH, NONE},
    {TEXT_MONTH_12, MONTH, NONE},
    {TEXT_GOOD_TO_KNOW, TITLE, NONE},
    {TEXT_KEY_HOME, KEY, NONE},
    {TEXT_KEY_BACK, KEY, NONE},
    {TEXT_KEY_SEARCH, KEY, NONE},
    {TEXT_KEY_LAYOUT, LAYOUT, NONE},
    {TEXT_START, BUTTON, NONE},
    {TEXT_ENTER, VALUE, NONE},
    {TEXT_PAIR_DEVICE, TITLE, NONE},
    {TEXT_FIND_ME, LINE, NONE},
    {TEXT_TYPE_CODE, LINE, NONE},
    {TEXT_ESC_STOPS_PAIRING, LINE, NONE},
    {TEXT_BLUETOOTH_NO_MEMORY, LINE, NONE},
    {TEXT_BLUETOOTH_IS_OFF, LINE, NONE},
    {TEXT_DEVICES_FULL, LINE, NONE},
    {TEXT_FORGET_ONE, LINE, NONE},
    {TEXT_BATTERY, ROW, PERCENT},
    {TEXT_FREE_MEMORY, ROW, CHOSEN},
    {TEXT_MEMORY, FOUND, NONE},
    {TEXT_MEMORY_FLASH, ROW, AMOUNT},
    {TEXT_MEMORY_SD, ROW, CHOSEN},
    {TEXT_MEMORY_RAM, ROW, AMOUNT},
    {TEXT_MEMORY_APPS, ROW, AMOUNT},
    {TEXT_MEMORY_FREE, ROW, AMOUNT},
    {TEXT_MEMORY_ROOM, ROW, AMOUNT},
    {TEXT_MEMORY_USED, ROW, AMOUNT},
    {TEXT_MEMORY_TOTAL, ROW, AMOUNT},
    {TEXT_MEMORY_SLOT_A, ROW, AMOUNT},
    {TEXT_MEMORY_SLOT_B, ROW, AMOUNT},
    {TEXT_MEMORY_GUEST, ROW, AMOUNT},
    {TEXT_MEMORY_BOOT, ROW, AMOUNT},
    {TEXT_MEMORY_CRASH, ROW, AMOUNT},
    {TEXT_MEMORY_INDEX, ROW, AMOUNT},
    {TEXT_MEMORY_DATA, ROW, AMOUNT},
    {TEXT_MEMORY_PAGE, ROW, AMOUNT},
    {TEXT_MEMORY_ARENA, ROW, AMOUNT},
    {TEXT_MEMORY_STACK, ROW, AMOUNT},
    {TEXT_MEMORY_REFRESH, ROW, NONE},
    {TEXT_MEMORY_TYPE, ROW, CHOSEN},
    {TEXT_MEMORY_COUNTING, ROW, NONE},
    {TEXT_MEMORY_FOREIGN, ROW, NONE},
    {TEXT_MEMORY_BUSY, ROW, NONE},
    {TEXT_MEMORY_FORMAT, ROW, CHOSEN},
    {TEXT_MEMORY_CONFIRM, TEXT, NONE},
    {TEXT_MEMORY_WARNING, TEXT, NONE},
    {TEXT_MEMORY_ERASE, CHOICE, NONE},
    {TEXT_MEMORY_WRITING, ROW, PERCENT},
    {TEXT_MEMORY_WAIT, ROW, NONE},
    {TEXT_MEMORY_DONE, ROW, NONE},
    {TEXT_MEMORY_CHANGED, ROW, NONE},
    {TEXT_MEMORY_FAILED, ROW, NONE},
    {TEXT_MEMORY_CARD, ROW, CHOSEN},
    {TEXT_NO_CARD, VALUE, NONE},
    {TEXT_NOT_FAT32, VALUE, NONE},
    {TEXT_VERSION, ROW, CHOSEN},
    {TEXT_ERASE, ROW, NONE},
    {TEXT_ERASE_TITLE, TEXT, NONE},
    {TEXT_ERASE_BODY, TEXT, NONE},
    {TEXT_KEEP, CHOICE, NONE},
    {TEXT_ERASE_BUTTON, CHOICE, NONE},
    {TEXT_AGAIN, CHOICE, NONE},
    {TEXT_SET_THE_TIME, NOTICE, NONE},
    {TEXT_APP, KIND, NONE},
    {TEXT_GROUP, KIND, NONE},
    {TEXT_SETTING, KIND, NONE},
    {TEXT_NO_RESULTS, LINE, NONE},
    {TEXT_DID_YOU_MEAN, LINE, NONE},
    {TEXT_NOT_ANSWERING_BODY, TEXT, NONE},
    {TEXT_WAIT, CHOICE, NONE},
    {TEXT_CLOSE, CHOICE, NONE},
    {TEXT_STOPPED_BODY, TEXT, NONE},
    {TEXT_APP_MEMORY_LIMIT, TEXT, NONE},
    {TEXT_REOPEN, CHOICE, NONE},
    {TEXT_TOO_NEW, TEXT, NONE},
    {TEXT_TOO_OLD, TEXT, NONE},
    {TEXT_OK, CHOICE, NONE},
    {TEXT_UPDATE, FOUND, CHOSEN},
    {TEXT_PORTAL, FOUND, CHOSEN},
    {TEXT_PORTAL_USB, ROW, NONE},
    {TEXT_PORTAL_WIFI, ROW, NONE},
    {TEXT_PORTAL_INACTIVE, VALUE, NONE},
    {TEXT_PORTAL_USB_CONSOLE, ROW, NONE},
    {TEXT_PORTAL_USB_RETURN, LINE, NONE},
    {TEXT_PORTAL_USB_WAIT, LINE, NONE},
    {TEXT_PORTAL_USB_DISCONNECTED, ROW, NONE},
    {TEXT_PORTAL_ADDRESS, ROW, CHOSEN},
    {TEXT_PORTAL_STARTING, VALUE, NONE},
    {TEXT_PORTAL_HOME, LINE, NONE},
    {TEXT_PORTAL_PLAIN, QR, NONE},
    {TEXT_PORTAL_NO_WIFI, ROW, NONE},
    {TEXT_PORTAL_NO_NETWORK, ROW, NONE},
    {TEXT_PORTAL_NO_MEMORY, ROW, NONE},
    {TEXT_PORTAL_NOT_STARTED, ROW, NONE},
    {TEXT_PORTAL_OPEN_NETWORK, ROW, NONE},
    {TEXT_PORTAL_OPEN_NETWORK, LINE, NONE},
    {TEXT_PORTAL_FORGOTTEN, ROW, NONE},
    {TEXT_PORTAL_FORGOTTEN, LINE, NONE},
    {TEXT_PORTAL_WRONG_CODES, ROW, NONE},
    {TEXT_PORTAL_WRONG_CODES, LINE, NONE},
    {TEXT_DRIVE, FOUND, NONE},
    {TEXT_DRIVE_COMPUTER, HALF, NONE},
    {TEXT_DRIVE_OFF, DRIVE, NONE},
    {TEXT_DRIVE_MUSIC, DRIVE, NONE},
    {TEXT_DRIVE_STARTING, DRIVE, NONE},
    {TEXT_DRIVE_WAITING, DRIVE, NONE},
    {TEXT_DRIVE_ON, DRIVE, NONE},
    {TEXT_DRIVE_QUIET, DRIVE, NONE},
    {TEXT_DRIVE_RETURNING, DRIVE, NONE},
    {TEXT_DRIVE_EJECTED, DRIVE, NONE},
    {TEXT_DRIVE_TORN, DRIVE, NONE},
    {TEXT_DRIVE_LOST, DRIVE, NONE},
    {TEXT_DRIVE_NO_CARD, DRIVE, NONE},
    {TEXT_DRIVE_BUSY, DRIVE, NONE},
    {TEXT_DRIVE_NO_USB, DRIVE, NONE},
    {TEXT_DRIVE_SEES, UNDER, NONE},
    {TEXT_DRIVE_SEES_TOO, UNDER, NONE},
    {TEXT_DRIVE_MUSIC_STOPS, UNDER, NONE},
    {TEXT_DRIVE_CONNECT, UNDER, NONE},
    {TEXT_DRIVE_EJECT, UNDER, NONE},
    {TEXT_DRIVE_TAKE, UNDER, NONE},
    {TEXT_DRIVE_UNPLUG, UNDER, NONE},
    {TEXT_DRIVE_CHECK, UNDER, NONE},
    {TEXT_DRIVE_REINSERT, UNDER, NONE},
    {TEXT_DRIVE_INSERT, UNDER, NONE},
    {TEXT_DRIVE_WAIT, UNDER, NONE},
    {TEXT_DRIVE_RETRY, UNDER, NONE},
    {TEXT_DRIVE_ASK, TEXT, NONE}, /* In test_drive. */
    {TEXT_DRIVE_ASK_BODY, TEXT, NONE},
    {TEXT_DRIVE_ASK_LEAVE, CHOICE, NONE},
    {TEXT_DRIVE_ASK_TAKE, CHOICE, NONE},
    {TEXT_BOOT_MENU, TITLE, NONE},
    {TEXT_BOOT_FILES, ROW, NONE},
    {TEXT_GUEST, MAIN, NONE}, /* A result too, without the word for a setting. */
    {TEXT_GUEST_RUNS, TEXT, NONE}, /* This and the others in test_guest. */
    {TEXT_GUEST_HERE, TEXT, NONE},
    {TEXT_GUEST_PUT_1, TEXT, NONE},
    {TEXT_GUEST_PUT_2, TEXT, NONE},
    {TEXT_GUEST_PUT_3, TEXT, NONE},
    {TEXT_GUEST_INSERT, TEXT, NONE},
    {TEXT_GUEST_GIVE_NONE, UNDER, NONE},
    {TEXT_GUEST_COPY, TEXT, NONE},
    {TEXT_GUEST_WARNING, TEXT, NONE},
    {TEXT_GUEST_WARNING_BODY, TEXT, NONE},
    {TEXT_GUEST_WARNING_NOTE, TEXT, NONE},
    {TEXT_GUEST_LOSE_BODY, TEXT, NONE},
    {TEXT_GUEST_REPLACE_BODY, TEXT, NONE},
    {TEXT_GUEST_FREE, TEXT, NONE},
    {TEXT_GUEST_RESTART, DRIVE, NONE},
    {TEXT_GUEST_RESTART_LINE, UNDER, NONE},
    {TEXT_GUEST_RESTART_BUTTON, TEXT, NONE},
    {TEXT_GUEST_MOVING_LINE, UNDER, NONE},
    {TEXT_GUEST_RESTARTS, DRIVE, NONE},
    {TEXT_GUEST_RESTARTS_LINE, UNDER, NONE},
    {TEXT_GUEST_UNCHANGED, UNDER, NONE},
    {TEXT_GUEST_STOPS, UNDER, NONE},
    {TEXT_GUEST_READY, DRIVE, NONE},
    {TEXT_GUEST_READY_LINE, UNDER, NONE},
    {TEXT_GUEST_START, TEXT, NONE},
    {TEXT_GUEST_LEAVING_1, UNDER, NONE},
    {TEXT_GUEST_LEAVING_2, UNDER, NONE},
    {TEXT_GUEST_REMOVING, DRIVE, NONE},
    {TEXT_GUEST_REMOVE_BODY, TEXT, NONE},
    {TEXT_GUEST_CUT, DRIVE, NONE},
    {TEXT_GUEST_CUT_LINE, UNDER, NONE},
    {TEXT_GUEST_CUT_BUTTON, TEXT, NONE},
    {TEXT_GUEST_BACK, DRIVE, NONE},
    {TEXT_GUEST_BACK_STOPPED, UNDER, NONE},
    {TEXT_GUEST_BACK_BROKEN, UNDER, NONE},
    {TEXT_GUEST_IN_WAY, DRIVE, NONE},
    {TEXT_GUEST_IN_WAY_LINE, UNDER, NONE},
    {TEXT_GUEST_NOT, DRIVE, NONE},
    {TEXT_GUEST_NOT_LINE, UNDER, NONE},
    {TEXT_GUEST_CHIP, DRIVE, NONE},
    {TEXT_GUEST_CHIP_LINE, UNDER, NONE},
    {TEXT_GUEST_CHIP_OURS, UNDER, NONE},
    {TEXT_GUEST_DAMAGED, DRIVE, NONE},
    {TEXT_GUEST_DAMAGED_LINE, UNDER, NONE},
    {TEXT_GUEST_ENCRYPTED, DRIVE, NONE},
    {TEXT_GUEST_ENCRYPTED_LINE, UNDER, NONE},
    {TEXT_GUEST_UNSUPPORTED, DRIVE, NONE},
    {TEXT_GUEST_UNSUPPORTED_LINE, UNDER, NONE},
    {TEXT_GUEST_LARGE, DRIVE, NONE},
    {TEXT_GUEST_FLASH, DRIVE, NONE},
    {TEXT_GUEST_FLASH_LINE, UNDER, NONE},
    {TEXT_GUEST_SETTLING, DRIVE, NONE},
    {TEXT_GUEST_SETTLING_LINE, UNDER, NONE},
    {TEXT_GUEST_BUSY, DRIVE, NONE},
    {TEXT_GUEST_NO_START, DRIVE, NONE},
    {TEXT_TEST_VERSIONS, ROW, SWITCH},
    {TEXT_INSTALL_NOW, TEXT, NONE},
    {TEXT_INSTALL_AGAIN, TEXT, NONE},
    {TEXT_LOOK_FOR_UPDATES, TEXT, NONE},
    {TEXT_LOOKING_FOR_UPDATES, LINE, NONE},
    {TEXT_NEWEST, LINE, NONE},
    {TEXT_FROM_CARD, TEXT, NONE},
    {TEXT_DID_NOT_START_BEFORE, TEXT, NONE},
    {TEXT_ESC_STOPS_INSTALL, LINE, NONE},
    {TEXT_OLD_VERSION_STAYS, LINE, NONE},
    {TEXT_RESTARTING, LINE, NONE},
    /* Lines that may break into two on the update page. */
    {TEXT_UPDATE_STOPPED, TEXT, NONE},
    {TEXT_UPDATE_NO_KEYS, TEXT, NONE},
    {TEXT_UPDATE_UNTRUSTED, TEXT, NONE},
    {TEXT_UPDATE_DAMAGED, TEXT, NONE},
    {TEXT_UPDATE_OTHER_BOARD, TEXT, NONE},
    {TEXT_UPDATE_TOO_LARGE, TEXT, NONE},
    {TEXT_UPDATE_FLASH, TEXT, NONE},
    {TEXT_UPDATE_BATTERY, TEXT, NONE},
    {TEXT_UPDATE_OFFLINE, TEXT, NONE},
    {TEXT_UPDATE_DOWNLOAD, TEXT, NONE},
    {TEXT_UPDATE_NOT_NOW, TEXT, NONE},
    {TEXT_UPDATE_STALE, TEXT, NONE},
    {TEXT_UPDATE_PUT, TEXT, NONE},
    {TEXT_UPDATE_NO_FILE, TEXT, NONE},
    {TEXT_UPDATE_NO_CARD, TEXT, NONE},
    {TEXT_UPDATE_CARD_FORMAT, TEXT, NONE},
    {TEXT_UPDATE_INVALID, TEXT, NONE},
    /* The portal over USB, and what the device says of its parts. */
    {TEXT_PORTAL_SCRIPT, ROW, NONE},
    {TEXT_CHIP, ROW, CHOSEN},
    {TEXT_SCREEN, ROW, CHOSEN},
    {TEXT_KEYBOARD, ROW, CHOSEN},
    {TEXT_WORKS, VALUE, NONE},
    {TEXT_NO_ANSWER, ROW, NONE}, /* Also alone, on the page of the motion sensor. */
    {TEXT_NO_ANSWER, VALUE, NONE},
    {TEXT_MOTION, ROW, NONE},
    {TEXT_MOTION, TITLE, NONE},
    {TEXT_MOTION_STARTING, ROW, NONE},
    {TEXT_LAST_ERROR, ROW, CHOSEN},
    {TEXT_LAST_ERROR, TITLE, NONE},
    {TEXT_OUTSIDE, ROW, NONE},
    {TEXT_NO_ERROR, VALUE, NONE},
    {TEXT_ERROR_NOTE, LINE, NONE},
    /* The store. Lines with numbers and buttons are checked in test_store. */
    {TEXT_STORE, TILE, NONE},
    {TEXT_STORE_SEARCH, VALUE, NONE},
    {TEXT_STORE_CONNECTING, LINE, NONE},
    {TEXT_STORE_CHECKING, LINE, NONE},
    {TEXT_STORE_NEEDS_WIFI, NOTICE, NONE},
    {TEXT_WIFI_SETTINGS, MAIN, NONE},
    {TEXT_STORE_UNREACHABLE, NOTICE, NONE},
    {TEXT_STORE_TRY_AGAIN, ROW, NONE},
    {TEXT_STORE_EMPTY, ROW, NONE},
    {TEXT_STORE_DETAILS, ROW, NONE},
    {TEXT_STORE_UPDATES, ROW, NONE},
    {TEXT_STORE_FEATURED, TEXT, NONE},
    {TEXT_STORE_NEW, TEXT, NONE},
    {TEXT_STORE_SOUND, TEXT, NONE},
    {TEXT_STORE_DAILY, TEXT, NONE},
    {TEXT_STORE_KNOWLEDGE, TEXT, NONE},
    {TEXT_STORE_MEDIA, TEXT, NONE},
    {TEXT_STORE_SERVERS, TEXT, NONE},
    {TEXT_STORE_TOOLS, TEXT, NONE},
    {TEXT_STORE_ALL_NEW, TEXT, NONE},
    {TEXT_STORE_MAKE_ROOM, TEXT, NONE},
    {TEXT_STORE_LATER, TEXT, NONE},
    {TEXT_STORE_FINISH, TEXT, NONE},
    {TEXT_UPDATE_ALL, MAIN, NONE},
    {TEXT_NEW_VERSION, VALUE, NONE},
    {TEXT_APP_INSTALLED, VALUE, NONE},
    {TEXT_APP_OFFICIAL, VALUE, NONE},
    {TEXT_INSTALL, BUTTON, NONE},
    {TEXT_INSTALL_CARD, BUTTON, NONE},
    {TEXT_STORE_CARD, TEXT, NONE},
    {TEXT_STORE_FLASH, TEXT, NONE},
    {TEXT_STORE_LIBRARY_FULL, TEXT, NONE},
    {TEXT_STORE_LIBRARY_FULL_BODY, TEXT, NONE},
    {TEXT_STORE_CARD_ERROR, TEXT, NONE},
    {TEXT_STORE_CARD_ERROR_BODY, TEXT, NONE},
    {TEXT_STORE_CARD_FOREIGN, TEXT, NONE},
    {TEXT_STORE_CARD_FOREIGN_BODY, TEXT, NONE},
    {TEXT_REMOVE_CARD_BODY, TEXT, NONE},
    {TEXT_REMOVING_CARD, LINE, NONE},
    {TEXT_UPDATE_APP, TEXT, NONE},
    {TEXT_REMOVE, CHOICE, NONE},
    {TEXT_OPEN, BUTTON, NONE},
    {TEXT_NEEDS_NEWER, NOTICE, NONE},
    {TEXT_UPDATE_NEEDS_NEWER, NOTICE, NONE},
    {TEXT_UPDATE_SYSTEM, BUTTON, NONE},
    {TEXT_INSTALLING_APP, LINE, NONE},
    {TEXT_COPYING_APP, LINE, NONE},
    {TEXT_CARD_APP_NO_CARD_BODY, TEXT, NONE},
    {TEXT_CARD_APP_GONE_BODY, TEXT, NONE},
    {TEXT_CARD_APP_FULL_BODY, TEXT, NONE},
    {TEXT_CARD_APP_WAIT, TEXT, NONE},
    {TEXT_APP_DONE, TEXT, NONE},
    {TEXT_ESC_TO_STORE, LINE, NONE},
    {TEXT_REMOVE_BODY, TEXT, NONE},
    {TEXT_CANCEL, CHOICE, NONE},
    {TEXT_NO_SPACE, TEXT, NONE},
    {TEXT_DOWNLOAD_STOPPED, TEXT, NONE},
    {TEXT_DOWNLOAD_STOPPED_BODY, TEXT, NONE},
    {TEXT_FILE_MISMATCH, TEXT, NONE},
    {TEXT_FILE_MISMATCH_BODY, TEXT, NONE},
    {TEXT_WEEKDAY_1, DAY, NONE},
    {TEXT_WEEKDAY_2, DAY, NONE},
    {TEXT_WEEKDAY_3, DAY, NONE},
    {TEXT_WEEKDAY_4, DAY, NONE},
    {TEXT_WEEKDAY_5, DAY, NONE},
    {TEXT_WEEKDAY_6, DAY, NONE},
    {TEXT_WEEKDAY_7, DAY, NONE},
    {TEXT_WEEKDAY_SHORT_1, KIND, NONE},
    {TEXT_WEEKDAY_SHORT_2, KIND, NONE},
    {TEXT_WEEKDAY_SHORT_3, KIND, NONE},
    {TEXT_WEEKDAY_SHORT_4, KIND, NONE},
    {TEXT_WEEKDAY_SHORT_5, KIND, NONE},
    {TEXT_WEEKDAY_SHORT_6, KIND, NONE},
    {TEXT_WEEKDAY_SHORT_7, KIND, NONE},
    {TEXT_CLOCK_FACE, ROW, CHOSEN},
    {TEXT_FACE_1, VALUE, NONE},
    {TEXT_FACE_2, VALUE, NONE},
    {TEXT_FACE_3, VALUE, NONE},
    {TEXT_FACE_4, VALUE, NONE},
    {TEXT_FACE_5, VALUE, NONE},
    {TEXT_FACE_6, VALUE, NONE},
    {TEXT_FACE_7, VALUE, NONE},
    {TEXT_FACE_8, VALUE, NONE},
    {TEXT_FACE_9, VALUE, NONE},
    {TEXT_NO_EVENT, LINE, NONE},
    {TEXT_OPEN_CALENDAR, LINE, NONE},
    {TEXT_OLD_WEATHER, LINE, NONE},
    {TEXT_OPEN_WEATHER, LINE, NONE},
    {TEXT_STOPPED_PLAYING, CARD, NONE},
    {TEXT_PLAY_CONNECTING, CARD, NONE},
    {TEXT_PLAY_NO_NETWORK, CARD, NONE},
    {TEXT_PLAY_NO_MEMORY, CARD, NONE},
    {TEXT_PLAY_FAILED, CARD, NONE},
    {TEXT_DISMISS, PRESS, NONE},
};

static int width(const gfx_font_t *font, const char *s)
{
    return gfx_text_width(font, s, strlen(s), 0);
}

static int max(int a, int b)
{
    return a > b ? a : b;
}

static void fits(const char *language, const char *s, const gfx_font_t *font, int room)
{
    int w = width(font, s);
    if (w > room) {
        printf("%s: \"%s\" is %d px wide, the room is %d px\n", language, s, w, room);
        test_failures++;
    }
}

/* The widest value that the row of `id` shows that is not chosen from texts elsewhere. */
static int chosen(const char *l, text_t id)
{
    char a[40], b[48];
    switch (id) {
    case TEXT_WIFI:
        return max(width(UI_FONT_VALUE, text_in(l, TEXT_WIFI_OFF)),
                   width(UI_FONT_VALUE, text_in(l, TEXT_WIFI_ON)));
    case TEXT_BLUETOOTH: {
        int w = width(UI_FONT_VALUE, text_in(l, TEXT_BLUETOOTH_OFF));
        for (int n = 0; n <= 4; n++)
            w = max(w, width(UI_FONT_VALUE, text_devices(l, a, sizeof a, n)));
        return w;
    }
    case TEXT_SCREEN_OFF: {
        int w = max(width(UI_FONT_VALUE, text_seconds(l, a, sizeof a, 30)),
                    width(UI_FONT_VALUE, text_in(l, TEXT_NEVER)));
        for (int n = 1; n <= 5; n++)
            w = max(w, width(UI_FONT_VALUE, text_minutes(l, a, sizeof a, n)));
        return w;
    }
    case TEXT_SYNC_NOW: {
        int w = max(width(UI_FONT_VALUE, text_synced_today(l, a, sizeof a, "23:59")),
                    width(UI_FONT_VALUE, text_in(l, TEXT_SYNCED_YESTERDAY)));
        for (int n = 2; n <= 99; n++)
            w = max(w, width(UI_FONT_VALUE, text_synced_days(l, a, sizeof a, n)));
        return max(w, width(UI_FONT_VALUE, text_in(l, TEXT_NEVER)));
    }
    case TEXT_FREE_MEMORY:
        return max(width(UI_FONT_VALUE, text_size_mb(l, a, sizeof a, 9, 9)),
                   width(UI_FONT_VALUE, text_size_mb_whole(l, a, sizeof a, 999)));
    case TEXT_MEMORY_SD: {
        int w = width(UI_FONT_VALUE, text_size_gb(l, a, sizeof a, 2048));
        const text_t states[] = {TEXT_NO_CARD, TEXT_MEMORY_BUSY, TEXT_MEMORY_FAILED};
        for (size_t i = 0; i < sizeof states / sizeof *states; i++)
            w = max(w, width(UI_FONT_VALUE, text_in(l, states[i])));
        return w;
    }
    case TEXT_MEMORY_FORMAT:
    case TEXT_MEMORY_TYPE:
        return width(UI_FONT_VALUE, "FAT32");
    case TEXT_MEMORY_CARD: {
        int w = max(width(UI_FONT_VALUE, text_in(l, TEXT_NO_CARD)),
                    width(UI_FONT_VALUE, text_in(l, TEXT_NOT_FAT32)));
        const char *sizes[] = {text_size_kb(l, b, sizeof b, 999), text_size_mb(l, b + 16, 16, 9, 9),
                               text_size_mb_whole(l, b + 32, 8, 999),
                               text_size_gb(l, b + 40, 8, 999)};
        for (int i = 0; i < 4; i++)
            w = max(w, width(UI_FONT_VALUE, text_space_free(l, a, sizeof a, sizes[i])));
        return w;
    }
    case TEXT_CHIP:
        return width(UI_FONT_VALUE, "240 MHz");
    case TEXT_SCREEN:
        return max(width(UI_FONT_VALUE, "240 × 135"),
                   width(UI_FONT_VALUE, text_in(l, TEXT_NO_ANSWER)));
    case TEXT_KEYBOARD:
        return max(width(UI_FONT_VALUE, text_in(l, TEXT_WORKS)),
                   width(UI_FONT_VALUE, text_in(l, TEXT_NO_ANSWER)));
    case TEXT_LAST_ERROR: /* The value is the name of an app, cut at 100 px. */
        return 100;
    case TEXT_VERSION:
        return width(UI_FONT_VALUE, "10.10.10");
    case TEXT_ICON_STYLE: {
        int w = 0;
        for (int k = TEXT_ICONS_CLASSIC; k <= TEXT_ICONS_LIGHT; k++)
            w = max(w, width(UI_FONT_VALUE, text_in(l, (text_t)k)));
        return w;
    }
    case TEXT_DISPLAY:
    case TEXT_HOME_SCREEN:
    case TEXT_CLOCK_FACE: {
        int w = 0;
        for (int k = TEXT_FACE_1; k <= TEXT_FACE_9; k++)
            w = max(w, width(UI_FONT_VALUE, text_in(l, (text_t)k)));
        return w;
    }
    default: { /* The name of a language, or a city, which the value cuts at 100 px. */
        int w = 0;
        for (int k = 0; k < TEXT_LANGUAGES; k++)
            w = max(w, width(UI_FONT_VALUE, text_in(text_codes[k], TEXT_LANGUAGE)));
        return id == TEXT_ZONE ? 100 : w;
    }
    }
}

static int used(const char *l, int i)
{
    switch (places[i].value) {
    case NONE:
        return 0;
    case SWITCH:
        return 24;
    case TIME:
        return width(UI_FONT_VALUE, "23:59");
    case NOT_SET_OR_TIME:
        return max(width(UI_FONT_VALUE, "23:59"), width(UI_FONT_VALUE, text_in(l, TEXT_NOT_SET)));
    case PERCENT:
        return width(UI_FONT_VALUE, "100%");
    case AMOUNT: {
        char a[24];
        int w = width(UI_FONT_VALUE, text_size_gb(l, a, sizeof a, 2048));
        w = max(w, width(UI_FONT_VALUE, text_size_kb(l, a, sizeof a, 4992)));
        return max(w, chosen(l, TEXT_FREE_MEMORY));
    }
    case CHOSEN:
        return chosen(l, places[i].id);
    default:
        return width(UI_FONT_VALUE, text_in(l, (text_t)places[i].value));
    }
}

/* The right edge of the widest hour or minute of the Big look, as face.c places its digits. */
static int big_edge(void)
{
    int edge = 0;
    for (int v = 0; v < 60; v++) {
        char text[3] = {(char)('0' + v / 10), (char)('0' + v % 10), 0};
        int x = 11;
        for (const char *d = text; *d; d++) {
            char one[2] = {*d, 0};
            x += ((gfx_number_width(one, GFX_FX(84), false) + 128) >> 8) - 3;
        }
        edge = max(edge, x + 3);
    }
    return edge;
}

static void fit(const char *l, int i)
{
    const char *s = text_in(l, places[i].id);
    int u = used(l, i);
    if (u > 100)
        printf("%s: the value of %d is %d px wide\n", l, places[i].id, u);
    CHECK(u <= 100);
    switch (places[i].place) {
    case TITLE:
        fits(l, s, UI_FONT_TITLE, 180);
        break;
    case FOUND:
        fits(l, s, UI_FONT_ROW_FOCUS, 173 - width(UI_FONT_VALUE, text_in(l, TEXT_SETTING)));
        /* fall through */
    case MAIN:
        fits(l, s, UI_FONT_ROW, 175 - u);
        fits(l, s, UI_FONT_ROW_FOCUS, 179 - u);
        break;
    case ROW:
        fits(l, s, UI_FONT_ROW, 195 - u);
        fits(l, s, UI_FONT_ROW_FOCUS, 199 - u);
        break;
    case VALUE:
    case KIND:
        fits(l, s, UI_FONT_VALUE, 100);
        break;
    case LINE:
        fits(l, s, UI_FONT_VALUE, 216);
        break;
    case QR:
        fits(l, s, UI_FONT_VALUE, 118);
        break;
    case NOTICE:
        fits(l, s, UI_FONT_VALUE_STRONG, 216);
        break;
    case HINT:
        fits(l, s, UI_FONT_APP, 181);
        break;
    case KEY:
        fits(l, s, UI_FONT_VALUE, 164);
        break;
    case LAYOUT:
        fits(l, s, UI_FONT_VALUE, 228 - (12 + width(UI_FONT_STATUS, "Alt + Shift") + 14 + 10));
        break;
    case BUTTON:
        fits(l, s, UI_FONT_ROW_FOCUS, 208);
        break;
    case CHOICE: /* Two buttons in the narrowest dialog. */
        fits(l, s, UI_FONT_VALUE_STRONG, (184 - 12 - 16) / 2 - 8);
        break;
    case MONTH: /* The row of the date stays inside the screen. */
        fits(l, s, UI_FONT_ROW_FOCUS, 232 - 40 - 54 - 8 - 16);
        break;
    case HELLO:
        fits(l, s, UI_FONT_HELLO, 220);
        break;
    case TILE: {
        bool group = places[i].id == TEXT_GAMES || places[i].id == TEXT_EMULATORS;
        fits(l, s, UI_FONT_APP, 216);
        fits(l, s, UI_FONT_STATUS, 172);
        fits(l, s, UI_FONT_ROW_FOCUS, 173 - width(UI_FONT_VALUE, text_in(l, group ? TEXT_GROUP : TEXT_APP)));
        break;
    }
    case DAY: /* Right of the widest hour and minute of the Big look, and in the Hands look. Both
                 take a smaller font for a long name. */
        fits(l, s, UI_FONT_ROW_FOCUS, 228 - 8 - big_edge());
        fits(l, s, UI_FONT_VALUE_STRONG, 96);
        break;
    case CARD: /* The narrowest is the strip with keys. */
        fits(l, s, UI_FONT_VALUE, 98);
        break;
    case PRESS:
        fits(l, s, UI_FONT_ROW_FOCUS, 104 - 16);
        fits(l, s, UI_FONT_VALUE_STRONG, 60);
        break;
    case HALF:
        fits(l, s, UI_FONT_VALUE_STRONG, 112);
        break;
    case DRIVE:
        fits(l, s, UI_FONT_APP, 232);
        break;
    case UNDER:
        fits(l, s, UI_FONT_VALUE, 232);
        break;
    case TEXT:
        break;
    }
}

/* Lines of `body` as ui_wrap breaks it, without its end at three. */
static int wrapped(const char *body, int w)
{
    int lines = 0;
    const char *p = body, *end = body + strlen(body);
    while (p < end) {
        size_t n = gfx_text_fit(UI_FONT_VALUE, p, (size_t)(end - p), 0, w);
        if (p + n < end) {
            size_t k = n;
            while (k && p[k] != ' ')
                k--;
            n = k ? k : n;
        }
        for (p += n; p < end && *p == ' ';)
            p++;
        lines++;
    }
    return lines;
}

/* Lines of `body` as ui_dialog wraps it under a title as wide as `title`. More than three are cut.
 */
static int dialog_lines(const char *title, const char *body)
{
    int w = (width(UI_FONT_APP, title) + 23) & ~1;
    return wrapped(body, (w < 184 ? 184 : w > 232 ? 232 : w) - 24);
}

/* The longest name of an app that is one word. */
static const char *calculator(const char *l)
{
    return strcmp(l, "ru") ? "Calculator" : "Калькулятор";
}

/* The system's dialogs with the longest name of an app in the repository. A title with a longer
 * name is cut with an ellipsis. */
static void test_dialogs(const char *l)
{
    const char *app = calculator(l);
    char title[64], body[128];
    fits(l, text_not_answering(l, title, sizeof title, app), UI_FONT_APP, 210);
    CHECK(dialog_lines(title, text_in(l, TEXT_NOT_ANSWERING_BODY)) <= 3);
    fits(l, text_stopped(l, title, sizeof title, app), UI_FONT_APP, 210);
    CHECK(dialog_lines(title, text_in(l, TEXT_STOPPED_BODY)) <= 3);
    fits(l, text_in(l, TEXT_TOO_NEW), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_TOO_NEW), text_too_new_body(l, body, sizeof body, app)) <=
          3);
    fits(l, text_in(l, TEXT_TOO_OLD), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_TOO_OLD), text_too_old_body(l, body, sizeof body, app)) <=
          3);
    fits(l, text_no_room(l, title, sizeof title, app), UI_FONT_APP, 210);
    CHECK(dialog_lines(title, text_no_room_body(l, body, sizeof body, 99999, 99999)) <= 3);
    CHECK(dialog_lines(title, text_in(l, TEXT_APP_MEMORY_LIMIT)) <= 3);
    /* An app on the memory card that cannot be opened. */
    fits(l, text_card_app_no_card(l, title, sizeof title, app), UI_FONT_APP, 210);
    CHECK(dialog_lines(title, text_in(l, TEXT_CARD_APP_NO_CARD_BODY)) <= 3);
    fits(l, text_card_app_gone(l, title, sizeof title, app), UI_FONT_APP, 210);
    CHECK(dialog_lines(title, text_in(l, TEXT_CARD_APP_GONE_BODY)) <= 3);
    fits(l, text_card_app_full(l, title, sizeof title, app), UI_FONT_APP, 210);
    CHECK(dialog_lines(title, text_in(l, TEXT_CARD_APP_FULL_BODY)) <= 3);
    fits(l, text_in(l, TEXT_CARD_APP_WAIT), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_CARD_APP_WAIT),
                       text_card_app_wait_body(l, body, sizeof body, app)) <= 3);
    fits(l, text_in(l, TEXT_MEMORY_CONFIRM), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_MEMORY_CONFIRM), text_in(l, TEXT_MEMORY_WARNING)) <= 3);
    fits(l, text_in(l, TEXT_ERASE_TITLE), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_ERASE_TITLE), text_in(l, TEXT_ERASE_BODY)) <= 3);
    /* After an update, with a long version. */
    static const char version[] = "10.12.10-alpha.10";
    fits(l, text_back_on(l, title, sizeof title, version), UI_FONT_APP, 210);
    static const char *const pairs[][2] = {
        {"0.1.0-alpha.9", "0.1.0-alpha.10"}, {version, version}, {"1.4.2", "1.4.3"}};
    for (int i = 0; i < 3; i++) {
        text_back_on(l, title, sizeof title, pairs[i][0]);
        CHECK(dialog_lines(title, text_did_not_start(l, body, sizeof body, pairs[i][1])) <= 3);
        CHECK(dialog_lines(title, text_lost_power(l, body, sizeof body, pairs[i][1])) <= 3);
    }
    /* The update page: its title, the button with its icon, the quieter line. */
    fits(l, text_system_version(l, title, sizeof title, "1.12.10"), UI_FONT_TITLE, 180);
    fits(l, text_installing(l, title, sizeof title, "1.4.3"), UI_FONT_TITLE, 216);
    fits(l, version, UI_FONT_TITLE, 180);
    static const text_t buttons[] = {TEXT_INSTALL_NOW, TEXT_INSTALL_AGAIN, TEXT_LOOK_FOR_UPDATES};
    for (int i = 0; i < 3; i++)
        fits(l, text_in(l, buttons[i]), UI_FONT_ROW_FOCUS, 186);
    static const text_t notes[] = {TEXT_FROM_CARD, TEXT_DID_NOT_START_BEFORE};
    for (int i = 0; i < 2; i++)
        fits(l, text_in(l, notes[i]), &gfx_font_inter_12_500, 216);
    for (int id = TEXT_UPDATE_STOPPED; id <= TEXT_UPDATE_INVALID; id++) {
        /* Two lines at most, broken as ui_update breaks them. */
        const char *s = text_in(l, (text_t)id);
        size_t n = strlen(s), fit = gfx_text_fit(UI_FONT_VALUE, s, n, 0, 216);
        while (fit < n && fit && s[fit] != ' ')
            fit--;
        if (fit < n)
            fits(l, s + fit + 1, UI_FONT_VALUE, 216);
    }
    /* A title with a network or a device: the narrowest dialog keeps its body to three lines. */
    CHECK(dialog_lines("", text_in(l, TEXT_ERASE_BODY)) <= 3);
}

/* The store, in components/ui/src/store.c, with the longest name of an official app. */
static void test_store(const char *l)
{
    /* The action and the install state are beside each other, up to the artwork. */
    char line[96], title[64], body[192];
    int room = 160 - 22 - 8 - width(UI_FONT_STATUS, text_in(l, TEXT_STORE_DETAILS));
    fits(l, text_in(l, TEXT_APP_INSTALLED), UI_FONT_STATUS, room);
    fits(l, text_in(l, TEXT_NEW_VERSION), UI_FONT_STATUS, room);
    fits(l, text_in(l, TEXT_UPDATE_ALL), UI_FONT_STATUS, 144);
    fits(l, text_store_update_count(l, line, sizeof line, 99), UI_FONT_VALUE_STRONG, 156);
    /* A shelf at the top with the place on it, in the list with its count, and as the next one. */
    static const text_t shelves[] = {TEXT_STORE_FEATURED, TEXT_STORE_UPDATES, TEXT_STORE_NEW, TEXT_GAMES,
                                     TEXT_EMULATORS, TEXT_STORE_SOUND, TEXT_STORE_DAILY, TEXT_STORE_KNOWLEDGE,
                                     TEXT_STORE_MEDIA, TEXT_STORE_SERVERS, TEXT_STORE_TOOLS};
    int position = width(UI_FONT_STATUS, text_of_count(l, line, sizeof line, 88, 88));
    for (size_t i = 0; i < sizeof shelves / sizeof *shelves; i++) {
        fits(l, text_in(l, shelves[i]), UI_FONT_STATUS, 184 - 36 - position);
        fits(l, text_in(l, shelves[i]), UI_FONT_VALUE_STRONG, 166 - 30 - width(UI_FONT_STATUS, "88"));
    }
    /* All updates in one go, what came of it, and making room for the one that lacked it. */
    fits(l, text_downloading(l, line, sizeof line, 1888, 1888), UI_FONT_STATUS,
         212 - width(UI_FONT_VALUE_STRONG, "88%"));
    fits(l, text_in(l, TEXT_STORE_ALL_NEW), UI_FONT_TITLE, 216);
    fits(l, text_store_updated(l, line, sizeof line, 88), UI_FONT_STATUS, 216);
    fits(l, text_store_updated_of(l, line, sizeof line, 49, 49), UI_FONT_TITLE, 220);
    fits(l, text_store_lacks(l, line, sizeof line, calculator(l), 256), UI_FONT_STATUS, 216);
    fits(l, text_store_free_kb(l, line, sizeof line, 256), UI_FONT_ROW_FOCUS, 170);
    fits(l, text_store_free_more(l, line, sizeof line, 256), UI_FONT_ROW_FOCUS, 170);
    int first = max(width(UI_FONT_ROW_FOCUS, text_in(l, TEXT_STORE_MAKE_ROOM)),
                    width(UI_FONT_ROW_FOCUS, text_in(l, TEXT_STORE_TRY_AGAIN)));
    fits(l, text_in(l, TEXT_STORE_LATER), UI_FONT_ROW_FOCUS, 224 - max(140, first + 8) - 8);
    fits(l, text_in(l, TEXT_STORE_FINISH), UI_FONT_ROW_FOCUS, 220);
    /* The featured app has two lines beside its artwork. */
    for (int id = TEXT_SHELF_CALCULATOR; id <= TEXT_SHELF_WIKIPEDIA; id++) {
        const char *caption = text_in(l, (text_t)id);
        size_t n = strlen(caption);
        size_t k = gfx_text_fit(&gfx_font_inter_12_500, caption, n, 0, 150);
        if (k == n)
            continue;
        while (k && caption[k] != ' ')
            k--;
        fits(l, caption + (k ? k + 1 : 0), &gfx_font_inter_12_500, 150);
    }
    static const char version[] = "10.12.10-alpha.10";
    /* Beside the icon, right of x 58. */
    fits(l, text_app_version_size(l, line, sizeof line, "10.12.10", 999), UI_FONT_STATUS, 170);
    fits(l, text_in(l, TEXT_APP_OFFICIAL), UI_FONT_STATUS, 170);
    const char *storage = text_in(l, TEXT_STORE_FLASH);
    fits(l, text_app_version(l, line, sizeof line, storage, version), UI_FONT_STATUS, 170);
    fits(l, text_app_versions(l, line, sizeof line, storage, "10.12.10", "10.12.11"),
         UI_FONT_STATUS, 170);
    fits(l, text_in(l, TEXT_APP_DONE), UI_FONT_STATUS, 170);
    /* Two buttons side by side, and the line of an install over the bar. */
    static const text_t pair[] = {TEXT_UPDATE_APP, TEXT_OPEN, TEXT_REMOVE};
    for (int i = 0; i < 3; i++)
        fits(l, text_in(l, pair[i]), UI_FONT_ROW_FOCUS, 108 - 12);
    fits(l, text_downloading(l, line, sizeof line, 999, 999), UI_FONT_VALUE, 216);
    fits(l, text_of_count(l, line, sizeof line, 32, 32), UI_FONT_VALUE, 216);
    /* The dialogs. */
    const char *app = calculator(l);
    fits(l, text_remove_title(l, title, sizeof title, app), UI_FONT_APP, 210);
    CHECK(dialog_lines(title, text_in(l, TEXT_REMOVE_BODY)) <= 3);
    CHECK(dialog_lines(title, text_in(l, TEXT_REMOVE_CARD_BODY)) <= 3);
    fits(l, text_in(l, TEXT_STORE_LIBRARY_FULL), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_STORE_LIBRARY_FULL),
                       text_in(l, TEXT_STORE_LIBRARY_FULL_BODY)) <= 3);
    fits(l, text_in(l, TEXT_STORE_CARD_ERROR), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_STORE_CARD_ERROR), text_in(l, TEXT_STORE_CARD_ERROR_BODY)) <=
          3);
    fits(l, text_in(l, TEXT_STORE_CARD_FOREIGN), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_STORE_CARD_FOREIGN),
                       text_in(l, TEXT_STORE_CARD_FOREIGN_BODY)) <= 3);
    /* An app takes four pages at most, and the store says so only when fewer are free. */
    fits(l, text_in(l, TEXT_NO_SPACE), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_NO_SPACE),
                       text_no_space_body(l, body, sizeof body, 256, 192)) <= 3);
    fits(l, text_in(l, TEXT_DOWNLOAD_STOPPED), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_DOWNLOAD_STOPPED), text_in(l, TEXT_DOWNLOAD_STOPPED_BODY)) <=
          3);
    fits(l, text_in(l, TEXT_FILE_MISMATCH), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_FILE_MISMATCH), text_in(l, TEXT_FILE_MISMATCH_BODY)) <= 3);
}

/* The notifications, in components/ui/src/notices.c, their dialogs under the shortest title, and
 * how many are new, on the clock and the lock. */
static void test_notices(const char *l)
{
    fits(l, text_in(l, TEXT_NOTICES_EMPTY), UI_FONT_APP, 224);
    fits(l, text_in(l, TEXT_NOTICES_EMPTY_LINE), UI_FONT_VALUE, 224);
    fits(l, text_in(l, TEXT_NOTICES_CLEAR), UI_FONT_VALUE, 222 - 45);
    fits(l, text_in(l, TEXT_MUTE), UI_FONT_APP, 210);
    static const text_t bodies[] = {TEXT_MUTE_BODY, TEXT_UNMUTE_BODY, TEXT_MUTE_SYSTEM,
                                    TEXT_MUTE_FULL, TEXT_NOTICES_APP_GONE};
    for (size_t i = 0; i < sizeof bodies / sizeof *bodies; i++)
        CHECK(dialog_lines("", text_in(l, bodies[i])) <= 3);
    char line[64];
    static const uint8_t counts[] = {1, 2, 5, 12};
    for (size_t i = 0; i < sizeof counts; i++)
        fits(l, text_unread(l, line, sizeof line, counts[i]), UI_FONT_VALUE_STRONG, 216);
}

/* The card as a USB drive, in components/ui/src/drive.c: the most MB there can be, and the dialog. */
static void test_drive(const char *l)
{
    char line[40];
    fits(l, text_drive_writing(l, line, sizeof line, (int)(UINT32_MAX >> 10)), UI_FONT_APP, 232);
    fits(l, text_drive_written(l, line, sizeof line, (int)(UINT32_MAX >> 10)), UI_FONT_APP, 232);
    fits(l, text_in(l, TEXT_DRIVE_ASK), UI_FONT_APP, 210);
    CHECK(dialog_lines(text_in(l, TEXT_DRIVE_ASK), text_in(l, TEXT_DRIVE_ASK_BODY)) <= 2);
}

/* The choice of system, in components/ui/src/track.c and components/shell/src/guest.c. Names of files
 * are cut, so the texts around them are measured alone. */
static void test_guest(const char *l)
{
    char line[96];
    fits(l, text_in(l, TEXT_GUEST), UI_FONT_TITLE, 170);
    fits(l, text_in(l, TEXT_BOOT_MENU), UI_FONT_TITLE, 170);
    fits(l, text_in(l, TEXT_BOOT_FILES), UI_FONT_APP, 169);
    fits(l, text_in(l, TEXT_MEMORY_GUEST), UI_FONT_APP, 169);
    fits(l, text_in(l, TEXT_SETTINGS), UI_FONT_APP, 169);
    static const uint16_t values[] = {TEXT_GUEST_RUNS, TEXT_GUEST_HERE};
    for (int i = 0; i < 2; i++)
        fits(l, text_in(l, (text_t)values[i]), UI_FONT_VALUE, 80);
    fits(l, text_guest_in(l, line, sizeof line, 10), UI_FONT_VALUE, 80);
    static const uint16_t hints[] = {TEXT_GUEST_PUT_1, TEXT_GUEST_PUT_2, TEXT_GUEST_PUT_3, TEXT_DRIVE_NO_CARD,
                                     TEXT_GUEST_INSERT};
    for (int i = 0; i < 5; i++)
        fits(l, text_in(l, (text_t)hints[i]), UI_FONT_VALUE, 188);
    fits(l, text_in(l, TEXT_GUEST_FREE), UI_FONT_VALUE_STRONG, 104);
    fits(l, text_guest_takes(l, line, sizeof line, "2.9 MB"), UI_FONT_VALUE, 104);
    static const uint8_t counts[] = {1, 2, 5, 99};
    for (int i = 0; i < 4; i++) {
        fits(l, text_guest_give(l, line, sizeof line, counts[i]), UI_FONT_VALUE, 232);
        fits(l, text_guest_lose(l, line, sizeof line, counts[i]), UI_FONT_APP, 210);
    }
    fits(l, text_guest_moving(l, line, sizeof line, 100), UI_FONT_APP, 232);
    fits(l, text_guest_reading(l, line, sizeof line, 100), UI_FONT_APP, 232);
    fits(l, text_guest_copying(l, line, sizeof line, 100), UI_FONT_APP, 232);
    fits(l, text_guest_of(l, line, sizeof line, "2.9 MB", "2.9 MB"), UI_FONT_VALUE, 232);
    fits(l, text_guest_large_line(l, line, sizeof line, "15.9 MB", "2.9 MB"), UI_FONT_VALUE, 232);
    static const uint16_t two[] = {TEXT_KEEP, TEXT_REMOVE, TEXT_CANCEL, TEXT_GUEST_COPY};
    for (int i = 0; i < 4; i++)
        fits(l, text_in(l, (text_t)two[i]), UI_FONT_VALUE_STRONG, 99);
    fits(l, text_in(l, TEXT_GUEST_COPY), UI_FONT_VALUE_STRONG, (184 - 12 - 16) / 2 - 8);
    static const uint16_t one[] = {TEXT_GUEST_RESTART_BUTTON, TEXT_GUEST_CUT_BUTTON, TEXT_GUEST_START};
    for (int i = 0; i < 3; i++)
        fits(l, text_in(l, (text_t)one[i]), UI_FONT_VALUE_STRONG, 220);
    fits(l, text_in(l, TEXT_GUEST_WARNING), UI_FONT_TITLE, 216);
    fits(l, text_in(l, TEXT_GUEST_WARNING_NOTE), &gfx_font_inter_12_500, 224);
    CHECK(wrapped(text_in(l, TEXT_GUEST_WARNING_BODY), 224) <= 3);
    static const uint16_t bodies[] = {TEXT_GUEST_LOSE_BODY, TEXT_GUEST_REPLACE_BODY, TEXT_GUEST_REMOVE_BODY};
    for (int i = 0; i < 3; i++)
        CHECK(dialog_lines("", text_in(l, (text_t)bodies[i])) <= 3);
}

/* The Games screen, in components/ui/src/games.c: the word on the button, which grows with it,
 * and the time played beside it, as long as it gets. */
static void test_games(const char *l)
{
    char line[64];
    int wider = width(UI_FONT_VALUE_STRONG, text_in(l, TEXT_PLAY)) - 32;
    wider = wider < 0 ? 0 : wider;
    CHECK(wider <= 32);
    fits(l, text_in(l, TEXT_GAMES), &gfx_font_inter_12_500, 150);
    fits(l, text_in(l, TEXT_EMULATORS), &gfx_font_inter_12_500, 150);
    fits(l, text_in(l, TEXT_OPEN), UI_FONT_VALUE_STRONG, 64);
    fits(l, text_in(l, TEXT_STORE), &gfx_font_inter_12_500, 53);
    fits(l, shell_played_text(l, line, sizeof line, 9999 * 3600 + 59 * 60), &gfx_font_inter_12_500,
         144 - wider);
    CHECK(!shell_played_text(l, line, sizeof line, 0));
}

/* The big word has every glyph in its own font. */
static void test_hello(const char *l)
{
    const gfx_font_t *f = UI_FONT_HELLO;
    const char *s = text_in(l, TEXT_HELLO), *end = s + strlen(s);
    while (s < end) {
        uint32_t c = gfx_utf8(&s, end);
        bool found = false;
        for (int r = 0; r < f->range_count; r++) {
            const gfx_range_t *range = &f->ranges[r];
            if (c - range->first < range->count)
                found = range->glyph + c - range->first != f->missing;
        }
        if (!found)
            printf("%s: the font of the big word has no U+%04X\n", l, (unsigned)c);
        CHECK(found);
    }
}

/* The cities of the Cities look, in home.c, each in a column 68 px wide. */
extern const uint8_t home_world[4];

static void test_world(const char *l)
{
    for (int i = 0; i < 4; i++)
        fits(l, city_name(l, home_world[i]), UI_FONT_STATUS, 68);
}

static void test_fit(void)
{
    bool placed[TEXT_COUNT] = {0};
    for (size_t i = 0; i < sizeof places / sizeof *places; i++)
        placed[places[i].id] = true;
    /* The cities, as rows of the list of time zones with the time at the right. */
    for (int id = TEXT_CITY_WARSAW; id <= TEXT_CITY_SAMOA; id++)
        placed[id] = true;
    for (int id = TEXT_SHELF_CALCULATOR; id <= TEXT_SHELF_WIKIPEDIA; id++)
        placed[id] = true;
    /* The hours in words. test_words.c checks whole lines. */
    for (int id = TEXT_WORDS_HOUR_1; id <= TEXT_WORDS_HOUR_OF_12; id++)
        placed[id] = true;
    for (int id = 0; id < TEXT_COUNT; id++)
        CHECK(placed[id]);

    CHECK(!strcmp(text_codes[0], "en"));
    for (int k = 0; k < TEXT_LANGUAGES; k++) {
        const char *language = text_codes[k];
        CHECK(k < 2 || strcmp(text_codes[k - 1], language) < 0);
        for (size_t i = 0; i < sizeof places / sizeof *places; i++)
            fit(language, (int)i);
        int time = width(UI_FONT_VALUE, "23:59");
        for (int id = TEXT_CITY_WARSAW; id <= TEXT_CITY_SAMOA; id++) {
            fits(language, text_in(language, (text_t)id), UI_FONT_ROW, 195 - time);
            fits(language, text_in(language, (text_t)id), UI_FONT_ROW_FOCUS, 199 - time);
        }
        /* A short name leaves its room to the value. */
        int lock = width(UI_FONT_ROW_FOCUS, text_in(language, TEXT_LOCK_WHEN));
        for (int id = TEXT_LOCK_DARK; id <= TEXT_LOCK_START; id++)
            fits(language, text_in(language, (text_t)id), UI_FONT_VALUE, 199 - lock);
        for (int id = TEXT_WORDS_HOUR_1; id <= TEXT_WORDS_HOUR_OF_12; id++)
            fits(language, text_in(language, (text_t)id), &gfx_font_words_29, 220);
        char line[64];
        fits(language, text_battery_low(language, line, sizeof line, 100), UI_FONT_VALUE_STRONG,
             216);
        fits(language, text_is_it(language, line, sizeof line, "23:59"), UI_FONT_TITLE, 180);
        /* A paired device without a name, next to its state, and as the title of its dialog. */
        int state = max(width(UI_FONT_VALUE, text_in(language, TEXT_CONNECTED)),
                        width(UI_FONT_VALUE, text_in(language, TEXT_PAIRED)));
        fits(language, text_device(language, line, sizeof line, 4), UI_FONT_ROW_FOCUS, 199 - state);
        fits(language, line, UI_FONT_APP, 210);
        /* Two letters of a country, for the first guess of a time zone. */
        const char *country = text_in(language, TEXT_COUNTRY);
        CHECK(strlen(country) == 2 && country[0] >= 'A' && country[0] <= 'Z' && country[1] >= 'A' &&
              country[1] <= 'Z');
        test_dialogs(language);
        test_store(language);
        test_notices(language);
        test_drive(language);
        test_guest(language);
        test_games(language);
        test_hello(language);
        test_world(language);
    }
}

static void test_languages(void)
{
    CHECK(!strcmp(text_in(NULL, TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("en", TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("pl", TEXT_BATTERY), "Bateria"));
    CHECK(!strcmp(text_in("p", TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("", TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("pl_PL", TEXT_BATTERY), "Battery"));
    CHECK(!strcmp(text_in("xx", TEXT_BATTERY), "Battery"));
}

static void test_fill(void)
{
    char out[40];
    memset(out, 'x', sizeof out);
    CHECK(text_battery_low("en", out, sizeof out, 9) == out);
    CHECK(!strcmp(out, "Battery low, 9%"));
    CHECK(!strcmp(text_battery_low("pl", out, sizeof out, 0), "Bateria słaba, 0%"));
    CHECK(!strcmp(text_battery_low(NULL, out, sizeof out, INT_MIN), "Battery low, -2147483648%"));
    CHECK(!strcmp(text_battery_low(NULL, out, sizeof out, INT_MAX), "Battery low, 2147483647%"));

    /* Cut inside the number, then right after it. */
    CHECK(!strcmp(text_battery_low("en", out, 15, 10), "Battery low, 1"));
    CHECK(!strcmp(text_battery_low("en", out, 16, 10), "Battery low, 10"));

    /* "ł" has two bytes: room for one of them leaves it out. */
    CHECK(!strcmp(text_battery_low("pl", out, 11, 5), "Bateria s"));
    CHECK(!strcmp(text_battery_low("pl", out, 12, 5), "Bateria sł"));
    CHECK(!strcmp(text_battery_low("pl", out, 13, 5), "Bateria sła"));

    memset(out, 'x', sizeof out);
    CHECK(!strcmp(text_battery_low("pl", out, 1, 5), ""));
    CHECK_EQ(out[1], 'x');
    CHECK(!strcmp(text_battery_low("pl", out, 2, 5), "B"));
    CHECK_EQ(out[2], 'x');

    /* Polish plurals, and the decimal comma. */
    CHECK(!strcmp(text_devices("pl", out, sizeof out, 1), "1 urządzenie"));
    CHECK(!strcmp(text_devices("pl", out, sizeof out, 3), "3 urządzenia"));
    CHECK(!strcmp(text_devices("pl", out, sizeof out, 0), "0 urządzeń"));
    CHECK(!strcmp(text_size_mb("pl", out, sizeof out, 3, 5), "3,5 MB"));
    CHECK(!strcmp(text_size_mb("en", out, sizeof out, 3, 5), "3.5 MB"));

    /* Russian counts 21 as one and 11 as many. */
    CHECK(!strcmp(text_synced_days("ru", out, sizeof out, 21), "21 день назад"));
    CHECK(!strcmp(text_synced_days("ru", out, sizeof out, 3), "3 дня назад"));
    CHECK(!strcmp(text_synced_days("ru", out, sizeof out, 11), "11 дней назад"));
    CHECK(!strcmp(text_size_mb("ru", out, sizeof out, 3, 5), "3,5 МБ"));
}

int main(void)
{
    test_fit();
    test_languages();
    test_fill();
    TEST_END();
}
