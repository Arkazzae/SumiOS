/* The Portal's list of apps and its Store: the apps in flash and in /apps on
 * the card, removing one, adding one from a file on the card, and installing
 * one from the catalogue. The Cardputer has no network for that. The browser
 * reads the catalogue, downloads the package and sends it over the cable.
 * What it may be is on the signed list in flash (update/official.h): the
 * version, the size and the SHA-256 never come from the browser.
 *
 * Every call works in the Portal's room (http.c), which it takes whole. Only
 * a package that comes in pieces keeps something between two requests, in
 * shop_send_t. */
#pragma once
#include "../card/apps.h"
#include "../card/files.h"
#include "../svc/settings.h"

typedef enum {
    SHOP_ANSWER,   /* shop_text has it. */
    SHOP_MORE,     /* Call shop_step again. */
    SHOP_INVALID,  /* No such command. */
    SHOP_CONFLICT, /* Not what the browser has seen, or not the next piece. */
    SHOP_BUSY,     /* A package is coming. */
    SHOP_APP,      /* An app is open, so none is added or removed. */
} shop_t;

enum {
    SHOP_ROOM = SETTINGS_ROOM,
    SHOP_BODY = 40,      /* Bytes of a command, PORTAL_STORE_BODY. */
    SHOP_WAITS = 30000,  /* ms without a piece. */
};

/* A package on its way from the browser. Until the last byte is there and the
 * SHA-256 is right, its bytes are in a file without a name on the card, or in
 * free pages of flash where nothing takes them for an app. */
typedef struct {
    s3_apps_add_t add;   /* The SHA-256 so far, and the place in flash. */
    os_file_t *file;     /* Or the file on the card. */
    const char *why;     /* It failed. */
    uint8_t session[32]; /* Only this browser goes on or stops it. */
    uint8_t sha256[32];  /* These three as the signed list has them. */
    char version[16];
    uint32_t size;
    char id[16];
    uint32_t token, done, since; /* since: when the last piece came. */
    uint32_t old;                /* The file it replaces, or 0. */
    enum { SEND_NONE, SEND_COMES, SEND_DONE, SEND_FAILED } state;
} shop_send_t;

/* Who asks and when. */
typedef struct {
    const uint8_t *session;
    uint32_t now;
    bool file; /* There is a place for one more open file. */
    bool app;  /* An app is open on the device. */
} shop_by_t;

/* The apps from this place in the list on, a few at a time. */
shop_t shop_apps(uint8_t room[SHOP_ROOM], uint32_t offset);
/* A command with `size` bytes at the start of the room, in the words of
 * portal/store.h:
 *   select <id>           what is there of the app and what the list offers,
 *                         with a token
 *   install <id> <token>  begins with that offer
 *   remove <id> <token>   takes the app away, with its account
 *   stop <token>          ends an install */
shop_t shop_command(uint8_t room[SHOP_ROOM], size_t size, shop_send_t *s, shop_by_t by);
/* Checks the package in an open file of `size` bytes, or adds it to flash
 * when `token` is the one of that check. Then shop_step goes on a sector
 * at a time, with the same file. Stopping halfway needs no call. */
shop_t shop_file(uint8_t room[SHOP_ROOM], os_file_t *file, uint32_t size, uint32_t token);
shop_t shop_step(uint8_t room[SHOP_ROOM], os_file_t *file);
/* Ends it at the next step, unless it only checks the file. */
void shop_cut(uint8_t room[SHOP_ROOM]);
/* Whether this is the next piece of the install. */
bool shop_takes(const shop_send_t *s, const uint8_t session[32], const char *id, uint32_t token,
                uint32_t offset, uint32_t size);
/* Takes it from the start of the room. After the last one on a card there is
 * a copy to make in flash: `file` is then open for shop_step. */
shop_t shop_piece(uint8_t room[SHOP_ROOM], uint32_t size, shop_send_t *s, uint32_t now, os_file_t **file);
/* Ends an install that has not come to its end. */
void shop_stop(shop_send_t *s, const char *why);
static inline bool shop_sending(const shop_send_t *s) { return s->state == SEND_COMES; }
/* How the install of this browser goes, as JSON. */
size_t shop_status(void *out, size_t size, const shop_send_t *s, const uint8_t session[32]);
/* The answer as JSON, in the room. */
const uint8_t *shop_text(const uint8_t room[SHOP_ROOM], uint32_t *size);
