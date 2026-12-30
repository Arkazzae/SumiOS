/* A file that one app hands to the app made for it: os_opener, os_open_with and
 * os_opened of the SDK. The app that asked closes as it does on Esc, the other
 * one starts through s3_launch like any app from the launcher, and Esc there
 * goes back. system/opener.h has the order of the apps, the rules for a path
 * and the note that all of this keeps. */
#pragma once
#include "desktop.h"
#include "system/opener.h"

_Static_assert(sizeof(opener_note_t) == 552, "RTC memory map in README.md");
#ifdef __XTENSA__
/* In RTC slow memory, as a path is too long for the RAM. s3_open_start
 * clears it at every start, so a restart never opens a file. */
#define S3_OPEN_NOTE ((opener_note_t *)0x50000200)
#else
extern opener_note_t s3_open_note;
#define S3_OPEN_NOTE (&s3_open_note)
#endif

/* The system starts: clears the note, which holds anything after power-up. */
void s3_open_start(void);
/* Home is in front: no file waits and there is no way back. Called for every
 * key there, so an empty note is left alone, as this memory is slow. */
void s3_open_forget(void);
/* The screen was locked: no way back. */
void s3_open_locked(void);
/* After a key of the open app. If it asked for a file to be opened, closes it
 * and starts the other app, or shows that one's page in the Store. */
bool s3_open_asked(desktop_t *d);
/* Esc closes the open app. True if another one waits for that: the first is
 * closed, and the other one starts. */
bool s3_open_back(desktop_t *d);
