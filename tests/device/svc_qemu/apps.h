/* QEMU only. The app the job layer and chat serve, the accounts written
 * to the card's private files, the paired browser's play request, which
 * the native Portal does not make yet. */
#pragma once
#include <stdbool.h>

/* The app the calls come from, NULL for none. */
void app_use(const char *id);
/* Writes the test accounts and /chat.txt, and checks an app sees neither. */
bool app_accounts(void);
/* Writes GitHub's and Docker's accounts and Docker's three files. */
bool app_github_docker_accounts(void);

/* Writes /vpn/wg0.conf for the build's WireGuard server. */
bool app_vpn_profile(void);

/* The test app in app/ (asker.c): what its owner types, without the word
 * that the app may use it, and then that word. work has RULES_ACCOUNT
 * bytes. */
#define ASKER_TOKEN "asker-token-1"
bool app_asker_account(void);
bool app_asker_agree(char *work);

/* direct_run for Nami's play as from the paired browser, on a service task. */
bool app_play_start(const char *input);
bool app_play_running(void);
int app_play_result(void);
