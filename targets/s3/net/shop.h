/* The Portal's list of apps and its Store, with what the device has
 * without a network: the apps in flash and in /apps on the card, removing
 * one, and adding one from a file on the card. What needs the catalogue is
 * answered with `offline`.
 *
 * Every call works in the Portal's room (http.c), which it takes whole,
 * and keeps nothing anywhere else. */
#pragma once
#include "internal.h"

typedef enum {
    SHOP_ANSWER,   /* shop_text has it. */
    SHOP_MORE,     /* Call shop_step again. */
    SHOP_INVALID,  /* No such command. */
    SHOP_CONFLICT, /* Not what the browser has seen. */
} shop_t;

enum { SHOP_BODY = 40 }; /* Bytes of a command, PORTAL_STORE_BODY. */

/* The apps from this place in the list on, a few at a time. */
shop_t shop_apps(uint8_t room[ROOM], uint32_t offset);
/* A command with `size` bytes at the start of the room, in the words of
 * portal/store.h:
 *   select <id>          what is there of the app, with a token
 *   remove <id> <token>  takes that away, with its account
 *   install, stop, close need no work here. */
shop_t shop_command(uint8_t room[ROOM], size_t size);
/* Checks the package in an open file of `size` bytes, or adds it to flash
 * when `token` is the one of that check. Then shop_step goes on a sector
 * at a time, with the same file. Stopping halfway needs no call. */
shop_t shop_file(uint8_t room[ROOM], os_file_t *file, uint32_t size, uint32_t token);
shop_t shop_step(uint8_t room[ROOM], os_file_t *file);
/* The answer as JSON, in the room. */
const uint8_t *shop_text(const uint8_t room[ROOM], uint32_t *size);
