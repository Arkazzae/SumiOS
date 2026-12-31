/* What the shell knows of the radios and the storage, and what it asks of them. Plain data.
 *
 * The caller owns the facts. It changes them only between calls into the shell and then calls
 * shell_link, and the shell reads them while it draws. Requests come out of shell_request one at a
 * time, like apps out of shell_open. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    LINK_NAME_MAX = 32,     /* Bytes of the name of a network or a device. */
    LINK_PASSWORD_MAX = 63, /* Bytes, as WPA2 allows. */
    LINK_NEAR_MAX = 32,
    LINK_KNOWN_MAX = 8,
    LINK_DEVICES_MAX = 4,
    LINK_NO_CARD = -1,
    LINK_CARD_FOREIGN = -2, /* It answers but is not FAT16 or FAT32. */
};

enum {
    LINK_SD_ABSENT, LINK_SD_COUNTING, LINK_SD_READY, LINK_SD_OTHER, LINK_SD_BUSY,
    LINK_SD_FORMATTING, LINK_SD_DONE, LINK_SD_CHANGED, LINK_SD_FAILED,
};

/* Sizes in KiB. Card capacity includes partition and filesystem overhead.
 * The RAM used by a large app overlaps other buffers. */
typedef struct {
    uint32_t capacity, total, free;
    uint16_t ram, arena;
    uint8_t page, stack, used_pages, guest_pages, index_pages;
    uint8_t state, fat, target, progress;
    uint8_t flash_pages, library_pages, slot_pages; /* 64 KiB each. */
} link_memory_t;

/* A name as it came over the air: any bytes, a zero or broken UTF-8 among them, or none. */
typedef struct {
    uint8_t len;
    char bytes[LINK_NAME_MAX];
} link_name_t;

typedef enum { LINK_OFF, LINK_SEARCHING, LINK_CONNECTING, LINK_ONLINE, LINK_FAILED } link_state_t;

typedef enum {
    LINK_OUT_OF_REACH,
    LINK_WRONG_PASSWORD,
    LINK_NO_ADDRESS,
    LINK_NO_MEMORY,
    LINK_NOT_ALLOWED, /* The switch is off. */
    LINK_FULL,        /* LINK_DEVICES_MAX devices are paired already. */
    /* What the radio itself can report. */
    LINK_NOT_STARTED, /* The radio did not turn on. */
    LINK_RADIO_BUSY,  /* Bluetooth has the radio. */
    LINK_SLOW_CLOCK,  /* The CPU runs from the crystal, too slowly for the radio. */
#if S3_VENDOR_ON
    /* What Espressif's driver knows of a router that does not let us in. */
    LINK_WEAK,    /* It is there and does not answer. */
    LINK_REFUSED, /* It said no, with `code`. */
    LINK_DOUBT,   /* It fell silent over the keys: another password, or the signal. */
#endif
} link_reason_t;

typedef struct {
    link_name_t name;
    uint8_t bars; /* 1 to 3. */
    bool locked;
} link_network_t;

enum {
    LINK_VERSION_MAX = 31, /* Bytes of a system version. */
    LINK_NOTES = 4,
    LINK_NOTE_MAX = 79,
};

/* A system update, from the first look until the device restarts into it. */
typedef enum {
    LINK_UPDATE_IDLE,    /* Not looked for since the start. */
    LINK_UPDATE_LOOKING, /* On the card, then online. */
    LINK_UPDATE_NEWEST,  /* Nothing to install. */
    LINK_UPDATE_FOUND,
    LINK_UPDATE_INSTALLING,
    LINK_UPDATE_RESTARTING, /* Written, checked and chosen. */
    LINK_UPDATE_FAILED,
} link_update_state_t;

/* Why it failed. */
typedef enum {
    LINK_UPDATE_STOPPED,
    LINK_UPDATE_NO_KEYS, /* This build cannot check an update. */
    LINK_UPDATE_UNTRUSTED,
    LINK_UPDATE_DAMAGED,
    LINK_UPDATE_OTHER_BOARD,
    LINK_UPDATE_TOO_LARGE,
    LINK_UPDATE_FLASH,
    LINK_UPDATE_BATTERY, /* Below 20%. */
    LINK_UPDATE_OFFLINE,
    LINK_UPDATE_DOWNLOAD,
    LINK_UPDATE_NOT_NOW, /* This system is still on trial. */
    LINK_UPDATE_STALE,   /* The list online is past its time, or there is no time to tell. */
    /* Where updates come from the card only. */
    LINK_UPDATE_NO_FILE,
    LINK_UPDATE_NO_CARD,
    LINK_UPDATE_CARD_FORMAT,
    LINK_UPDATE_INVALID, /* Not signed for this device, or damaged. */
} link_update_why_t;

typedef struct {
    uint8_t state, why; /* link_update_state_t, and link_update_why_t while LINK_UPDATE_FAILED. */
    uint8_t percent;    /* While installing: written and read back. */
    bool test;          /* The switch Test versions. */
    /* What was found, from LINK_UPDATE_FOUND on. */
    bool card, failed; /* From the card; it did not start before. */
    char version[LINK_VERSION_MAX + 1];
    uint8_t notes;
    char note[LINK_NOTES][LINK_NOTE_MAX + 1];
} link_update_t;

/* The web portal at sumi.local, from the switch in Settings until it stops. */
typedef enum {
    LINK_PORTAL_OFF,
    LINK_PORTAL_STARTING, /* Waiting for Wi-Fi, or starting the server. */
    LINK_PORTAL_ON,
    LINK_PORTAL_FAILED, /* It turned itself off, for `why`. */
} link_portal_state_t;

/* Why it turned itself off. */
typedef enum {
    LINK_PORTAL_NO_WIFI,     /* No network to join, or it went away. */
    LINK_PORTAL_WIFI_OFF,    /* The switch of Wi-Fi is off. */
    LINK_PORTAL_NO_MEMORY,   /* Not enough memory to start. */
    LINK_PORTAL_NOT_STARTED, /* The server did not start. */
    LINK_PORTAL_USB_DISCONNECTED,
    LINK_PORTAL_OPEN_NETWORK, /* The network has no password. */
    LINK_PORTAL_FORGOTTEN,    /* No browser asked for anything for ten minutes. */
    LINK_PORTAL_WRONG_CODES,  /* Too many of them. */
} link_portal_why_t;

enum { LINK_HOST_MAX = 15 }; /* Bytes of the mDNS name the portal holds, such as sumi-2.local. */

typedef struct {
    uint8_t state, why; /* link_portal_state_t, and link_portal_why_t while LINK_PORTAL_FAILED. */
    bool usb;           /* Portal over USB instead of Wi-Fi. */
    bool https;         /* Use the encrypted listener's scheme in both addresses. */
    uint32_t address;   /* IPv4, a << 24 | b << 16 | c << 8 | d, while on. */
    char code[7];       /* The six digits to pair a browser, while on. */
    char host[LINK_HOST_MAX + 1]; /* The name it answers to on the network, or empty. */
} link_portal_t;

/* The memory card as a USB drive, from the screen in Settings until the card is back. Nothing here
 * reads the card meanwhile. */
typedef enum {
    LINK_DRIVE_OFF,
    LINK_DRIVE_STARTING,  /* Whatever still uses the card or the port ends first. */
    LINK_DRIVE_WAITING,   /* Given away, and no computer has read it yet. */
    LINK_DRIVE_ON,        /* A computer has it. */
    LINK_DRIVE_QUIET,     /* Still given away, but the computer sleeps or the cable is out. */
    LINK_DRIVE_RETURNING, /* The last block ends, then the port goes back. */
    LINK_DRIVE_BACK,      /* The card is here again, for `why`. */
    LINK_DRIVE_FAILED,    /* Not given away, or USB failed before anything was written. */
} link_drive_state_t;

typedef enum {
    LINK_DRIVE_EJECTED, /* BACK: by the computer, or it never read the card. */
    LINK_DRIVE_TORN,    /* BACK: taken away before the computer was done writing. */
    LINK_DRIVE_LOST,    /* BACK: the card came out or stopped answering. */
    LINK_DRIVE_NO_CARD, /* FAILED */
    LINK_DRIVE_BUSY,    /* FAILED: something here did not let go of the card. */
    LINK_DRIVE_NO_USB,  /* FAILED */
} link_drive_why_t;

typedef struct {
    bool available;     /* Offered only by builds that can give the card away. */
    uint8_t state, why; /* link_drive_state_t, and link_drive_why_t while BACK or FAILED. */
    bool music;         /* A song is open, and giving the card away stops it. */
    bool writing;       /* The computer is writing now. */
    bool used;          /* The computer has read a block and not ejected: ask before taking. */
    uint32_t written;   /* KB the card has got from the computer. */
} link_drive_t;

/* Another firmware from the memory card, in the place of the system's second slot. */
typedef enum {
    LINK_GUEST_LIST,
    LINK_GUEST_READING,    /* A file, for the first time. Nothing has changed yet. */
    LINK_GUEST_FOUND,      /* It can be copied. */
    LINK_GUEST_LOSE,       /* It can, but `lose` apps would be gone: asked before the copy. */
    LINK_GUEST_COPYING,
    LINK_GUEST_READY,      /* In flash, and one key from its start. */
    LINK_GUEST_LEAVING,    /* It starts in a moment. */
    LINK_GUEST_REMOVING,
    LINK_GUEST_MOVING,     /* The system copies itself to its first slot, */
    LINK_GUEST_RESTARTING, /* and starts from there. */
    LINK_GUEST_CUT,        /* The copy of `file` was stopped, or the power went. Said once. */
    LINK_GUEST_BACK,       /* The one in flash ended by itself, for `why`. */
    LINK_GUEST_IN_WAY,     /* A system update needs its place. */
    LINK_GUEST_FAILED,     /* For `why`. */
} link_guest_state_t;

typedef enum {
    LINK_GUEST_NOT_FIRMWARE,
    LINK_GUEST_OTHER_CHIP,
    LINK_GUEST_DAMAGED,
    LINK_GUEST_ENCRYPTED,
    LINK_GUEST_UNSUPPORTED, /* Whole, but not laid out as the system can start it. */
    LINK_GUEST_TOO_LARGE,   /* `takes` and `most` say how much. */
    LINK_GUEST_NO_CARD,
    LINK_GUEST_CARD_ERROR,
    LINK_GUEST_FLASH,
    LINK_GUEST_SETTLING,    /* The system is still on trial after an update. */
    LINK_GUEST_BUSY,
    LINK_GUEST_NO_START,
    LINK_GUEST_STOPPED,     /* BACK: three short runs in a row. */
} link_guest_why_t;

enum { LINK_GUEST_NAME = 64 }; /* Bytes of a name, the zero included. */
typedef struct {
    char name[LINK_GUEST_NAME];
    uint32_t size;
} link_guest_file_t;

typedef struct {
    uint8_t state, why;  /* link_guest_state_t, and link_guest_why_t with BACK and FAILED. */
    uint8_t percent;     /* READING, COPYING and MOVING. */
    uint8_t give, lose;  /* Apps that make room, and those of them that are nowhere else. */
    uint8_t count;       /* Of `files`. */
    bool card;           /* There is one. */
    bool here;           /* One is in flash, `name`. */
    bool warned;         /* The owner has once read what it may do. */
    bool aside;          /* The system has to move first. */
    uint32_t size, done; /* KB of `file`, and how many of them are in flash. */
    uint32_t takes, most; /* KB it takes in flash, and that there are. */
    char name[LINK_GUEST_NAME], file[LINK_GUEST_NAME];
    const link_guest_file_t *files; /* By name. Until the next change. */
} link_guest_t;

/* With LINK_GUEST_OPEN, why the page opens. */
enum { LINK_GUEST_CHOICE, LINK_GUEST_CAME_BACK, LINK_GUEST_FOR_UPDATE };
/* With LINK_GUEST_READ, `file` once more instead of one of the list. */
enum { LINK_GUEST_SAME = 255 };

enum {
    LINK_APPS_MAX = 103,     /* As many as the signed list has room for. */
    LINK_APP_ICON_MAX = 512, /* Bytes of a packed icon, as tools/apps/publish.py allows. */
    LINK_APP_SUMMARY_MAX = 127,
    LINK_FEATURED_MAX = 8, /* As there. */
};

typedef enum {
    LINK_APP_NEW,       /* Not installed. */
    LINK_APP_UPDATE,    /* Installed, and a newer version is offered. */
    LINK_APP_INSTALLED, /* The newest one this system can run. */
    LINK_APP_TOO_NEW,   /* Not installed, and every version needs a newer system. */
} link_app_state_t;

/* What an app is for, in the order of the shelves and of CATEGORIES in tools/apps/publish.py. An
 * app whose category this system does not know is a tool, so that none is missing. */
typedef enum {
    LINK_GAMES,
    LINK_EMULATORS,
    LINK_SOUND,
    LINK_DAILY,
    LINK_KNOWLEDGE,
    LINK_MEDIA,
    LINK_SERVERS,
    LINK_TOOLS,
    LINK_CATEGORIES,
} link_category_t;

/* An app of the store: the version offered to this system, or the newest one if none is. */
typedef struct {
    char id[16];
    char name[32]; /* In the language of the device. */
    char version[16], have[16]; /* Offered, and installed or "". */
    const char *summary;        /* At most LINK_APP_SUMMARY_MAX bytes, or "". */
    const char *author;         /* At most 31 bytes, or "" for the project's own apps. */
    const uint8_t *icon;        /* A path, see gfx/path.h, or NULL. */
    uint32_t size;              /* Bytes of the package. */
    uint16_t api;               /* The interface of the version offered. */
    uint8_t state;              /* link_app_state_t */
    uint8_t category;           /* link_category_t */
    uint8_t featured;           /* Its place among the featured apps from 1 on, or 0. */
    bool fresh : 1;             /* New in the Store. */
    bool card : 1;              /* Installed on microSD, or the target of a new install. */
    bool card_error : 1;        /* Cannot check the card. */
    bool card_foreign : 1;      /* The file is not managed by the store. */
    bool incompatible : 1;      /* The offered package needs unavailable SDK services or API. */
    bool newer_system : 1;      /* A more recent version needs a newer system. */
} link_app_t;

/* The store, from opening it until it is closed. */
typedef enum {
    LINK_STORE_CLOSED,
    LINK_STORE_CONNECTING, /* Waiting for Wi-Fi. */
    LINK_STORE_CHECKING,   /* Reading the list. */
    LINK_STORE_OFFLINE,    /* Wi-Fi is off, or no network answered. */
    LINK_STORE_UNREACHABLE,
    LINK_STORE_READY,
    LINK_STORE_DOWNLOADING, /* App `app`. */
    LINK_STORE_WRITING,     /* Its last bytes are checked and the first word is written. */
    LINK_STORE_DONE,
    LINK_STORE_FAILED,
} link_store_state_t;

/* Why an install or removal failed. */
typedef enum {
    LINK_STORE_STOPPED,
    LINK_STORE_NO_ROOM, /* `need` and `most` say how much. */
    LINK_STORE_CUT,     /* The download did not finish. */
    LINK_STORE_DAMAGED, /* Not the file the list names. Nothing changed. */
    LINK_STORE_CARD_ERROR,
    LINK_STORE_CARD_FOREIGN,
    LINK_STORE_LIBRARY_FULL,
    LINK_STORE_NEEDS_SYSTEM,
} link_store_why_t;

typedef struct {
    uint8_t state, why; /* link_store_state_t, and link_store_why_t while LINK_STORE_FAILED. */
    uint8_t app;        /* What an install is about, a place in `apps`. */
    uint8_t count;      /* Every app of the source that has an offer. */
    bool on_card;       /* Whose room the two below are about: the card's, or that of flash. */
    uint32_t token;     /* Identifies the offer list an action was chosen from. */
    uint32_t done;      /* Bytes downloaded of it. */
    uint32_t need_kb;   /* Room it needs, */
    uint32_t most_kb;   /* and the most there is in one piece, also after a removal. */
    const link_app_t *apps; /* Until the next look or close. */
} link_store_t;

/* The motion sensor, which runs only while its page is open. */
typedef enum {
    LINK_MOTION_OFF,
    LINK_MOTION_STARTING,
    LINK_MOTION_ON,
    LINK_MOTION_FAILED,
} link_motion_t;

/* What the device says of its own parts. */
typedef struct {
    uint16_t mhz;          /* The speed of the chip. 0: nothing is known, and no row shows. */
    bool screen, keyboard; /* They answered at the start. */
    uint8_t motion;        /* link_motion_t */
    int16_t tilt[3];       /* In LINK_MOTION_ON, in thousandths of g. */
} link_device_t;

/* The PIN. The system asks for it on a screen of its own, so no digit comes through here. */
typedef enum { LINK_LOCK_DARK, LINK_LOCK_MINUTE, LINK_LOCK_FIVE, LINK_LOCK_START } link_lock_when_t;

typedef struct {
    bool available; /* Offered only by builds that can lock. */
    bool pin;       /* One is set. */
    uint8_t when;   /* link_lock_when_t */
} link_lock_t;

typedef struct {
    struct {
        bool on;        /* The switch in Settings. */
        uint8_t state;  /* link_state_t. */
        uint8_t reason; /* link_reason_t, in LINK_FAILED. */
#if S3_VENDOR_ON
        uint8_t code;   /* The driver's number for LINK_REFUSED. */
#endif
        uint8_t near_count, known_count;
        int8_t connected;                   /* The known network in LINK_ONLINE, -1 for none. */
        link_network_t near[LINK_NEAR_MAX]; /* In reach, strongest first. */
        link_name_t known[LINK_KNOWN_MAX];
        char country[3]; /* Two capital letters from the networks in reach, or empty. */
    } wifi;
    struct {
        bool on, pairing; /* The switch in Settings, and waiting for a device to pair. */
        bool failed;      /* Pairing did not start, */
        uint8_t reason;   /* for LINK_NO_MEMORY, LINK_NOT_ALLOWED or LINK_FULL. */
        uint8_t count;
        int8_t connected; /* The paired device that is connected, -1 for none. */
        link_name_t devices[LINK_DEVICES_MAX]; /* Empty names show as "Device 1" and so on. */
        int32_t code; /* While pairing: six digits to type on the other device, -1 before it has
                       * answered. */
    } bluetooth;
    int64_t synced;     /* When the network last set the clock, in seconds since 1970. 0: never. */
    int32_t flash_free; /* KB left for app data. */
    int32_t card_free;  /* KB free on the memory card, or one of the two above. */
    link_memory_t memory;
    link_update_t update;
    bool portal_usb_available; /* Offered only by builds with USB Ethernet. */
    link_portal_t portal;
    link_drive_t drive;
    bool guest_page;           /* Another firmware can be started, see LINK_GUEST_OPEN. */
    bool guest_here;           /* One is in flash, so there is no room for an update. */
    const link_guest_t *guest; /* While its page is open, else NULL. */
    link_store_t store;
    link_device_t device;
    link_lock_t lock;
    bool fixed_firmware; /* No update channel. */
    bool card_update;    /* But a file on the card can bring one. */
    bool usb_portal;     /* The portal over USB is a view of the system's own, which starts it. */
    bool no_weather;     /* No provider for the Weather face. */
    bool internet;       /* The system has a list of what its apps may contact. */
    bool accounts;       /* And one of the accounts they use. */
    bool outside;        /* And one of the apps from outside that the owner allowed. */
} link_t;

typedef enum {
    LINK_SCAN, /* Look for networks in reach. */
    /* Join `name` with `password`, which is empty for an open or a known network. The state leaves
     * LINK_FAILED before the next shell_link. */
    LINK_JOIN,
    LINK_STOP,   /* Stop joining. */
    LINK_FORGET, /* The known network `name`. */
    LINK_WIFI,   /* The switch, to `on`. */
    LINK_SYNC,   /* Set the clock from the network now. */
    LINK_CLOCK,  /* Set the clock to `utc`, which somebody typed. */
    LINK_BLUETOOTH,
    LINK_PAIR,
    LINK_PAIR_STOP,
    LINK_FORGET_DEVICE, /* The paired device at `device`. */
    LINK_ERASE,         /* Everything stored, then start again. */
    LINK_UPDATE_LOOK,   /* On the card and online, where test versions count as asked. */
    LINK_UPDATE_INSTALL,
    LINK_UPDATE_STOP,
    LINK_TEST_VERSIONS, /* The switch, to `on`. */
    LINK_PORTAL,        /* The switch of the web portal, to `on`. */
    LINK_PORTAL_USB,    /* The USB switch of the same portal. */
    LINK_STORE_LOOK,    /* Opens the store, or reads the list again. */
    LINK_STORE_INSTALL, /* App `app` of the list, or its update. */
    LINK_STORE_STOP,
    LINK_STORE_REMOVE, /* App `app`. Its saved values stay. */
    LINK_STORE_CLOSE,  /* The list is let go. */
    LINK_DRIVE,        /* Give the card to the computer, or with `on` false take it back. */
    LINK_DRIVE_CLOSE,  /* BACK or FAILED has been read. */
    LINK_INTERNET,     /* Show the list of what apps may contact, a view of the system's own. */
    LINK_ACCOUNTS,     /* The same for the accounts of apps. */
    LINK_PORTAL_VIEW,  /* Open the portal over USB, one too. */
    LINK_SCRIPT,       /* Wait for one file over the serial port, one too. */
    LINK_OUTSIDE,      /* Show the switch and the list for apps from outside, one too. */
    LINK_PIN_SET,      /* Ask for a new PIN twice, a view of the system's own. */
    LINK_PIN_CHANGE,   /* The present one first. */
    LINK_PIN_OFF,      /* The present one, then there is none. */
    LINK_LOCK_WHEN,    /* `device` is a link_lock_when_t. */
    LINK_GUEST_OPEN,   /* The choice of system, for the reason in `app`. */
    LINK_GUEST_READ,   /* The file `app` of its list. */
    LINK_GUEST_WRITE,  /* Copy what was found. With `on`, apps may be lost. */
    LINK_GUEST_MOVE,
    LINK_GUEST_STOP,   /* Reading, copying or moving. */
    LINK_GUEST_START,  /* Shows READY first. */
    LINK_GUEST_REMOVE,
    LINK_GUEST_AGAIN,  /* Back to LIST, with the card read again. */
    LINK_GUEST_CLOSE,
    LINK_MEMORY_LOOK,   /* Refresh space and identify the card in the slot. */
    LINK_MEMORY_FORMAT, /* Twice confirmed. Only the same card may be formatted. */
} link_ask_t;

typedef struct {
    uint32_t token;
} link_store_request_t;

typedef struct {
    link_ask_t ask;
    bool on;
    link_name_t name;
    uint8_t device; /* A place in `devices`. */
    uint8_t app;    /* A place in the list of the store. */
    char password[LINK_PASSWORD_MAX + 1];
    union {
        int64_t utc; /* Seconds since 1970. */
        link_store_request_t store;
    };
} link_request_t;
