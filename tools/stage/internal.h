#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sumios.h"

/* Ends the test with a message when an app breaks a rule of sumios.h. */
void stage_require(bool ok, const char *why);

/* The time of day as files store it: seconds since 1970, 0 when it is not known. */
uint32_t stage_seconds(void);

/* Closes the files and folders that an app left open, as a device does. */
void stage_card_release(void);

/* The same, but files from os_open("", OS_TEMP) stay open, for the other table of an app. */
void stage_card_release_named(void);

/* Frees what an app put into flash. */
void stage_flash_end(void);

/* Counts a change to the card for stage_changes(). */
void stage_changed(void);

/* Forgets every notification. */
void stage_notices_forget(void);

/* The table that stage_open was given. It stands for the app while os_become changes the open one. */
const os_app_t *stage_package(void);

/* True while a large app is open. It has no music and no network, as on a device. */
bool stage_large(void);

/* True when the app is called `id`. The services reserved for some apps ask. */
bool stage_is(const char *id);

/* True when it is Sushi on a system that lets it type and gives it random numbers. */
bool stage_is_sushi(void);
void stage_entropy(uint32_t seed);

/* The app's one request: os_request in connect.c and os_http in http.c. The first two ask connect.c
 * whether it has one, and whether an unanswered one waits for the next fixture. */
bool stage_link_busy(void);
bool stage_link_waits(void);
bool stage_http_busy(void);
void stage_http_drop(void);

/* True while the open app handles a key. */
bool stage_in_key(void);

/* openwith.c: as an app opens and after it closes, and whether it asked for a file to be opened in
 * another app in the key that has just ended. */
void stage_handed_start(void);
void stage_handed_end(void);
bool stage_hands(void);

/* Stops the player and forgets its list. */
void stage_play_forget(void);
