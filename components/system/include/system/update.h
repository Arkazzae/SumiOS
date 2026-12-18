/* The system updates itself, from a file on the memory card or from the project's repository.
 * Nothing installs by itself yet: the device looks once a day while it is online, and the owner
 * installs from the update page. docs/versioning.md has the whole procedure.
 *
 * The work runs in a task of its own while there is any. Everything else makes requests, which
 * return at once, and copies the facts. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "shell/link.h"

/* Where the system and its official apps are published. Every address is made from it. */
#define UPDATE_REPOSITORY "Arkazzae/SumiOS"

/* What the last start left to say, once. */
typedef enum {
    UPDATE_NEWS_NONE,
    UPDATE_NEWS_DONE,       /* This is the new version, and it stays. */
    UPDATE_NEWS_FAILED,     /* It crashed, hung or gave up on trial: not offered again. */
    UPDATE_NEWS_LOST_POWER, /* It lost power before it was kept: offered once more. */
} update_news_t;

/* Reads what an earlier start left, after settings_load. `changed` is called from any task when
 * the facts changed, and must only wake something. */
void update_start(void (*changed)(void));

/* Copies the facts if they changed since the last call, and says whether they did. */
bool update_facts(link_update_t *out);

/* Once the trial of this start is over: what to tell the owner, with the version it is about and
 * the notes of a new one joined into `notes`. Says it only once. */
update_news_t update_news(char version[LINK_VERSION_MAX + 1], char *notes, size_t size);

/* Looks on the card and online, for the update page. Online, test versions count when the switch
 * is on, and a version that did not start is shown again. */
void update_look(void);

/* Looks online once a day. Call it while Wi-Fi is online. */
void update_daily(int64_t now);

/* Installs what was found, after checking the battery, stopping the list that plays and with no
 * app open. It restarts the device into it once it is written, read back and chosen. */
void update_install(void);
void update_stop(void);

/* A job runs, so the store waits before it downloads. */
bool update_busy(void);

void update_test_versions(bool on);

/* For tests on the device: the folder where update files are looked for, such as
 * /sumios-test/good, instead of the root of the card. */
void update_folder(const char *path);
