/* QEMU only. Runs the release direct services (News, Nami) as the job
 * layer would, on a task of the service pool, and stands in for the parts
 * that are not native yet: the accounts files on the card, the player and
 * the chat settings file. */
#pragma once
#include <stdbool.h>

/* Starts direct_run for one request. Output is up to `limit` bytes. With
 * portal, the request comes as from the paired browser, which alone may play. */
bool app_job_start(const char *app, const char *action, const char *input, unsigned limit, bool portal);
bool app_job_running(void);
/* direct_run's result once the job has ended: bytes or an OS_ error. */
int app_job_result(void);
const char *app_job_out(void);

/* What the player stand-in was asked to play. */
typedef struct {
    int count, first;
    char title[32];
    char source[512];
} app_played_t;
const app_played_t *app_played(void);
